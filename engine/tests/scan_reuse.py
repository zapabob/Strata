"""Frozen Japanese, English and code Julietta study. Run on one idle GPU at a time."""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import re
import statistics
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from distill_scan_jtd import MODEL_SHA, check, read, sha, write
from scan_smollm import nvml_meter
from scan_transfer import compare

# Counters include the warm-up pass. Exactly divide only deterministic quantities.
COUNTS = ("calls kv_h2d kv_d2h greedy offered hits rounds bonus rejected scheduled ahead reused "
          "control_d2h emb_h2d logits_d2h streamed_h2d covered hot_read cold_read pp_kv_h2d pp_kv_d2h "
          "table_h2d seed_h2d branches seed_matches empty_seed reused_hits reused_offered secondary terminal_hits "
          "length_reads refreshed").split()


def measure(args, exe, flags, group, limit, name, meter):
    cmd = [exe, "--model", args.model, "--device", str(args.device), "--ctx", "256",
           "--serve", "--scan-metrics", *flags]
    env = {k: v for k, v in os.environ.items() if not k.startswith("STRATA_")}
    requests = "".join(f"GEN {limit} temp=0 rep=1 " + ",".join(map(str, x)) + "\n" for x in group)
    before = peak = meter()
    samples = 0
    with tempfile.TemporaryFile(mode="w+t", encoding="utf8", errors="replace") as fh:
        with subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=fh, stderr=fh, text=True, env=env) as proc:
            proc.stdin.write(requests * 2 + "QUIT\n")
            proc.stdin.close()
            start = time.monotonic()
            while proc.poll() is None:
                peak = max(peak, meter())
                samples += 1
                if time.monotonic() - start > 240:
                    proc.kill()
                    raise TimeoutError("benchmark")
                time.sleep(.01)
            fh.seek(0)
            log = fh.read()
    check(proc.returncode == 0 and name in log and "backend=CUDA" in log and "ERR " not in log, log[-1900:])
    rows = []
    ids = []
    for line in log.splitlines():
        if line.startswith("T "):
            ids.append(int(line.split()[1]))
        if line.startswith("DONE "):
            _, count, p, pp, dec, stop = line.split()
            check(len(ids) == int(count) and int(p) == len(group[len(rows) % len(group)]), "response length")
            check(stop in ("length", "stop"), "unexpected stop")
            rows.append(dict(ids=ids, stop=stop, pp_ms=float(pp), dec_ms=float(dec), prompt=int(p)))
            ids = []
    count = len(group)
    check(len(rows) == 2*count and not ids, "incomplete response")
    check(compare({"rows": rows[:count]}, {"rows": rows[count:]}) is None, "nonrepeatable output")
    warmup, rows = rows[:count], rows[count:]
    line = re.search("scan calls=.*", log)[0]
    raw = {k: (float(v) if k in ("max_abs", "interval_ms", "midpoint") else int(v))
           for k, v in re.findall(r"(\w+)=([\d.eE+-]+)", line)}
    record = {k: raw.get(k, 0) // 2 for k in COUNTS}
    check(all(raw.get(k, 0) % 2 == 0 for k in COUNTS), "nonrepeatable counters " + line)
    steps = sum(len(r["ids"]) - 1 + int(r["stop"] == "stop") for r in rows)
    check(record["rounds"] == 0 or (record["hits"] + record["rounds"] - record["terminal_hits"] == steps and
          record["terminal_hits"] <= sum(r["stop"] == "stop" for r in rows) and
          record["greedy"] == steps + count and record["reused_hits"] <= record["hits"] <= record["offered"] and
          record["reused"] <= record["ahead"] and record["covered"] <= record["rounds"]),
          "invalid counters " + line)
    record.update(gpu=name, cmd=list(map(str, cmd)), raw_including_warmup=raw, rows=rows, steps=steps,
                  warmup_ms=sum(r["pp_ms"] + r["dec_ms"] for r in warmup), board_before=before,
                  board_peak=peak, samples=samples, sample_ms=10, device_peak=raw["device_peak"],
                  workspace=raw["workspace"], log_peak=raw.get("log_peak", 0),
                  pp_tps=sum(map(len, group))*1000/sum(r["pp_ms"] for r in rows),
                  dec_tps=steps*1000/sum(r["dec_ms"] for r in rows))
    record["h2d"] = sum(record[k] for k in ("kv_h2d", "emb_h2d", "streamed_h2d", "table_h2d", "seed_h2d"))
    record["d2h"] = sum(record[k] for k in ("kv_d2h", "control_d2h", "logits_d2h"))
    return record


def modes(args):
    old = ["--julietta-async", "--julietta-draft", args.old / "memory-smol.jtd"]
    open_head = ["--julietta-draft", args.root / "open-smol.jtd", "--julietta-adaptive", "4"]
    fast = ["--julietta-fast", "--scan-log-pages", "16", "--julietta-graph"]
    variants = {"resident": (args.base, []), "full": (args.base, ["--full-scan"]),
            "prior": (args.base, old), "cache": (args.exe, old + ["--scan-log-pages", "16"]),
            "fast_old": (args.exe, old + fast),
            "target": (args.exe, ["--julietta-verify-only"] + fast),
            "sync": (args.exe, ["--julietta-batch"] + open_head + fast),
            "async": (args.exe, ["--julietta-async"] + open_head + fast)}
    if args.before:
        variants["before"] = (args.before, old + fast)
        variants["before_adaptive"] = (args.before, ["--julietta-async"] + open_head + fast)
    return variants


def run(args):
    args.out.mkdir(parents=True, exist_ok=True)
    fixed = read(args.root / "frozen.json")
    fit = read(args.root / "fit.json")
    check(sha(args.base) == fixed["teacher"] and sha(args.model) == MODEL_SHA, "baseline changed")
    check(sha(args.root / "open-smol.jtd") == fit["jtd"] and fit["chosen"]["suffix"] == 4, "draft changed")
    check(sha(args.root / "fresh.json") == fixed["sha256"]["fresh"], "evaluation changed")
    check(sha(args.old / "memory-smol.jtd") == read(args.old / "training.json")["sha256"], "old draft")
    check(sha(args.old / "test.json") == read(args.old / "protocol.json")["split_hash"], "old prompts")
    name, meter = nvml_meter(args.device)
    all_modes = modes(args)
    current = {k: all_modes[k] for k in args.modes.split(",")}
    prefix = f"{args.split}{args.device}"
    manifest = dict(model=MODEL_SHA, base=sha(args.base), candidate=sha(args.exe), head=fit["jtd"],
                    old_head=sha(args.old / "memory-smol.jtd"), script=sha(Path(__file__)),
                    gpu=name, device=args.device, split=args.split, order=list(current), trials=args.trials)
    if args.before:
        manifest["before"] = sha(args.before)
    dest = args.out / (prefix + ".manifest.json")
    if dest.exists():
        check(read(dest) == manifest, "changed benchmark manifest")
    else:
        write(dest, manifest)
    data = read(args.root / "fresh.json") if args.split == "fresh" else read(args.old / "test.json")
    limit = fixed["limit"] if args.split == "fresh" else fixed["previous_limit"]
    path = args.out / (prefix + ".jsonl")
    previous = [json.loads(line) for line in path.read_text().splitlines()] if path.exists() else []
    seen = {(row["lang"], row["trial"], row["mode"]): row for row in previous}
    with path.open("a", encoding="utf8") as fout:
        for lang, group in data.items():
            reference = None
            for trial in range(1, args.trials+1):
                # Forward, reverse, reverse, forward for each four-period cycle.
                order = list(current) if trial % 4 in (0, 1) else list(reversed(current))
                for key in order:
                    ident = lang, trial, key
                    if ident in seen:
                        row = seen[ident]
                        if reference is None:
                            reference = row
                        check(row["first_diff"] is None and compare(row, reference) is None, "stale parity")
                        continue
                    row = measure(args, *current[key], group, limit, name, meter)
                    if reference is None:
                        check(key == "resident", "first mode must be resident")
                        reference = row
                    row.update(lang=lang, trial=trial, mode=key, first_diff=compare(row, reference))
                    print(json.dumps(row), file=fout, flush=True)
                    print(prefix, *ident, round(row["pp_tps"], 1), round(row["dec_tps"], 1),
                          row["hits"], row["offered"], row["reused"], row["first_diff"], flush=True)
                    check(row["first_diff"] is None, "greedy mismatch")


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("exe", type=Path)
    p.add_argument("out", type=Path)
    p.add_argument("device", type=int, choices=(0, 1))
    p.add_argument("split", choices=("previous", "fresh"))
    p.add_argument("--before", type=Path, help="previous GPU build for identical draft comparisons")
    p.add_argument("--modes", default="resident,prior,fast_old,target,sync,async")
    p.add_argument("--trials", type=int, default=4)
    p.add_argument("--model", type=Path, default=Path("smol135.gguf"))
    p.add_argument("--root", type=Path, default=Path("reuse/data"))
    p.add_argument("--old", type=Path, default=Path("distill"))
    p.add_argument("--base", type=Path, default=Path("reuse/base.exe"))
    run(p.parse_args())
