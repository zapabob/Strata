"""Check the immutable data in Strata without importing production decoding logic."""
import hashlib
import re
import struct
import sys
from pathlib import Path

# Name, byte width per pattern, entries, SHA-256 of the little-endian integers.
GRIDS = [
    ("iq2xxs", 8, 256, "05826b5d3e472a3a78f196be62ac78acf81df0f909626e12ab9fa2a5d490dd54"),
    ("iq2xs", 8, 512, "06e47aaca60b4dc1d9b5a3f34540437058a6b142b4d7a59d5ded769b4d1bf1de"),
    ("iq2s", 8, 1024, "e1aa1473412b0552c2174c30ef22ab4073f6a181b85a17056e8249bd2932fd88"),
    ("iq3xxs", 4, 256, "46e35f5a997efdee6c99ce57854c8a0d4f0ff8ca57e5e8a60c0793ea580acf5d"),
    ("iq3s", 4, 512, "bd1af4945a1717c65610b0284e4628b9a1ba3b306fae3a06f6e5f597356e349f"),
    ("iq1s", 8, 2048, "07540ffc1aeaf6ad4d97e96b0fcc765aae39671d4ae4a27bbd0e796fde167c6a"),
]


def write(out):
    source = Path(__file__).resolve().parents[2] / "include/strata/quant/strata-quant-common.h"
    text = source.read_text(encoding="utf8")
    tables = {}
    for name, width, count, digest in GRIDS:
        body = text.rsplit(name + "_grid, ", 1)[1].split(")", 1)[1].split("TABLE_END", 1)[0]
        numbers = re.findall(rf"0x[0-9a-fA-F]{{{2 * width}}}(?![0-9a-fA-F])", body)
        fmt = "Q" if width == 8 else "I"
        raw = struct.pack(f"<{count}{fmt}", *(int(value, 16) for value in numbers))
        if hashlib.sha256(raw).hexdigest() != digest:
            raise ValueError(f"{name} codebook has changed")
        # Retain the original IQ3_S include name for older standalone audit builds.
        stem = "iq3" if name == "iq3s" else name
        tables[f"fp64_{stem}_grid.inc"] = ",\n".join(numbers)
    body = text.split("kvalues_iq4nl, 16)", 1)[1].split("TABLE_END", 1)[0]
    levels = re.findall(r"-?\d+", body)
    raw = struct.pack("<16b", *map(int, levels))
    if hashlib.sha256(raw).hexdigest() != "61aa47540aa024b5d6ddaa839b84ffe59f3d5a349af5c6c7ffcb5e0474b46163":
        raise ValueError("IQ4 codebook has changed")
    tables["fp64_iq4_levels.inc"] = ",".join(levels)
    # Read the checked-in numeric vector directly. Do not import engine code.
    table = source.parents[3].parent / "terminal/tests/data/tqp/tq2t_lut_f16.hex"
    points = table.read_text(encoding="ascii").splitlines()
    if len(points) != 4096 or not all(re.fullmatch("[0-9a-fA-F]{4}", x) for x in points):
        raise ValueError("invalid trellis grid")
    raw = struct.pack("<4096H", *(int(v, 16) for v in points))
    if hashlib.sha256(raw).hexdigest() != "ee481f151d8947ce8b08817fdf89d0a56d647b6435ceb3df0f079ea748e0e588":
        raise ValueError("trellis codebook has changed")
    tables["fp64_tq_grid.inc"] = ",\n".join("0x" + v for v in points)
    out.mkdir(parents=True, exist_ok=True)
    for name, contents in tables.items():
        (out / name).write_text(contents + "\n", encoding="ascii")


if __name__ == "__main__":
    write(Path(sys.argv[1]))
