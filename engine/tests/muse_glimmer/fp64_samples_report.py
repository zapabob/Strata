"""Aggregate the exact window comparisons. Keep unrounded residuals visible."""
from collections import defaultdict
from pathlib import Path
import csv
import json
import math
import argparse

from fp64_ranges import check_payload, models, require, sha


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
    if "cpu_dot_error" in pairs[0][1]:
        per_dot = [float(x["cpu_dot_error"]) for _, x in pairs]
        stats["cpu_dot"] = dict(max_abs=max(per_dot),
                                rmse=math.sqrt(math.fsum(x*x for x in per_dot)/len(pairs)),
                                worst=pairs[per_dot.index(max(per_dot))][0]["index"],
                                failed=sum(int(x["cpu_dot_failed"]) for _, x in pairs))
        for field in ("extra_outside", "half_outside"):
            stats[field] = sum(int(x[field]) for _, x in pairs)
        stats["extra_elements"] = {engine: sum(r["elements"] for r, x in pairs if x["host_extra"] == engine)
                                   for engine in ("glimmer", "hy4")}
    stats["cpu_cuda"] = sum(int(x["cpu_cuda"]) for _, x in pairs)
    stats["gemv"] = dict(max_abs=float(row["gemv_error"]), worst=worst["index"],
                         rmse=math.sqrt(math.fsum(float(x["gemv_error"])**2 for _, x in pairs)/len(pairs)),
                         failed=sum(int(x["gemv_failed"]) for _, x in pairs))
    return stats


def write_types(path, devices):
    # Keep one public row per board and storage type. No sampled bytes or paths.
    with path.open("w", newline="", encoding="ascii") as out:
        writer = csv.writer(out, lineterminator="\n")
        writer.writerow(["device", "type", "tensors", "windows", "elements", "bytes",
                         "cpu_max", "cpu_rmse", "cpu_unequal", "cpu_outside", "cpu_nonfinite",
                         "cuda_max", "cuda_rmse", "cuda_unequal", "cuda_outside", "cuda_nonfinite",
                         "cpu_cuda", "half_outside", "host_extra_outside",
                         "cpu_dot_max", "cpu_dot_rmse", "cpu_dot_failed", "cpu_dot_worst_window",
                         "gemv_max", "gemv_rmse", "gemv_failed", "gemv_worst_window"])
        for i, device in enumerate(devices):
            for kind, s in device["groups"].items():
                if "/" in kind:
                    continue
                decoded = [s[k][field] for k in ("cpu", "cuda")
                           for field in ("max_abs", "rmse", "unequal", "outside", "nonfinite")]
                products = [s[k][field] for k in ("cpu_dot", "gemv")
                            for field in ("max_abs", "rmse", "failed", "worst")]
                writer.writerow([i, kind, s["tensors"], s["windows"], s["elements"], s["bytes"],
                                 *decoded, s["cpu_cuda"], s["half_outside"], s["extra_outside"], *products])


def report(root, comparison=None):
    output = comparison if comparison is not None else root
    def read(name):
        return json.loads((root/name).read_bytes())
    headers = read("headers.json")
    notes = read("samples.json")
    profile = notes.get("profile", "six")
    pins = models(profile)
    expected = [(m, part) for m in pins for part in m["files"]]
    for header, (pin, part) in zip(headers, expected, strict=True):
        require(header["repo"] == pin["repo"] and header["revision"] == pin["revision"]
                and header["file"] == part["file"] and header["received"] == part["header"]
                and header["sha256"] == part.get("sha256", header["sha256"]), "header plan mismatch")
    blob = (root / "windows.bin").read_bytes()
    digest = check_payload(profile, blob, notes["samples"])
    require(len(blob) == notes["received"] and digest == notes["sha256"], "packed weights changed")
    pos = 0
    for i, r in enumerate(notes["samples"]):
        require(i == r["index"] and r["bytes"] > 0 and
                sha(blob[pos:pos+r["bytes"]]) == r["sha256"], "weight selection changed")
        pos += r["bytes"]
    require(pos == len(blob), "unexpected tensor bytes")
    received = sum(x["received"] for x in headers)
    results = dict(profile=profile, headers=received, tensor_bytes=notes["received"],
                   payload=notes["sha256"], http_body=received+notes["received"],
                   inventory=sum(sum(m["counts"].values()) for m in pins), devices=[])
    failures = []
    for device in (0, 1):
        name = f"gpu{device}"
        path = output / (name+".csv")
        with path.open(encoding="utf8", newline="") as f:
            pairs = list(zip(notes["samples"], csv.DictReader(f), strict=True))
        groups = defaultdict(list)
        for r, d in pairs:
            require(r["index"] == int(d["index"]) and r["elements"] == int(d["n"])
                    and r["type"] == d["type"], "CSV order/shape mismatch")
            require(profile == "six" or "cpu_dot_error" in d, "incomplete audit")
            counts = ["cpu_cuda", *[k + suffix for k in ("cpu", "cuda")
                                    for suffix in ("_unequal", "_outside", "_nonfinite")]]
            if "cpu_dot_error" in d:
                counts.extend(("extra_outside", "half_outside"))
                code = r["code"]
                host = "glimmer" if code <= 30 or code in (39, 40, 42) else "hy4" if code == 43 else "none"
                if comparison is not None:
                    host = "separate"
                require(d["host_extra"] == host, "incomplete host coverage")
            require(all(0 <= int(d[key]) <= r["elements"] for key in counts), "invalid element count")
            for k in ("cpu", "cuda"):
                require(0 <= int(d[k+"_worst"]) < r["elements"] and
                        all(math.isfinite(float(d[k+s])) and float(d[k+s]) >= 0 for s in ("_max", "_ss")),
                        "invalid error statistics")
            for k in ("gemv", "cpu_dot"):
                if k + "_error" in d:
                    error, limit = float(d[k+"_error"]), float(d["gemv_bound"])
                    require(0 <= error < math.inf and 0 <= limit < math.inf and
                            int(d[k+"_failed"]) == int(error > limit), "invalid dot-product result")
            groups[r["type"]].append((r, d))
            groups[str(r["model"])+"/"+r["type"]].append((r, d))
        require(all(f"{i}/{t}" in groups for i, m in enumerate(pins) for t in m["counts"]),
                "incomplete type coverage")
        identity = (output / (name+".log")).read_text(encoding="utf8").splitlines()[0]
        require(identity.startswith(f"device={device} name=") and " pci=" in identity, "device mismatch")
        if device:
            require(identity.split(" pci=")[1].split()[0] != results["devices"][0]["identity"].split(
                " pci=")[1].split()[0], "duplicate physical GPU")
        result = dict(identity=identity, csv_sha256=sha(path.read_bytes()), total=summarize(pairs),
                      groups={key: summarize(rows) for key, rows in sorted(groups.items())})
        if comparison is not None:
            from fp64_strata_report import read_rows

            official = read_rows(output / f"reference{device}.csv", pairs)
            result["strata"] = official
            if any(group[key] for group in official["groups"].values() for key in
                   ("cpu_diff", "cuda_diff", "reference_fp32_diff", "nonfinite", "decoded_dot_failed")):
                failures.append(name + "/strata")
            print(name, "Strata", official["windows"], "unsupported", official["unsupported_windows"])
        results["devices"].append(result)
        stats = result["total"]
        if (stats["cpu_cuda"] or stats["gemv"]["failed"] or stats.get("cpu_dot", {}).get("failed")
                or stats.get("half_outside") or stats.get("extra_outside")
                or any(stats[k]["outside"] or stats[k]["nonfinite"] for k in ("cpu", "cuda"))):
            failures.append(name)
        print(name, stats["elements"], stats["cuda"]["max_abs"], stats["cuda"]["rmse"],
              stats["cuda"]["unequal"], stats["gemv"])
    (output / "summary.json").write_text(json.dumps(results, indent=2, allow_nan=False)+"\n", encoding="utf8")
    require(not failures, f"differences above thresholds on {failures}")
    if profile == "top":
        write_types(output / "types.csv", results["devices"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("--comparison", type=Path, help="Separate Hakua and pinned Strata results")
    args = parser.parse_args()
    report(args.root, args.comparison)
