"""Cross-check independent rows without double counting shared Strata decoders."""
import csv
import math
from collections import defaultdict

from fp64_ranges import require, sha


def decoders(code):
    if code in (0, 1, 30):
        return ("glimmer",)
    if code == 43:
        return ("hy4",)
    if 2 <= code <= 29 or code in (39, 40, 42):
        return ("quant", "glimmer")
    return ("unsupported",)


def aggregate(rows):
    n = sum(int(d["n"]) for d in rows)
    worst = max(rows, key=lambda d: float(d["reference_max"]))
    return dict(
        windows=len(rows), elements=n,
        max_abs=float(worst["reference_max"]),
        rmse=math.sqrt(math.fsum(float(d["reference_ss"]) for d in rows) / n),
        worst_index=int(worst["index"]), worst_offset=int(worst["reference_worst"]),
        decoded_dot_max=max(float(d["decoded_dot_error"]) for d in rows),
        **{k: sum(int(d[k]) for d in rows) for k in
           ("cpu_diff", "cuda_diff", "reference_fp32_diff", "nonfinite", "decoded_dot_failed")},
    )


def read_rows(path, pairs):
    groups = defaultdict(list)
    missing = defaultdict(list)
    covered, overlap = [], 0
    with path.open(encoding="ascii", newline="") as stream:
        reader = csv.DictReader(stream)
        require(reader.fieldnames == (
            "index type n decoder reference_max reference_ss reference_worst cpu_diff cuda_diff "
            "reference_fp32_diff nonfinite decoded_dot_error decoded_dot_bound decoded_dot_failed"
        ).split(), "invalid reference columns")
        for sample, candidate in pairs:
            codes = decoders(sample["code"])
            n = sample["elements"]
            if codes[0] == "unsupported":
                missing[sample["type"]].append(n)
            else:
                covered.append(n)
                overlap += int(len(codes) > 1)
            for expected in codes:
                d = next(reader, None)
                require(d is not None and None not in d and None not in d.values()
                        and d["decoder"] == expected and int(d["index"]) == sample["index"]
                        and d["type"] == sample["type"] and int(d["n"]) == n,
                        "incomplete or mismatched reference rows")
                if expected == "unsupported":
                    require(not any(d[k] for k in reader.fieldnames[4:]), "unexpected reference stats")
                    continue
                require(0 <= int(d["reference_worst"]) < n and
                        all(0 <= int(d[k]) <= n for k in
                            ("cpu_diff", "cuda_diff", "reference_fp32_diff", "nonfinite")),
                        "invalid reference counts")
                error, bound = float(d["decoded_dot_error"]), float(d["decoded_dot_bound"])
                require(all(0 <= x < math.inf for x in
                            (float(d["reference_max"]), float(d["reference_ss"]), error, bound))
                        and bound == float(candidate["gemv_bound"])
                        and int(d["decoded_dot_failed"]) == int(error > bound),
                        "invalid reference statistics")
                groups[expected].append(d)
                groups[expected + "/" + sample["type"]].append(d)
        require(next(reader, None) is None, "extra reference rows")
    return dict(
        csv_sha256=sha(path.read_bytes()), windows=len(covered), elements=sum(covered),
        dual_windows=overlap, unsupported_windows=sum(map(len, missing.values())),
        unsupported_elements=sum(map(sum, missing.values())),
        unsupported={k: len(v) for k, v in sorted(missing.items())},
        groups={key: aggregate(values) for key, values in sorted(groups.items())},
    )
