"""Collect protected Muse Dense traces, then audit a sealed collection on both GPUs."""

from __future__ import annotations

import argparse
import csv
import hashlib
import json
import logging
import math
import os
import re
import struct
import subprocess
import sys
import time
from dataclasses import dataclass
from pathlib import Path

# The sibling module is also used by the project's standalone GGUF digest tool.
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
try:
    from muse_weight_io import model_io
finally:
    sys.path.pop(0)

PROMPT = [11, 22, 33]
LAYERS, HIDDEN, VOCAB = 52, 6656, 202048
TEACHER_EXTRA, MAX_STEPS = 3, 32
TOOLS = ("model", "engine", "cpu", "oracle")
DUMP = "STRATA_MUSE_GLIMMER_DUMP"
SOURCES = ("gpu0", "gpu1", "cpu")
LOG = logging.getLogger("dense")


def require(ok: bool, reason: str) -> None:
    """Keep all evidence checks active under python -O."""
    if not ok:
        raise ValueError(reason)


def sha(path: Path) -> str:
    """Close the file before any child can acquire MuseFileGuard."""
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def pin(text: str) -> str:
    """Accept one full digest, never an abbreviated fingerprint."""
    if not re.fullmatch("[0-9a-fA-F]{64}", text):
        raise argparse.ArgumentTypeError("expected a SHA-256 digest")
    return text.lower()


def absolute(text: str) -> Path:
    """Accept absolute paths to avoid implicit cwd and PATH lookup."""
    path = Path(text)
    if not path.is_absolute() or str(path).startswith(("\\\\", "//")):
        raise argparse.ArgumentTypeError("expected an absolute local path")
    if path.is_symlink() or path.is_junction():
        raise argparse.ArgumentTypeError("unexpected path redirection")
    return path.resolve()


def save(path: Path, data: object) -> str:
    """Use exclusive creation. The caller writes the final manifest last."""
    payload = (json.dumps(data, sort_keys=True, indent=2, allow_nan=False) + "\n").encode()
    with path.open("xb") as out:
        out.write(payload)
    return hashlib.sha256(payload).hexdigest()


def snapshot(root: Path, skip: str = "") -> dict[str, str]:
    """Do not follow aliases, including hard links between evidence files."""
    result = {}
    for path in sorted(root.rglob("*")):
        require(not path.is_symlink() and not path.is_junction(), "redirected evidence")
        if path.is_dir():
            continue
        require(path.is_file() and path.stat().st_nlink == 1, f"aliased evidence: {path.name}")
        name = path.relative_to(root).as_posix()
        if name != skip:
            result[name] = sha(path)
    return result


def pci(address: str) -> str:
    """Normalize nvidia-smi's eight-digit PCI domain to the CUDA spelling."""
    match = re.fullmatch(r"(?:0000)?([\da-f]{4}:[\da-f]{2}:[\da-f]{2}\.[0-7])", address.lower())
    if not match:
        raise ValueError("bad PCI address")
    return match[1]


def cards(text: str) -> list[dict[str, str]]:
    """CUDA_DEVICE_ORDER=PCI_BUS_ID need not agree with nvidia-smi indices."""
    result = []
    for row in csv.reader(text.splitlines(), skipinitialspace=True):
        index, name, bus, uuid = [value.strip() for value in row]
        require(index.isdecimal() and re.fullmatch(r"GPU-[0-9A-Fa-f]{8}-(?:[0-9A-Fa-f]{4}-){3}[0-9A-Fa-f]{12}", uuid) is not None,
                "invalid nvidia-smi device identity")
        result.append(dict(index=index, name=name, pci=pci(bus), uuid=uuid.lower()))
    require(len(result) == 2, "expected two visible GPUs")
    for key in ("index", "pci", "uuid"):
        require(result[0][key] != result[1][key], f"duplicate {key}")
    require({row["name"] for row in result} == {
        "NVIDIA GeForce RTX 3080", "NVIDIA GeForce RTX 5060 Ti"
    }, "expected RTX 3080 and RTX 5060 Ti")
    return sorted(result, key=lambda card: card["pci"])


def environment(dump: Path | None) -> dict[str, str]:
    """Pass the OS runtime environment but no inherited tuning, secrets or masks."""
    keep = {"PATH", "SYSTEMROOT", "WINDIR", "TEMP", "TMP", "USERPROFILE", "LOCALAPPDATA",
            "APPDATA", "PROGRAMDATA", "SYSTEMDRIVE", "PROGRAMFILES", "COMMONPROGRAMFILES"}
    env = {k: v for k, v in os.environ.items() if k.upper() in keep}
    env["CUDA_DEVICE_ORDER"] = "PCI_BUS_ID"
    if dump is not None:
        env[DUMP] = str(dump)
    return env


@dataclass
class Job:
    """A single fresh evidence directory and an explicitly pinned toolchain."""

    root: Path
    paths: dict[str, Path]
    hashes: dict[str, str]
    count: int

    def verify(self, tool: str) -> None:
        """Never retain either project mutex across a native process launch."""
        if tool != "smi":
            with model_io():
                require(sha(self.paths["model"]) == self.hashes["model"], "model SHA-256 mismatch")
        require(sha(self.paths[tool]) == self.hashes[tool], f"{tool} SHA-256 mismatch")

    def run(self, tool: str, tag: str, args: list[str], dump: Path | None = None) -> tuple[int, str]:
        """Log a process without shell parsing. Preserve native mismatch exit code 3."""
        argv = [str(self.paths[tool]), *args]
        env = environment(dump)
        stdout = self.root / f"{tag}.stdout"
        stderr = self.root / f"{tag}.stderr"
        LOG.info("%s preflight", tag)
        self.verify(tool)
        start = time.monotonic()
        try:
            with stdout.open("xb") as out, stderr.open("xb") as err:
                result = subprocess.run(argv, env=env, cwd=self.root, stdin=subprocess.DEVNULL,
                                        stdout=out, stderr=err, timeout=60 if tool == "smi" else 43200,
                                        check=False)
        finally:
            elapsed = time.monotonic() - start
            self.verify(tool)
        rc = result.returncode
        save(self.root / f"{tag}.json", dict(argv=argv, tool=tool, rc=rc, seconds=elapsed,
             cuda_order=env["CUDA_DEVICE_ORDER"], dump=env.get(DUMP), binary_sha256=self.hashes[tool],
             model_sha256=None if tool == "smi" else self.hashes["model"]))
        require(rc == 0 or (tool == "oracle" and rc == 3), f"{tag} exit {rc}, see {stderr}")
        require(stdout.stat().st_size <= 1 << 20, f"oversized stdout: {tag}")
        LOG.info("%s complete, exit %d", tag, rc)
        return rc, stdout.read_text(encoding="utf-8", errors="replace")

    def identify(self) -> list[dict[str, str]]:
        """Record the physical devices independently in each phase."""
        _, data = self.run("smi", "devices", ["--query-gpu=index,name,pci.bus_id,uuid",
                                             "--format=csv,noheader,nounits"])
        return cards(data)

    def contract(self) -> dict:
        """Bind the invocation to the same collector, artifacts and prompt."""
        return dict(version=1, collector=sha(Path(__file__)), paths={k: str(p) for k, p in self.paths.items()},
                    sha256=self.hashes, prompt=PROMPT, count=self.count, stop="fixed_count")

    def cuda(self, device: int, ids: list[int], dump: Path | None = None) -> str:
        """Only a teacher call may write per-layer data."""
        args = ["--family", "muse-glimmer", "--model", str(self.paths["model"]), "--device", str(device),
                "--qsa-index", "off", "--engram-dtype", "off", "--reserve-mib", "1536",
                "--ram-budget-mib", "12288", "--ctx", "128", "--tokens", ",".join(map(str, ids)),
                "--n", "0" if dump else str(self.count)]
        if dump:
            args += ["--trace-logits", "--dump-logits", str(dump / "logits.f32")]
        return self.run("engine", f"gpu{device}-{'trace' if dump else 'generate'}", args, dump)[1]

    def cpu(self, path: Path, ids: list[int]) -> list[int]:
        """strata_trace writes embedding, 52 residuals and logits for each causal step."""
        self.run("cpu", path.stem, [str(self.paths["model"]), str(path), *map(str, ids)])
        width = (LAYERS + 1) * HIDDEN + VOCAB
        require(path.stat().st_size == 4 * width * len(ids), "CPU trace size")
        tops = []
        with path.open("rb") as stream:
            for _ in ids:
                stream.seek(4 * (width - VOCAB), 1)
                scores = struct.unpack(f"<{VOCAB}f", stream.read(4 * VOCAB))
                require(all(map(math.isfinite, scores)), "nonfinite CPU score")
                tops.append(scores.index(max(scores)))
        return tops

    def cpu_generation(self, teacher: list[int]) -> list[int]:
        """On a divergence, feed only the CPU's own history to subsequent passes."""
        tops = self.cpu(self.root / "cpu" / "cpu.f32", teacher)
        ids = list(PROMPT)
        for i in range(self.count):
            if ids == teacher[:len(ids)]:
                token = tops[len(ids) - 1]
            else:
                token = self.cpu(self.root / f"cpu-replay-{i}.f32", ids)[-1]
            ids.append(token)
        return ids[len(PROMPT):]


def generated(text: str, count: int) -> list[int]:
    """Do not accept partial or concatenated engine runs."""
    lines = [line for line in text.splitlines() if line.startswith("gen:")]
    require(len(lines) == 1 and re.fullmatch(r"gen:(?: [0-9]{1,6})+", lines[0]) is not None,
            "missing or malformed generation")
    ids = [int(item) for item in lines[0].split()[1:]]
    require(len(ids) == count and all(n < VOCAB for n in ids), "invalid generation length or ID")
    return ids


def trace_files(directory: Path, steps: int) -> None:
    """Verify CUDA dumps before passing them to the C++ finite-value checker."""
    expected = {f"step{t}_layer{layer}.f32": HIDDEN * 4 for t in range(steps) for layer in range(LAYERS)}
    expected["logits.f32"] = steps * VOCAB * 4
    actual = {p.name: p.stat().st_size for p in directory.iterdir()}
    require(actual == expected, f"missing, extra or truncated trace in {directory.name}")


def collect(job: Job) -> int:
    """Keep fresh generation and forced traces separate, including after a failure."""
    job.root.mkdir()
    hardware = job.identify()
    predictions = {}
    for i in (0, 1):
        predictions[f"gpu{i}"] = generated(job.cuda(i, PROMPT), job.count)
    teacher = PROMPT + predictions["gpu0"][:TEACHER_EXTRA]
    for key in SOURCES:
        directory = job.root / key
        directory.mkdir()
        if key == "cpu":
            predictions[key] = job.cpu_generation(teacher)
        else:
            output = job.cuda(int(key[-1]), teacher, directory)
            require(f"trace: {len(teacher)} rows" in output.splitlines(), "incomplete teacher pass")
            trace_files(directory, len(teacher))
        for filename, ids in (("tokens.txt", teacher), ("gen.txt", predictions[key])):
            with (directory / filename).open("x", encoding="ascii") as stream:
                stream.write(" ".join(map(str, ids)) + "\n")
    manifest = dict(contract=job.contract(), devices=hardware, teacher=teacher,
                    generated=predictions, files=snapshot(job.root))
    digest = save(job.root / "manifest.json", manifest)
    LOG.info("manifest_sha256=%s", digest)
    return 0


def verify_collection(job: Job, run: Path, expected: str) -> dict:
    """The pin comes from collect's output, never from the directory being checked."""
    path = run / "manifest.json"
    require(path.stat().st_size <= 4 << 20, "oversized manifest")
    raw = path.read_bytes()
    require(hashlib.sha256(raw).hexdigest() == expected, "collection manifest SHA-256 mismatch")
    saved = json.loads(raw)
    require(isinstance(saved, dict) and set(saved) == {"contract", "devices", "files", "generated", "teacher"},
            "invalid collection manifest")
    require(saved["contract"] == job.contract(), "toolchain or generation conditions changed")
    require(saved["files"] == snapshot(run, "manifest.json"), "trace or execution record changed")
    return saved


def verify_audit(folder: Path, device: int, card: dict[str, str], output: str, rc: int, steps: int) -> None:
    """Code 3 denotes a measured ID mismatch only when the native report is complete."""
    identity = re.findall(r"^gpu=(\d+) name=(.+?) pci=(\S+) sm=", output, re.MULTILINE)
    require(len(identity) == 1, "missing or ambiguous oracle device")
    ordinal, name, bus = identity[0]
    require(int(ordinal) == device and name == card["name"] and pci(bus) == card["pci"],
            "oracle used a different GPU")
    for filename in ("COMPLETE", "summary.txt", "inventory.csv", "layers.csv", "layer_totals.csv",
                     "greedy.csv", "logits.csv"):
        require((folder / filename).stat().st_size > 0, f"incomplete audit output {filename}")
    require((folder / "teacher.f64").stat().st_size == steps * VOCAB * 8, "incomplete FP64 scores")
    summary = (folder / "summary.txt").read_text(encoding="utf-8")
    require(re.findall(r"\ball_ids_match=(\d+)\b", summary) == [str(int(rc == 0))],
            "oracle exit and report disagree")


def audit(job: Job, run: Path, expected: str) -> int:
    """Recheck the same evidence for both independent FP64 passes."""
    require(not job.root.is_relative_to(run), "audit output under collection directory")
    saved = verify_collection(job, run, expected)
    job.root.mkdir()
    hardware = job.identify()
    require(hardware == saved["devices"], "GPU identity changed")
    sources = []
    for key in SOURCES:
        sources.extend(["--cpu" if key == "cpu" else "--cuda", key, str(run / key)])
    codes = []
    for i in (0, 1):
        folder = job.root / f"oracle{i}"
        args = [str(i), str(job.paths["model"]), str(folder), str(len(PROMPT)), str(job.count), *sources]
        rc, output = job.run("oracle", folder.name, args)
        verify_collection(job, run, expected)
        verify_audit(folder, i, hardware[i], output, rc, len(saved["teacher"]))
        codes.append(rc)
    report = dict(manifest_sha256=expected, collection=str(run), devices=hardware,
                  contract=job.contract(), exit_codes=codes, files=snapshot(job.root))
    digest = save(job.root / "audit.json", report)
    LOG.info("audit_sha256=%s oracle_exit_codes=%s", digest, codes)
    return max(codes)


def main(argv: list[str] | None = None) -> int:
    """Take all input hashes from the caller and refuse reused destinations."""
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("phase", choices=("collect", "audit"))
    parser.add_argument("--run", required=True, type=absolute)
    parser.add_argument("--out", type=absolute, help="New audit directory outside --run")
    parser.add_argument("--manifest-sha256", type=pin, help="Digest printed by collect")
    parser.add_argument("--count", type=int, default=4, choices=range(4, MAX_STEPS - len(PROMPT) + 2))
    for tool in TOOLS:
        parser.add_argument(f"--{tool}", type=absolute, required=True)
        parser.add_argument(f"--{tool}-sha256", type=pin, required=True)
    parser.add_argument("--smi", type=absolute, default=os.path.join(os.environ.get("SystemRoot", ""),
                                                                   "System32", "nvidia-smi.exe"))
    parser.add_argument("--smi-sha256", type=pin)
    args = parser.parse_args(argv)
    if args.phase == "audit" and not (args.out and args.manifest_sha256):
        parser.error("audit needs --out and --manifest-sha256")
    if args.phase == "collect" and (args.out or args.manifest_sha256):
        parser.error("collect does not accept --out or --manifest-sha256")
    paths = {key: getattr(args, key) for key in (*TOOLS, "smi")}
    hashes = {key: getattr(args, f"{key}_sha256") for key in TOOLS}
    try:
        for name, path in paths.items():
            require(path.is_file() and path.stat().st_size > 0, f"missing {name}")
            require(name == "model" or path.suffix.lower() == ".exe", f"expected native {name} executable")
        require(len({(p.stat().st_dev, p.stat().st_ino) for p in paths.values()}) == len(paths),
                "duplicate input files")
        hashes["smi"] = args.smi_sha256 or sha(args.smi)
        require(len(set(hashes.values())) == len(paths), "duplicate input hashes")
        for key in ("engine", "cpu", "oracle", "smi"):
            require(sha(paths[key]) == hashes[key], f"{key} SHA-256 mismatch")
        job = Job(args.out or args.run, paths, hashes, args.count)
        if args.phase == "collect":
            return collect(job)
        return audit(job, args.run, args.manifest_sha256)
    except (OSError, ValueError, RuntimeError, MemoryError, subprocess.SubprocessError, struct.error) as exc:
        LOG.error("incomplete %s: %s", args.phase, exc)
        return 2


if __name__ == "__main__":
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(message)s", stream=sys.stdout)
    sys.exit(main())
