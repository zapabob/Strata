"""Small fail-closed tests for pinned Strata comparator. No weights or network needed."""

from pathlib import Path
import argparse
import struct
import subprocess
import tempfile


def run(program: Path, gpu: int, revision: str) -> None:
    raw = struct.pack("<H", 0x3F80) * 32  # BF16 ones
    expected = struct.pack("<32f", *([1.0] * 32))
    prefix = b"HKOR0001" + revision.encode("ascii")
    record = struct.pack("<5I", 0, 30, 32, len(raw), 2)
    data = prefix + record + raw + expected + b"HKEND001"
    cases = [
        ("identity", data, 0, "official_compare_failures=0"),
        ("revision", data[:8] + b"x" + data[9:], 2, "identity"),
        ("wrong_id", prefix + struct.pack("<I", 1) + data[len(prefix)+4:], 2, "wrong row"),
        ("missing_decoder", prefix + record[:16] + bytes(4) + raw + expected, 2, "missing reference"),
        ("payload", prefix + record + bytes(len(raw)) + expected, 2, "different GGUF"),
        ("short", data[:-9], 2, "short Strata"),
        ("trailing", data+b"x", 2, "trailing Strata"),
        ("difference", prefix + record + raw + bytes(len(expected)) + data[-8:], 1, "official_compare"),
        ("nonfinite", prefix + record + raw + struct.pack("<f", float("nan")) + data[-132:],
         1, "official_compare"),
    ]
    with tempfile.TemporaryDirectory(prefix="hakua-reference-") as tmp:
        work = Path(tmp)
        (work / "plan").write_text("0 30 32\n", encoding="ascii")
        (work / "data").write_bytes(raw)
        for name, blob, code, marker in cases:
            (work / "table").write_bytes(blob)
            result = subprocess.run(
                [str(program), str(gpu), "plan", "data", "candidate.csv", "table", "rows.csv"],
                capture_output=True, check=False, cwd=work, timeout=60,
            )
            output = (result.stdout + result.stderr).decode("utf8", "replace")
            if result.returncode != code or marker not in output:
                raise RuntimeError(f"{name}, code {result.returncode} {output[:600]}")
            print(name, "ok")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("program", type=Path)
    parser.add_argument("revision")
    parser.add_argument("--gpu", type=int, default=0)
    args = parser.parse_args()
    run(args.program.resolve(strict=True), args.gpu, args.revision)
