"""Hardware regression. Run with Python, NumPy and the pinned SmolLM2 Q8_0 GGUF."""
import argparse
import ctypes as ct
import hashlib
import json
import re
import subprocess
import sys
import tempfile
import struct
import time
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "terminal/tools"))
from gguf_reader import GGUFFile

SHA = "5a1395716f7913741cc51d98581b9b1228d80987a9f7d3664106742eb06bba83"
PHRASE = [504, 3575, 282, 4649, 314, 7042, 30]  # The capital of France is Paris.
MODES = {"resident": [], "scan": ["--full-scan"], "audit": ["--scan-audit"],
         "greedy": ["--full-scan", "--gpu-greedy"]}


def require(ok, msg):
    if not ok:
        raise RuntimeError(msg)


def fixture(model, path, wrong=0):
    # Fit a tiny JTD1 readout on one phrase. No claim of generalization.
    g = GGUFFile(model)
    sig = 14695981039346656037
    with model.open("rb") as f:
        for b in f.read(g.data_start):
            sig = ((sig ^ b) * 1099511628211) & 0xffffffffffffffff
    rng = np.random.default_rng(141)
    emb = rng.normal(size=(8, 16))
    hidden = rng.normal(size=(32, 48))
    x = np.stack([emb[(i+np.arange(3)) % 7].ravel() for i in range(7)])
    labels = (np.arange(7)+3) % 7
    if wrong:
        # After the first generated Paris, target starts with punctuation.
        labels[(2+wrong) % 7] = (6+wrong) % 7
    features = np.maximum(x @ hidden.T, 0)
    head = np.linalg.lstsq(features, 8*np.eye(8)[labels], rcond=None)[0].T
    with path.open("wb") as f:
        f.write(struct.pack("<4sIIQ", b"JTD1", 49152, 7, sig))
        np.array(PHRASE, "<i4").tofile(f)
        for a in (emb, hidden, np.zeros(32), head, np.zeros(8)):
            np.asarray(a, dtype="<f4").tofile(f)


def nvml_meter(device):
    lib = ct.WinDLL("nvml.dll") if sys.platform == "win32" else ct.CDLL("libnvidia-ml.so.1")
    handle = ct.c_void_p()
    require(lib.nvmlInit_v2() == 0, "NVML init")
    require(lib.nvmlDeviceGetHandleByIndex_v2(device, ct.byref(handle)) == 0, "NVML device")
    name = ct.create_string_buffer(128)
    require(lib.nvmlDeviceGetName(handle, name, 128) == 0, "NVML name")

    def read():
        mem = (ct.c_ulonglong*3)()
        require(lib.nvmlDeviceGetMemoryInfo(handle, ct.byref(mem)) == 0, "NVML memory")
        return mem[2]

    return name.value.decode(), read


def run(args, mode, n, gen, ctx, name, read, dump=None, prompt=None):
    if prompt is None:
        prompt = (PHRASE*((n+6)//7))[:n]
    cmd = [args.exe, "--model", args.model, "--device", str(args.device), "--ctx", str(ctx),
           "--tokens", ",".join(map(str, prompt)), "--n", str(gen), "--scan-metrics", *MODES[mode]]
    if dump:
        cmd.extend(["--dump-logits", dump])
    before = peak = read()
    with subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True) as p:
        start = time.monotonic()
        while p.poll() is None:
            peak = max(peak, read())
            if time.monotonic()-start > 480:
                p.kill()
                raise TimeoutError(mode)
            time.sleep(0.01)
        out = p.communicate()[0]
    require(p.returncode == 0 and name in out and "backend=CUDA" in out, out)
    tokens = list(map(int, re.search(r"gen:([ 0-9]+)", out)[1].split()))
    require(len(tokens) == gen, out)
    pp, dec = map(float, re.findall(r"\(([0-9.]+) ms\)", out))
    data = dict(gpu=name, mode=mode, prompt=n, gen=gen, ctx=ctx, pp_ms=pp, dec_ms=dec,
                pp_tps=n*1000/pp, dec_tps=(gen-1)*1000/dec, board_before=before, board_peak=peak,
                ids=tokens)
    fields = dict(re.findall(r"(\w+)=([\d.eE+-]+)", re.search("scan calls=.*", out)[0]))
    data.update({k: float(v) if k in ("max_abs", "interval_ms", "midpoint") else int(v)
                 for k, v in fields.items()})
    data["h2d"] = data["kv_h2d"] + data["emb_h2d"] + data["streamed_h2d"]
    data["d2h"] = data["kv_d2h"] + data["control_d2h"] + data["logits_d2h"] + 8*data["checked"]
    if mode != "resident":
        t = n + gen - 1
        rows = t + data["rejected"]
        require(data["calls"] == rows*30 and data["host"] == t*23040, out)
        require(data["kv_d2h"] == rows*23040 and data["pinned"] <= 32*1024**2, out)
        if "--scan-audit" in MODES[mode]:
            require(data["checked"] == rows*30*576 and data["max_abs"] < 1e-4, out)
        if data["rounds"]:
            require(data["workspace"] == 61032 and data["greedy"] == gen, out)
            require(data["scheduled"] == data["rounds"] + data["offered"], out)
            require(data["hits"] + data["rounds"] == gen-1, out)
            # One target prefill ID, a fixed eight-word verified packet
            # per round, and only the first chain length in GPU control mode.
            reads = 1 if data["gpu_control"] else data["rounds"]
            require(data["length_reads"] == reads, out)
            require(data["control_d2h"] == 4 + data["rounds"] * 32 + reads * 4, out)
        else:
            require(data["kv_h2d"] == 23040*t*(t+1)//2 and data["workspace"] == 51528, out)
    return data


def emit(data, baseline=None):
    if baseline:
        data["first_diff"] = next((i for i, (x,y) in enumerate(zip(data["ids"], baseline["ids"]))
                                   if x != y), None)
        require(len(data["ids"]) == len(baseline["ids"]), "length mismatch")
    print(json.dumps(data), flush=True)
    require(data.get("first_diff") is None, "target IDs differ")


def server_checks(args, path):
    cmd = [args.exe, "--model", args.model, "--device", str(args.device), "--ctx", "256",
           "--julietta-async", "--julietta-draft", path, "--serve"]
    ids = ",".join(map(str, (PHRASE*5)[:33]))
    req = "GEN 11 temp=0 " + ids
    messages = [req, "GEN 7 temp=0 stop=504 " + ids, "GEN 2 temp=0.7 " + ids, req, "QUIT"]
    out = subprocess.run(cmd, input="\n".join(messages)+"\n", text=True, stdout=subprocess.PIPE,
                         stderr=subprocess.STDOUT, timeout=80, check=True).stdout
    segments = out.split("DONE ")
    tokens = [re.findall(r"^T (\d+)", s, re.M) for s in segments]
    require(len(segments)==4 and tokens[0]==tokens[2] and len(tokens[0])==11, out)
    require(tokens[1]==["7042","30"] and "ERR GPU greedy" in out, out)
    print(json.dumps(dict(case="server_reset_stop_invalid_sampling", device=args.device, passed=True)), flush=True)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("exe", type=Path)
    parser.add_argument("model", type=Path)
    parser.add_argument("device", type=int)
    parser.add_argument("--long", action="store_true")
    args = parser.parse_args()
    args.exe = args.exe.resolve()
    require(hashlib.sha256(args.model.read_bytes()).hexdigest() == SHA, "wrong weights")
    name, read = nvml_meter(args.device)
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp)/"test.jtd"
        fixture(args.model, path)
        MODES["sync"] = ["--julietta-batch", "--julietta-draft", path]
        MODES["async"] = ["--julietta-async", "--julietta-draft", path]
        MODES["batch_audit"] = MODES["async"] + ["--scan-audit"]

        def measure(mode, n, gen, ctx, dump=None, prompt=None):
            return run(args, mode, n, gen, ctx, name, read, dump, prompt)

        peaks = set()
        for n, ctx in [(5, 64), (129, 8192)]:
            a, b = Path(tmp)/"a", Path(tmp)/"b"
            baseline = measure("resident", n, 4, ctx, a)
            check = measure("audit", n, 4, ctx, b)
            diff = np.abs(np.fromfile(a,"<f4")-np.fromfile(b,"<f4"))
            require(diff.size == 49152 and np.isfinite(diff).all(), "invalid logits")
            check["dense_logit_max"] = float(diff.max())
            peaks.add(check["device_peak"])
            emit(check, baseline)
        require(len(peaks)==1, "device allocations grew")
        # Cross a page boundary, abbreviate the last round and audit every lane.
        ref = measure("resident", 61, 16, 128)
        batch = measure("batch_audit", 61, 16, 128)
        emit(batch, ref)
        server_checks(args, path)
        for case, n, prompt in [("repeat", 131, None), ("unseen", 10, [504,913,4834,5634,351,253,4626,338,8634,429])]:
            for i in range(3):
                modes = ["resident", "scan", "greedy", "sync", "async"]
                result = {m: measure(m,n,33,512,prompt=prompt) for m in modes[i:]+modes[:i]}
                for m, data in result.items():
                    data.update(case=case, trial=i+1)
                    emit(data, result["resident"])
                    if case=="repeat" and m in ("sync","async"):
                        require(data["hits"]==25 and data["bonus"]==7 and data["rounds"]==7, data)
                        require(data["reused"]==(6 if m=="async" else 0), data)
                    if case=="unseen" and m in ("sync","async"):
                        require(data["offered"]==0, data)
        ref = measure("resident",33,12,128)
        for wrong in range(1,6):
            fixture(args.model,path,wrong)
            data = measure("async",33,12,128)
            data.update(case="wrong", mismatch_at=wrong)
            emit(data,ref)
            if wrong<5:
                require(data["rejected"]>0, data)
            else:
                require(data["ahead"]>data["reused"], data)
        if args.long:
            data=measure("scan",1537,3,2048)
            require(data["device_peak"] in peaks and data["capacity"]>data["pinned"], data)
            emit(data)


if __name__ == "__main__":
    main()
