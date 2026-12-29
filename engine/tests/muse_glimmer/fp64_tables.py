"""Check and stage only the fixed numerical data already in Strata for the audit build."""
from pathlib import Path
import hashlib
import re
import struct
import sys


def write(out):
    home = Path(__file__).resolve().parents[2]
    source = home / "include/strata/quant/strata-quant-common.h"
    text = source.read_text(encoding="utf8").split("iq3s_grid, 512)", 1)[1].split("TABLE_END", 1)[0]
    numbers = re.findall(r"0x[0-9a-fA-F]{8}\b", text)
    # The IQ3_S and IQ4_XS dictionaries are fixed by the on-disk encodings.
    little = struct.pack("<512I", *(int(value, 16) for value in numbers))
    if hashlib.sha256(little).hexdigest() != "bd1af4945a1717c65610b0284e4628b9a1ba3b306fae3a06f6e5f597356e349f":
        raise ValueError("IQ3_S codebook has changed")
    body = source.read_text(encoding="utf8").split("kvalues_iq4nl, 16)", 1)[1].split("TABLE_END", 1)[0]
    levels = re.findall(r"-?\d+", body)
    raw = struct.pack("<16b", *map(int, levels))
    if hashlib.sha256(raw).hexdigest() != "61aa47540aa024b5d6ddaa839b84ffe59f3d5a349af5c6c7ffcb5e0474b46163":
        raise ValueError("IQ4_XS codebook has changed")
    out.mkdir(parents=True, exist_ok=True)
    (out / 'fp64_iq4_levels.inc').write_text(','.join(levels) + '\n', encoding='ascii')
    (out / 'fp64_iq3_grid.inc').write_text(',\n'.join(numbers) + '\n', encoding='ascii')


if __name__ == '__main__':
    write(Path(sys.argv[1]))
