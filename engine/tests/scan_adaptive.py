"""Exact-ID regression for GPU lookahead, rollback, and logarithmic KV residency."""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import re
import subprocess
import tempfile
import time

from scan_smollm import PHRASE, SHA, nvml_meter, require


def command(a):
    return [str(a.exe.resolve()), "--model", str(a.model), "--device", str(a.device),
            "--ctx", "8192", "--serve", "--scan-metrics"]


def flags(a, factor=16, *, verify=False, sync=False, audit=False):
    policy = ["--julietta-verify-only"] if verify else [
        "--julietta-batch" if sync else "--julietta-async",
        "--julietta-draft", str(a.draft), "--julietta-adaptive", "4"]
    return policy + ["--julietta-fast", "--julietta-graph", "--scan-log-pages", str(factor)] + (
        ["--scan-audit"] if audit else [])


def series(n):
    return (PHRASE * ((n+6)//7))[:n]


def invoke(a, case, mode, items, params, reference=None):
    cmd = command(a) + params
    requests = "".join(f"GEN {count} temp=0 rep=1 {stop} " + ",".join(map(str, ids)) + "\n"
                       for ids, count, stop in items)
    gpu, meter = nvml_meter(a.device)
    before = peak = meter()
    env = {k: v for k, v in os.environ.items() if not k.startswith("STRATA_")}
    with tempfile.TemporaryFile(mode="w+t", encoding="utf8", errors="replace") as dest:
        with subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=dest, stderr=dest,
                              text=True, env=env) as proc:
            start = time.monotonic()
            proc.stdin.write(requests+"QUIT\n")
            proc.stdin.close()
            while proc.poll() is None:
                peak = max(peak, meter())
                if time.monotonic()-start > 900:
                    proc.kill()
                    raise TimeoutError(case)
                time.sleep(.01)
            dest.seek(0)
            log = dest.read()
    require(proc.returncode == 0 and gpu in log and "backend=CUDA" in log and "ERR " not in log, log[-1500:])
    row = dict(case=case, engine=mode, gpu=gpu, args=params, board_before=before, board_peak=peak,
               rows=[], first_diff=None, workload=hashlib.sha256(requests.encode()).hexdigest())
    ids = []
    for line in log.splitlines():
        if line.startswith("T "):
            ids.append(int(line.split()[1]))
        if line.startswith("DONE "):
            _, n, p, pp, dec, why = line.split()
            idx = len(row["rows"])
            require(len(ids) == int(n) and len(items[idx][0]) == int(p), "response counts")
            require(why == "stop" or (why == "length" and int(n) == items[idx][1]), why)
            step = max(0, int(n)-1+int(why == "stop"))
            row["rows"].append(dict(ids=ids, prompt=int(p), stop=why, pp_ms=float(pp), decode_ms=float(dec),
                                    prefill=int(p)*1000/max(float(pp),.01), decode=step*1000/max(float(dec),.01)))
            ids = []
    require(not ids and len(row["rows"]) == len(items), "incomplete response")
    if reference:
        require(reference["workload"] == row["workload"], "wrong prompts")
        for i, (x, y) in enumerate(zip(reference["rows"], row["rows"])):
            if x["ids"] != y["ids"] or x["stop"] != y["stop"]:
                row["first_diff"] = [i, next((j for j, (a1,b1) in enumerate(zip(x["ids"],y["ids"])) if a1 != b1),
                                             min(len(x["ids"]),len(y["ids"])))]
                break
    metric = re.search(r"scan calls=.*", log)[0]
    m = {k: float(v) if k in ("max_abs", "interval_ms", "midpoint") else int(v)
         for k, v in re.findall(r"(\w+)=([\d.eE+-]+)", metric)}
    row["counters"] = m
    print(json.dumps(row), flush=True)
    require(row["first_diff"] is None, f"{case} {mode} greedy mismatch {row['first_diff']}")
    if params:
        require(m["log_peak"] >= m["log_live"] > 0 and m["pinned"] <= 32 << 20, "pages")
        p = m["capacity"] // (64*23040)
        require(0 < p <= 128 and p*64*23040 == m["capacity"], "slabs")
        c = m["log_factor"]
        budget = min(p, math.ceil(c*math.log2(1+p/c)))
        require(m["log_peak"] == budget and m["calls"] % 30 == 0, "incorrect page budget")
        require(m["replays"] and m["logits_d2h"] == 0 and m["reused_hits"] <= m["hits"] <= m["offered"],
                "invalid counters")
        if "--scan-audit" in params:
            require(m["checked"] == m["calls"]*576 and m["max_abs"] < 1e-4, "FP64 comparison")
        if p > budget:
            require(m["kv_h2d"] > 0 and m["cold_read"] and m["kv_d2h"] > 0, "empty cold scan")
    return row


def main(a):
    require(hashlib.sha256(a.model.read_bytes()).hexdigest() == SHA, "unexpected checkpoint")
    short = [(series(n), 19, "") for n in [1, 2, 3, 61, 62, 63, 64, 65, 123, 127, 128, 129]]
    # Saturate a tile with unconfirmed rows and force correction, then continue beyond ring wrap.
    bad = (series(61)[:-5] + [30, 913, 4834, 5634, 351])
    wrong = bad*4 + bad[:9]
    stop = (series(33), 13, "stop=504")
    group = short + [(wrong, 41, ""), stop, short[3]]
    base = invoke(a, "boundaries", "resident", group, [])
    require(base["rows"][-2]["stop"] == "stop" and base["rows"][-1]["ids"] == base["rows"][3]["ids"],
            "reset and stop reference")
    for mode, opts in [("target", flags(a,1,verify=True)), ("sync", flags(a,1,sync=True)),
                       ("async", flags(a,1)), ("async-hot", flags(a,64))]:
        r = invoke(a,"boundaries",mode,group,opts,base)
        if mode.startswith("async"):
            require(r["counters"]["reused"] and r["counters"]["rejected"], "missing rollback test")
    for n in (61, 257):
        data = [(series(n), 29, "")]
        base = invoke(a, "audit"+str(n), "resident", data, [])
        invoke(a, "audit"+str(n), "async", data, flags(a,1,audit=True),base)
    invalid = [["--scan-log-pages","0"], ["--scan-log-pages","65"], ["--julietta-adaptive","1"],
               ["--julietta-graph"], ["--scan-hot-pages","2","--scan-log-pages","1"],
               ["--julietta-verify-only","--julietta-async"], ["--julietta-fast"]]
    for bad in invalid:
        p = subprocess.run(command(a)+bad, input="QUIT\n", text=True, stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT, timeout=30)
        require(p.returncode in (1,2) and "READY " not in p.stdout, str(bad))
    print(json.dumps(dict(case="invalid_flags", passed=len(invalid))), flush=True)
    if a.long:
        # Controlled fixed-length test. The sentinel is outside the vocabulary so
        # encountering EOS cannot shorten the 512-step stress workload.
        for n, limit in [(1537, 128), (7680, 512)]:
            items = [(series(n),limit,"stop=999999")]
            base = invoke(a,"long"+str(n),"resident",items,[])
            require(len(base["rows"][0]["ids"]) == limit, "length stress")
            for name, opt in [("target",flags(a,64,verify=True)),("log64",flags(a,64)),("log1",flags(a,1))]:
                r = invoke(a,"long"+str(n),name,items,opt,base)
                require(r["counters"]["capacity"] > r["counters"]["pinned"], "no pageable history")
    print(json.dumps(dict(case="pass",device=a.device,long=a.long)),flush=True)


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("exe",type=Path)
    p.add_argument("model",type=Path)
    p.add_argument("draft",type=Path)
    p.add_argument("device",type=int)
    p.add_argument("--long",action="store_true")
    main(p.parse_args())
