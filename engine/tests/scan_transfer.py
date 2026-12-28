"""Frozen, local multilingual GPU evaluation. Execute after distill_scan_jtd.py fit."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import tempfile
import time

from scan_smollm import SHA, fixture, nvml_meter, require


def query(args, group, flags, name, read):
    cmd = [args.exe, "--model", args.model, "--ctx", "256", "--device", str(args.device),
           "--serve", "--scan-metrics", *flags]
    # Send each request individually. Reuse the runner and reset KV between requests.
    queries = "".join("GEN 32 temp=0 rep=1 "+",".join(map(str,x))+"\n" for x in group)+"QUIT\n"
    before = peak = read()
    with tempfile.TemporaryFile(mode="w+t") as out:
        with subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=out, stderr=out, text=True) as proc:
            proc.stdin.write(queries)
            proc.stdin.close()
            start = time.monotonic()
            while proc.poll() is None:
                peak = max(peak, read())
                if time.monotonic()-start>120:
                    proc.kill()
                    raise TimeoutError("serve")
                time.sleep(0.01)
            out.seek(0)
            log = out.read()
    require(proc.returncode==0 and name in log and "backend=CUDA" in log and "ERR " not in log,log)
    rows, ids = [], []
    for line in log.splitlines():
        if line.startswith("T "):
            ids.append(int(line.split()[1]))
        if line.startswith("DONE "):
            _,n,p,ms,dec,reason = line.split()
            require(int(n)==len(ids) and int(p)==len(group[len(rows)]),log)
            rows.append(dict(ids=ids,stop=reason,pp_ms=float(ms),dec_ms=float(dec)))
            ids = []
    require(len(rows)==len(group),log)
    counters=dict(re.findall(r"(\w+)=([\d.eE+-]+)", re.search("scan calls=.*",log)[0]))
    data={k:float(v) if k in ("max_abs","midpoint","interval_ms") else int(v)
          for k,v in counters.items()}
    steps=sum(len(r["ids"])+(r["stop"]=="stop")-1 for r in rows)
    data.update(rows=rows,gpu=name,board_before=before,board_peak=peak,
                pp_tps=sum(map(len,group))*1000/sum(r["pp_ms"] for r in rows),
                dec_tps=steps*1000/sum(r["dec_ms"] for r in rows))
    data["h2d"]=data["kv_h2d"]+data["emb_h2d"]+data["streamed_h2d"]
    data["d2h"]=data["kv_d2h"]+data["logits_d2h"]+data["control_d2h"]
    if data["rounds"]:
        require(data["greedy"]==steps+len(rows),log)
        require(0<=data["hits"]<=data["offered"] and data["covered"]<=data["rounds"],log)
    return data


def compare(data,reference):
    for i,(a,b) in enumerate(zip(data["rows"],reference["rows"])):
        if a["ids"]!=b["ids"] or a["stop"]!=b["stop"]:
            index=next((j for j,(x,y) in enumerate(zip(a["ids"],b["ids"])) if x!=y),
                       min(len(a["ids"]),len(b["ids"])))
            return [i,index]
    return None


def main():
    parser=argparse.ArgumentParser()
    parser.add_argument("exe",type=Path)
    parser.add_argument("model",type=Path)
    parser.add_argument("root",type=Path)
    parser.add_argument("device",type=int)
    args=parser.parse_args()
    args.exe=args.exe.resolve()
    model=args.root/"memory-smol.jtd"
    test=args.root/"test.json"
    for path,sha in [(args.model,SHA),(model,json.loads((args.root/"training.json").read_text())["sha256"]),
                     (test,json.loads((args.root/"protocol.json").read_text())["split_hash"])]:
        require(hashlib.sha256(path.read_bytes()).hexdigest()==sha,"unexpected input")
    name,read=nvml_meter(args.device)
    with tempfile.TemporaryDirectory() as tmp:
        old=Path(tmp)/"original.jtd"
        fixture(args.model,old)
        modes={"resident":[], "scan":["--full-scan"], "old":["--julietta-async","--julietta-draft",old],
               "sync":["--julietta-batch","--julietta-draft",model],
               "async":["--julietta-async","--julietta-draft",model]}
        for lang,group in json.loads(test.read_text()).items():
            for i in range(3):
                order=list(modes)
                result={m:query(args,group,modes[m],name,read) for m in order[i:]+order[:i]}
                for m,data in result.items():
                    data.update(lang=lang,trial=i+1,mode=m,first_diff=compare(data,result["resident"]))
                    print(json.dumps(data),flush=True)
                    require(data["first_diff"] is None, "decoding differs from resident")
                    require(compare(data,result["scan"]) is None, "decoding differs from full scan")


if __name__=="__main__":
    main()
