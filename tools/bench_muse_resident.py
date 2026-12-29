"""Compare dense Glimmer with optional resident KV using the frozen Muse test prompts.

Prepare inputs.json and history.json with engine/tests/muse_glimmer/muse_throughput.py.
Uses the native --jobs runner. No serving, remote model lookup or draft model.
"""
import argparse
import json
import math
import os
from pathlib import Path
import re
import statistics
import subprocess
import sys
import threading
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "engine/tests/muse_glimmer"))
from glimmer_release import first_diff
from muse_throughput import HASH, load_inputs, nvml_meter, require, sha, write_json

POLICIES = ("off", "all", "rotate256")
VOCABULARY = 202048  # Frozen Muse 30B checkpoint, including the special IDs.


def valid_ids(ids):
    return isinstance(ids, list) and bool(ids) and all(type(i) is int and 0 <= i < VOCABULARY for i in ids)


def samples(args):
    cases = load_inputs(args)
    # Two synthetic cases exercise specific cache transitions, separate from language quality.
    require("ja" in cases and "cold" in cases, "run both freeze and history first")
    cold = cases["cold"][0]
    require(len(cold) >= 3000, "need the frozen archive prompt")
    cases["wrap"] = (cold[:1952] + cold[-88:], 32)
    cases["rotation"] = (cold[:2000] + cold[440:2000] + cold[440:], 48)
    names = args.cases.split(",")
    require(len(set(names)) == len(names) and set(names) <= cases.keys(), "unknown or repeated case")
    warm = cases["ja"][0]
    require(valid_ids(warm) and len(warm) + 9 <= args.ctx, "invalid warmup prompt")
    jobs = [dict(id="warm", prompt_ids=warm, gen=9, tf=0)]
    for trial in range(1, args.trials + 1):
        for name in names if trial % 2 else reversed(names):
            ids, count = cases[name]
            require(valid_ids(ids), "invalid input ID")
            require(re.fullmatch(r"[a-z]+", name) and type(count) is int and count > 0
                    and len(ids) + count <= args.ctx, "case outside context")
            jobs.append(dict(id=f"{name}-{trial}", prompt_ids=ids, gen=count, tf=0))
    return names, jobs


def observe(binary, command, dest, policy):
    meters = [nvml_meter(g) for g in range(2)]
    peak = [read() for _, read in meters]
    stop = threading.Event()
    errors = []

    def monitor():
        try:
            while not stop.wait(.01):
                for i, (_, read) in enumerate(meters):
                    peak[i] = max(peak[i], read())
        except Exception as exc:
            errors.append(str(exc))

    report = dict(command=command, policy=policy, exe_sha256=sha(binary), devices=[n for n, _ in meters],
                  start_board_bytes=peak.copy(), nvml_poll_ms=10,
                  cuda_device_order=os.environ.get("CUDA_DEVICE_ORDER", "default"),
                  cuda_visible_devices=os.environ.get("CUDA_VISIBLE_DEVICES", "default"))
    write_json(dest / "run.json", report)
    start = time.monotonic()
    thread = threading.Thread(target=monitor, daemon=True)
    thread.start()
    try:
        env = {k: v for k, v in os.environ.items() if not k.startswith(("STRATA_", "GLIMMER_"))}
        with (dest / "native.log").open("wb") as log:
            proc = subprocess.run(command, env=env, stdout=log, stderr=subprocess.STDOUT, timeout=3600)
            report["exit"] = proc.returncode
            proc.check_returncode()
    finally:
        stop.set()
        thread.join()
        report.update(peak_board_bytes=peak, seconds=time.monotonic() - start, meter_errors=errors)
        write_json(dest / "run.json", report)
    require(not errors, "board memory sampling failed")
    text = (dest / "native.log").read_text(encoding="utf8", errors="replace")
    ready = next((s for s in text.splitlines() if "[glimmer] ready:" in s), "")
    expected = "fp16" if policy == "off" else "resident-" + policy
    require(f"kv_global={expected}(" in ready and "parallel=1 chunk=128 " in ready
            and "draft=0(" in ready and "suffix=0 " in ready, "wrong engine policy: " + ready)
    parts = re.findall(r"resident-kv gpu=(\d+) layers=(\d+) hot=(\d+) index=(\d+) "
                       r"device_including_rings=(\d+) host=(\d+)", text)
    alloc = [dict(zip(("gpu", "layers", "hot", "index", "device_including_rings", "host"), map(int, p)))
             for p in parts]
    require(sum(p["layers"] for p in alloc) == (0 if policy == "off" else 13), "global layer count")
    report.update(ready=ready, resident_allocations=alloc)
    write_json(dest / "run.json", report)
    return report


def read_generation(folder, job):
    """Validate both sides equally. Unusable baseline rows cannot establish a match."""
    path = folder / (job["id"] + ".gen.json")
    row = json.loads(path.read_bytes())
    require(isinstance(row, dict) and row.get("id") == job["id"] and row.get("nan") is False
            and valid_ids(row.get("gen_ids")) and len(row["gen_ids"]) <= job["gen"], f"invalid generation: {path}")
    counters = ("drafts_offered", "drafts_accepted", "muse_offered", "muse_accepted", "muse_rounds")
    require(all(type(row.get(k)) is int and row[k] == 0 for k in counters)
            and row.get("suffix_prewarmed") is False, f"unexpected draft activity or missing counters: {path}")
    for k in ("pp_tok_s", "decode_tok_s"):
        value = row.get(k)
        require(type(value) in (int, float) and math.isfinite(value) and value > 0, f"invalid {k}: {path}")
    return row


def summarize(names, jobs, dest, reference=None):
    rows = {name: [] for name in names}
    for job in jobs:
        row = read_generation(dest, job)
        if job["id"] == "warm":
            continue
        key = job["id"].split("-")[0]
        ids = row["gen_ids"]
        entry = dict(prompt=len(job["prompt_ids"]), ids=ids,
                     pp_tok_s=row["pp_tok_s"], decode_tok_s=row["decode_tok_s"])
        if reference is not None:
            target = read_generation(reference, job)["gen_ids"]
            # Missing or extra tokens count as disagreements. Matching positions
            # after a mismatch do not lengthen the common prefix.
            entry.update(first_diff=first_diff(target, ids), matches=target == ids, reference_tokens=len(target),
                         compared_ids=max(len(target), len(ids)), matching_ids=sum(a == b for a, b in zip(target, ids)))
        rows[key].append(entry)
    summary = {}
    for name, trials in rows.items():
        require(trials, "no measurements for " + name)
        result = dict(prompt=trials[0]["prompt"], tokens=[len(t["ids"]) for t in trials],
                      last_ids=[t["ids"][-1] for t in trials],
                      repeat_diff=[first_diff(trials[0]["ids"], t["ids"]) for t in trials])
        for field in ("reference_tokens", "first_diff", "compared_ids", "matching_ids", "matches"):
            result[field] = [t[field] for t in trials] if reference is not None else None
        for metric in ("pp_tok_s", "decode_tok_s"):
            data = [t[metric] for t in trials]
            result[metric] = [min(data), statistics.median(data), max(data)]
        summary[name] = result
        print(dest.name, name, result["prompt"], result["pp_tok_s"][1], result["decode_tok_s"][1],
              result["first_diff"], result["repeat_diff"], flush=True)
    write_json(dest / "summary.json", summary)
    return summary


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for key in ("model", "exe", "mmproj", "out", "results"):
        p.add_argument(key, type=Path)
    p.add_argument("--unified", action="store_true", help="select the image-capable Muse entry in strata.exe")
    p.add_argument("--ctx", type=int, default=8192)
    p.add_argument("--trials", type=int, default=3)
    p.add_argument("--cases", default="ja,en,code,wrap,edge,cold,rotation")
    p.add_argument("--policies", default=",".join(POLICIES))
    args = p.parse_args()
    policies = args.policies.split(",")
    require(2048 <= args.ctx <= 262144 and 1 <= args.trials <= 20, "invalid context or trials")
    require(set(policies) <= set(POLICIES) and len(set(policies)) == len(policies)
            and (policies[0] == "off" or len(policies) == 1), "need a dense baseline for comparison")
    names, jobs = samples(args)
    require(sha(args.model) == HASH, "checkpoint hash differs from the frozen model")
    executable_hash = sha(args.exe)
    args.results.mkdir(exist_ok=False)
    batch = args.results / "jobs.jsonl"
    batch.write_text("".join(json.dumps(j) + "\n" for j in jobs), encoding="ascii")
    manifest = dict(model_sha256=HASH, mmproj_sha256=sha(args.mmproj), exe_sha256=executable_hash,
                    batch_sha256=sha(batch), trials=args.trials, ctx=args.ctx, synthetic=["wrap", "rotation"])
    write_json(args.results / "inputs.json", manifest)
    baseline = None
    results = {}
    for policy in policies:
        dest = args.results / policy
        dest.mkdir()
        binary = str(args.exe.resolve(strict=True))
        cmd = [binary] + (["--family", "muse-glimmer", "--glimmer-image"] if args.unified else [])
        cmd += ["--model", str(args.model), "--ctx", str(args.ctx), "--gpus", "2", "--parallel", "1",
                "--kv", "fp16", "--kv-swa", "fp16", "--prefill-chunk", "128", "--glimmer-lookahead", "off",
                "--mmproj", str(args.mmproj), "--vision-mode", "cpu", "--jobs", str(batch), "--jobs-out", str(dest)]
        if policy != "off":
            cmd += ["--resident-kv", policy]
        require(sha(batch) == manifest["batch_sha256"] and sha(binary) == executable_hash, "jobs or engine changed")
        require(sha(args.mmproj) == manifest["mmproj_sha256"], "projector changed")
        print("starting", policy, flush=True)
        report = observe(binary, cmd, dest, policy)
        summary = summarize(names, jobs, dest, baseline)
        results[policy] = dict(run=report, cases=summary, compared_with="off" if baseline else None)
        write_json(args.results / "summary.json", results)
        if policy == "off":
            baseline = dest


if __name__ == "__main__":
    main()
