"""Build a copy/literal delta for the exact v0.20.1 Windows engine."""
import hashlib
from pathlib import Path
import struct
import sys

def build(base, patched, destination):
    old, new = base.read_bytes(), patched.read_bytes()
    print('source', hashlib.sha256(old).hexdigest(), 'target', hashlib.sha256(new).hexdigest())
    # PE sections move in multiples of FileAlignment. Check every match byte for byte.
    step = 512
    block = 4096
    index = {hash(old[i:i+block]): i for i in range(0, len(old)-block+1, step)}
    literal = pos = 0
    with destination.open('xb') as out:
        def flush(end):
            if end > literal:
                out.write(struct.pack('<II', 0xffffffff, end-literal))
                out.write(new[literal:end])
        while pos + block <= len(new):
            segment = new[pos:pos+block]
            offset = index.get(hash(segment))
            if offset is None or old[offset:offset+block] != segment:
                pos += step
                continue
            flush(pos)
            size = block
            while pos+size+block <= len(new) and old[offset+size:offset+size+block] == new[pos+size:pos+size+block]:
                size += block
            out.write(struct.pack('<II', offset, size))
            pos += size
            literal = pos
        flush(len(new))

if __name__ == '__main__':
    build(*(Path(arg) for arg in sys.argv[1:]))
