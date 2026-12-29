"""Roofline inputs: read exact per-projection byte counts; do not read model payloads."""
import json
import sys
from collections import Counter
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[3]/"terminal/tools"))
from gguf_reader import GGUFFile

def inspect(model):
    g = GGUFFile(model)
    by_layer = [Counter() for _ in range(52)]
    by_role = Counter()
    global_weight = {}
    sizes = {}
    for t in g.tensors:
        if len(t.shape) < 2 or t.shape[1] == 1:
            continue
        n = t.expected_bytes()
        if not n:
            raise ValueError((t.type_name, t.name))
        if t.name.startswith("blk."):
            _, layer, role = t.name.split(".", 2)
            by_layer[int(layer)][t.type_name] += n
            by_role[role + "." + t.type_name] += n
        else:
            global_weight[t.name] = [n,t.type_name]
        sizes[t.name] = [t.shape,t.type_id,n]
    assert all(by_layer) and len(global_weight) == 2
    return dict(layers=by_layer, roles=by_role, globals=global_weight, sizes=sizes)

def roof(d, cut, bw0, bw1, rows):
    # A single generated token traverses both devices in series. For a
    # prompt assume perfect stage overlap, reuse per batch, final head once.
    a = sum(sum(c.values()) for c in d["layers"][:cut])
    b = sum(sum(c.values()) for c in d["layers"][cut:])
    head = d["globals"]["output.weight"][0]
    return dict(cut=cut, left=a,right=b,head=head,rows=rows,
                full_stream_decode=1e9 / (a/bw0+(b+head)/bw1),
                full_stream_prompt=1e9 * rows / max(a/bw0,b/bw1))

if __name__=="__main__":
    data=inspect(Path(sys.argv[1]))
    print(data["globals"], data["roles"])
    data["ideal"] = [roof(data,c,760.08,448.032,n) for c in (20,24,25,26,27,28,29,30)
                     for n in (8,16,32,64,128)]
    Path(sys.argv[2]).write_text(json.dumps(data,indent=2)+"\n",encoding="utf8")
    for row in data["ideal"]:
        if row["rows"]==32: print(row)
