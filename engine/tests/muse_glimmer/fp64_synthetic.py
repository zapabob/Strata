"""Deterministic finite mixed rows for the same C/CUDA audit as the range samples."""
import argparse
import json
import struct
from pathlib import Path

from fp64_ranges import TYPES, sha


def block(q, n, variant):
    # Nonuniform data at every lane, including all-high bit planes. Avoid
    # overflow when the result of the *production* FP16 path is requested.
    data = bytearray((j * 71 + j * j * 13 + variant * 41) & 255 for j in range(n))
    if variant == 0:
        data[:] = bytes(n)
    if variant == 1:
        data[:] = bytes([255]) * n
    scale = [0x3C00, 0xB800, 1, 0xB041, 0x3555, 0x8001, 0x0400, 0x3BFF][variant % 8]
    if q == "F32":
        return struct.pack("<I", [0x80000000, 0x3F800000, 1, 0xBFABCDEF][variant % 4])
    if q == "BF16":
        return struct.pack("<H", [0, 0x8000, 1, 0x4001, 0xBFDB][variant % 5])
    if q == "F8_E4M3":
        # Every finite E4M3FN bit pattern, including both signed zeros.
        return bytes([(variant // 127 % 2) * 128 + variant % 127])
    if q == "MXFP4":
        data[0] = [0, 127, 1, 98, 132, 126][variant % 6]
    elif q == "NVFP4":
        data[:4] = bytes([0, 1, 56, 126])
    elif q == "IQ1_M":
        for k in range(4):
            j = 49 + 2*k
            data[j] = (data[j] & 15) | (((scale >> (4*k)) & 15) << 4)
    else:
        offset = {"Q2_K": 80, "Q3_K": 108, "Q6_K": 208, "PTQ1_0": 26,
                  "TQ1_0": 52, "TQ2_0": 64}.get(q, 0)
        struct.pack_into("<H", data, offset, scale)
        if q in {"Q4_1", "Q5_1", "Q2_K", "Q4_K", "Q5_K"}:
            struct.pack_into("<H", data, offset+2, 0x0805 if variant & 1 else 0xAC55)
    return bytes(data)


def create(root):
    root.mkdir(exist_ok=False, parents=True)
    payload = bytearray()
    spec = []
    records = []
    for q, (code, width, stride) in TYPES.items():
        # Single block, non-warp-aligned total and maximum supported input.
        for count in (1, 3, 2048 // width):
            data = b"".join(block(q, stride, i) for i in range(count))
            index = len(records)
            spec.append(f"{index} {code} {count}\n")
            payload.extend(data)
            records.append(dict(index=index, type=q, code=code, count=count, elements=count*width,
                                bytes=len(data), sha256=sha(data)))
    (root / "windows.bin").write_bytes(payload)
    (root / "windows.txt").write_text("".join(spec), encoding="ascii")
    (root / "samples.json").write_text(json.dumps(dict(samples=records, sha256=sha(payload)),
                                                 indent=2) + "\n", encoding="ascii")
    print("formats", len(TYPES), "rows", len(records), "elements", sum(r["elements"] for r in records),
          "bytes", len(payload), "sha256", sha(payload))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    create(parser.parse_args().out)
