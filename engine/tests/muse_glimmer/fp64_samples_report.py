"""Aggregate the exact window comparisons. Keep unrounded residuals visible."""
from collections import defaultdict
from pathlib import Path
import csv
import json
import math
import sys

from fp64_ranges import models, require, sha


def summarize(pairs):
    total = sum(r["elements"] for r, _ in pairs)
    stats = dict(elements=total, tensors=len({(r["model"], r["tensor"]) for r, _ in pairs}),
                 windows=len(pairs), bytes=sum(r["bytes"] for r, _ in pairs))
    for place in ("cpu", "cuda"):
        worst, row = max(pairs, key=lambda pair: float(pair[1][place+"_max"]))
        stats[place] = dict(
            max_abs=float(row[place+"_max"]),
            rmse=math.sqrt(math.fsum(float(x[place+"_ss"]) for _, x in pairs)/total),
            worst_index=worst["index"], worst_offset=int(row[place+"_worst"]),
            **{s: sum(int(x[place+"_"+s]) for _, x in pairs)
               for s in ("unequal", "outside", "nonfinite")})
    worst, row = max(pairs, key=lambda pair: float(pair[1]["gemv_error"]))
    stats["cpu_cuda"] = sum(int(x["cpu_cuda"]) for _, x in pairs)
    stats["gemv"] = dict(max_abs=float(row["gemv_error"]), worst=worst["index"],
                         rmse=math.sqrt(math.fsum(float(x["gemv_error"])**2 for _, x in pairs)/len(pairs)),
                         failed=sum(int(x["gemv_failed"]) for _, x in pairs))
    return stats


def report(root):
    def read(name):
        return json.loads((root/name).read_bytes())
    pins = models()
    headers = read("headers.json")
    notes = read("samples.json")
    received = sum(x["received"] for x in headers)
    results = dict(headers=received, tensor_bytes=notes["received"],
                   payload=notes["sha256"], http_body=received+notes["received"],
                   inventory=sum(sum(m["counts"].values()) for m in pins), devices=[])
    failures = []
    for device in (0, 1):
        name = f"gpu{device}"
        path = root / (name+".csv")
        with path.open(encoding="utf8", newline="") as f:
            pairs = list(zip(notes["samples"], csv.DictReader(f), strict=True))
        groups = defaultdict(list)
        for r, d in pairs:
            require(r["index"] == int(d["index"]) and r["elements"] == int(d["n"])
                    and r["type"] == d["type"], "CSV order/shape mismatch")
            groups[r["type"]].append((r, d))
            groups[str(r["model"])+"/"+r["type"]].append((r, d))
        require(all(f"{i}/{t}" in groups for i, m in enumerate(pins) for t in m["counts"]),
                "incomplete type coverage")
        identity = (root / (name+".log")).read_text(encoding="utf8").splitlines()[0]
        result = dict(identity=identity, csv_sha256=sha(path.read_bytes()), total=summarize(pairs),
                      groups={key: summarize(rows) for key, rows in sorted(groups.items())})
        results["devices"].append(result)
        stats = result["total"]
        if stats["cpu_cuda"] or stats["gemv"]["failed"] or any(
                stats[k]["outside"] or stats[k]["nonfinite"] for k in ("cpu", "cuda")):
            failures.append(name)
        print(name, stats["elements"], stats["cuda"]["max_abs"], stats["cuda"]["rmse"],
              stats["cuda"]["unequal"], stats["gemv"])
    (root / "summary.json").write_text(json.dumps(results, indent=2, allow_nan=False)+"\n", encoding="utf8")
    require(not failures, f"differences above thresholds on {failures}")


if __name__ == "__main__":
    report(Path(sys.argv[1]))
