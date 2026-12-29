"""Normal, 52-layer dense Muse throughput and greedy parity on two devices."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import threading
import time

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools/evolution"))
sys.path.insert(0, str(ROOT / "engine/tests"))
from bench_muse_top2_baked import encode_prompts
from scan_smollm import nvml_meter, require

HASH = "fba4cde418354a15f7262489bec85e0cd5adc3b24093dc21a55031f3f5d910da"
QUESTIONS = {
    "ja": ("学校の科学部で、植物の葉から水が出ていく仕組みを観察します。"
           "透明な袋と鉢植えを使う実験手順を、対照実験も含めて順番に書き、"
           "何が観察できるかを最後に短く説明してください。", 64),
    "en": ("A visitor has one free afternoon in a small coastal town. They like photography and local food, "
           "but not crowded tourist attractions. Suggest a walking itinerary with three stops. "
           "Include a backup plan in case of heavy rain and a reason for each choice.", 64),
    "code": ("Write an iterative Python function for finding the first element greater than or equal "
             "to a given key in a sorted list. Include three assertions covering an empty list, "
             "duplicates and a key greater than all list elements. Explain the running time.", 64),
    "table": ("For each library branch the figures are Monday, Tuesday and Wednesday loans. "
              "Which branch has the largest total? Show your calculations.\n" +
              "\n".join(f"Branch {i:02}: {13+7*i}, {5+i%4}, {22+3*i%11}" for i in range(24)), 64),
}


def sha(path):
    with Path(path).open("rb") as fh:
        return hashlib.file_digest(fh, "sha256").hexdigest()


def write_json(path, obj):
    path.write_text(json.dumps(obj, ensure_ascii=False, indent=2) + "\n", encoding="utf8")


def freeze(args):
    require(sha(args.model) == HASH, "unexpected Muse checkpoint")
    tk, examples = encode_prompts(args.model, QUESTIONS)
    for key, (ids, _) in examples.items():
        require(tk.encode(tk.decode(ids), parse_special=True) == ids, "tokenizer round trip")
    write_json(args.out / "inputs.json", dict(model_sha=HASH, bytes=args.model.stat().st_size,
               modified=args.model.stat().st_mtime_ns, cases=examples, text=QUESTIONS))
    print([(k, len(v[0])) for k, v in examples.items()], flush=True)


def add_history(args):
    # Do not retokenize or tune the four original prompts.
    load_inputs(args)
    archive = ("Archive note A-17: the locker's verification phrase is AZURE MOSS 482. "
               "Other notes refer to unrelated rooms.\n")
    request = ("\nGive the locker verification phrase from A-17, then explain how you found it. "
               "Give five complete sentences describing why the other notes are irrelevant.")
    notes = [f"Record B-{i:03}: room {i%17}, shelf {i%7}, section {i%5}, {i%12+1} books."
             for i in range(150)]
    copied = "\n".join(f"Route {i}: {i+4} trees, {2*i+1} houses, {7*i%13} lamps." for i in range(16))
    variants = {"copy": ("Copy all the following lines exactly. Start with Route 0 and output only the lines.\n"+copied, 192)}
    for count in range(80,145):
        variants[f"archive{count}"] = (archive+"\n".join(notes[:count])+request, 96)
    tk, rows = encode_prompts(args.model, variants)
    names = {"copy": "copy"}
    for key, target in [("edge", 2535), ("cold", 3136)]:
        names[key] = min((k for k in rows if k.startswith("archive")),
                         key=lambda k: abs(len(rows[k][0])-target))
        require(abs(len(rows[names[key]][0])-target) <= 20, "history length outside test")
    cases = {tag: rows[name] for tag, name in names.items()}
    for ids, cap in cases.values():
        require(tk.encode(tk.decode(ids), parse_special=True) == ids and len(ids)+cap < 4096, "round trip")
    write_json(args.out / "history.json", dict(model_sha=HASH, cases=cases,
               text={k: variants[v] for k, v in names.items()}))
    print([(k, len(v[0])) for k, v in cases.items()], flush=True)


def load_inputs(args):
    data = json.loads((args.out / "inputs.json").read_text(encoding="utf8"))
    st = args.model.stat()
    require(data["model_sha"] == HASH and data["bytes"] == st.st_size and
            data["modified"] == st.st_mtime_ns, "model changed since hash")
    if (args.out / "history.json").is_file():
        extra = json.loads((args.out / "history.json").read_text(encoding="utf8"))
        require(extra["model_sha"] == HASH and not (set(extra["cases"]) & set(data["cases"])), "history")
        data["cases"].update(extra["cases"])
    return data["cases"]


def settings(mode):
    common = dict(STRATA_MUSE_DIRECT_LOAD="0", STRATA_MUSE_STORAGE_METRICS="1", STRATA_PSEUDO_SI="0",
                  STRATA_MUSE_LOOKUP="0", STRATA_MUSE_NGRAM_OVERLAP="0", STRATA_FAST_WEIGHT_KV="off")
    if mode == "serial":
        common.update(STRATA_MUSE_SERIAL_PREFILL="1", STRATA_MUSE_GRAPH="0")
    elif mode != "standard":
        rows = int(re.search(r"\d+", mode)[0])
        common.update(STRATA_MUSE_PREFILL_ROWS=str(rows), STRATA_MUSE_GRAPH="1",
                      STRATA_MUSE_PP_TAIL="1", STRATA_MUSE_GRAPH_INPUT="1")
        if "roof" in mode:
            common.update(STRATA_PSEUDO_SI="1", STRATA_MUSE_ROOFLINE="1")
        if "fused" in mode:
            common.update(STRATA_MUSE_FUSED_OPS="1", STRATA_MUSE_GQA_ATTN="1")
        if "tc" in mode:
            common.update(STRATA_MUSE_Q4_TC32="1")
        if "split" in mode:
            common.update(STRATA_KQ_SPLIT="1")
        if "pack" in mode:
            common.update(STRATA_MUSE_Q4_85_SM86="rows2direct", STRATA_MUSE_Q4_85_SM120="rows2")
        if "mix" in mode:
            common.update(STRATA_MUSE_MIXED_BATCH="1")
        if "lookup" in mode:
            common.update(STRATA_MUSE_LOOKUP="1", STRATA_MUSE_NGRAM_OVERLAP="1")
        if "pipe" in mode:
            common.update(STRATA_MUSE_VERIFY_PIPELINE="1")
    return common


def launch(args):
    return [str(args.exe.resolve()), "--model", str(args.model.resolve()), "--gpus", "0,1",
            "--reserve-mib", str(args.reserve), "--ram-budget-mib", "0", "--ctx", "4096",
            "--qsa-index", "off"] + (["--muse-log-pages", str(args.log_pages)] if args.log_pages else [])


def bench(args):
    inputs = load_inputs(args)
    dest = args.out / args.tag
    dest.mkdir(exist_ok=False)
    cmd = launch(args) + ["--serve"]
    env = {k: v for k, v in os.environ.items() if not k.startswith("STRATA_")}
    cfg = settings(args.mode)
    env.update(cfg)
    names, meters = zip(*(nvml_meter(d) for d in [0, 1]))
    def sample():
        return [m() for m in meters]
    readings = [sample()]
    done = threading.Event()
    def track():
        while not done.wait(.01):
            readings.append(sample())
    worker = threading.Thread(target=track, daemon=True)
    worker.start()
    receipt = dict(cmd=cmd, settings=cfg, mode=args.mode, model_sha=HASH, exe_sha=sha(args.exe),
                   inputs_sha=sha(args.out / "inputs.json"), gpus=names, before=readings[0], interval_ms=10)
    if (args.out / "history.json").exists():
        receipt["history_sha"] = sha(args.out / "history.json")
    write_json(dest / "run.json", receipt)
    log = dest / "native.log"
    try:
        with log.open("w", encoding="utf8") as err, subprocess.Popen(
                cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=err,
                env=env, text=True, encoding="ascii", errors="replace") as proc:
            limit = threading.Timer(1200, proc.kill)
            limit.start()
            try:
                while True:
                    line = proc.stdout.readline()
                    require(line and not line.startswith("ERR"), "startup error " + str(log))
                    if line.startswith("READY "):
                        break
                msg = log.read_text(encoding="utf8", errors="replace")
                require("52 layers" in msg and "54 visits" not in msg and all(n in msg for n in names)
                        and "layers [" in msg, "unexpected model or split")
                print(args.tag, [s for s in msg.splitlines() if "layers [" in s or "prefill batch" in s],
                      flush=True)
                order = [(0, "warm", inputs["ja"][0], 5)]
                for r in range(args.trials):
                    keys = args.cases.split(",")
                    for key in (keys if r % 2 == 0 else keys[::-1]):
                        ids, cap = inputs[key]
                        order.append((r + 1, key, ids, args.limit or cap))
                for trial, key, prompt, cap in order:
                    first = len(readings)
                    initial = sample()
                    start = time.perf_counter()
                    proc.stdin.write(f"GEN {cap} temperature=0 penalty_repeat=1 " +
                                     ",".join(map(str, prompt)) + "\n")
                    proc.stdin.flush()
                    ids = []
                    chunks = []
                    while True:
                        line = proc.stdout.readline()
                        require(line and not line.startswith("ERR"), "generation failed " + str(log))
                        if line.startswith("PP "):
                            chunks.append(int(line.split()[1]))
                        if line.startswith("T "):
                            ids.append(int(line.split()[1]))
                        if line.startswith("DONE "):
                            _, n, pp, ms, dec, stop, *rest = line.split()
                            break
                    wall = time.perf_counter() - start
                    require(len(ids) == int(n) and len(prompt) == int(pp) and stop in ("length", "stop"),
                            "incomplete result")
                    peak = list(map(max, zip(initial, *readings[first:])))
                    # This server emits its EOS/EOT, and the prompt predicts the first ID.
                    steps = len(ids) - 1
                    record = dict(trial=trial, key=key, prompt=len(prompt), cap=cap, ids=ids,
                                  stop=stop, pp_ms=float(ms), dec_ms=float(dec), wall_s=wall, chunks=chunks,
                                  pp_tps=len(prompt)*1000/float(ms), dec_tps=steps*1000/max(.01, float(dec)),
                                  steps=steps, extra=rest, before=initial, peak=peak)
                    write_json(dest / f"{key}-{trial}.json", record)
                    print(args.tag, trial, key, len(prompt), len(ids), stop, "pp", round(record["pp_tps"], 2),
                          "dec", round(record["dec_tps"], 2), flush=True)
                proc.stdin.close()
                require(proc.wait(timeout=60) == 0, "nonzero exit")
            finally:
                limit.cancel()
                if proc.poll() is None:
                    proc.kill()
    finally:
        done.set()
        worker.join()
        receipt.update(peak=list(map(max, zip(*readings))), samples=len(readings))
        write_json(dest / "run.json", receipt)


if __name__ == "__main__":
    cli = argparse.ArgumentParser()
    cli.add_argument("model", type=Path)
    cli.add_argument("exe", type=Path)
    cli.add_argument("out", type=Path)
    cli.add_argument("tag")
    cli.add_argument("--mode", default="standard")
    cli.add_argument("--trials", type=int, default=1)
    cli.add_argument("--limit", type=int)
    cli.add_argument("--log-pages", type=int, default=0)
    cli.add_argument("--reserve", type=int, default=1536)
    cli.add_argument("--cases", default="ja,en,code,table")
    a = cli.parse_args()
    a.out.mkdir(exist_ok=True, parents=True)
    {"freeze": freeze, "history": add_history}.get(a.tag, bench)(a)
