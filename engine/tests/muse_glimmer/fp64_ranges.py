"""Fetch only pinned GGUF directories and sampled blocks. No model execution."""
import argparse
import collections
import concurrent.futures
import csv
import hashlib
import json
import pathlib
import re
import subprocess
import time
import urllib.error
import urllib.parse
import urllib.request

Path = pathlib.Path
SOURCES = Path(__file__).with_name("fp64_samples.json")
TOP = Path(__file__).with_name("fp64_hf_top.json")
# Frozen together after the two-device audit. Changing a revision or its
# sampling order requires a new review, even with a self-consistent cache.
TOP_MANIFEST = "5351262f74da3e80adb32b7912a9eaf41b6a4a0cc551cd9f4f241b6dcf1d7fc3"
TOP_PAYLOAD = "dd7e90db41e4da092dcfd7905c2a37cd19bc5a88890e7cefcd039cbc023fe5ef"
TOP_SELECTION = "187c7d87c67cd0f11de4dd17dd4e66bc60117cf93c28d1af0161e651855848c5"
TYPES = {
    "F32": (0, 1, 4),
    "F16": (1, 1, 2),
    "Q4_0": (2, 32, 18),
    "Q4_1": (3, 32, 20),
    "Q5_0": (6, 32, 22),
    "Q5_1": (7, 32, 24),
    "Q8_0": (8, 32, 34),
    "Q2_K": (10, 256, 84),
    "Q3_K": (11, 256, 110),
    "Q4_K": (12, 256, 144),
    "Q5_K": (13, 256, 176),
    "Q6_K": (14, 256, 210),
    "IQ2_XXS": (16, 256, 66),
    "IQ2_XS": (17, 256, 74),
    "IQ3_XXS": (18, 256, 98),
    "IQ1_S": (19, 256, 50),
    "IQ4_NL": (20, 32, 18),
    "IQ3_S": (21, 256, 110),
    "IQ2_S": (22, 256, 82),
    "IQ4_XS": (23, 256, 136),
    "IQ1_M": (29, 256, 56),
    "BF16": (30, 1, 2),
    "TQ1_0": (34, 256, 54),
    "TQ2_0": (35, 256, 66),
    "MXFP4": (39, 32, 17),
    "NVFP4": (40, 64, 36),
    "Q1_0": (41, 128, 18),
    "Q2_0": (42, 64, 18),
    "F8_E4M3": (43, 1, 1),
    "PQ2_0": (142, 128, 34),
    "PTQ1_0": (143, 128, 28),
    "TQ2_T": (144, 128, 34),
    "TQK6": (145, 128, 26),
    "TQK7": (146, 128, 30),
    "TQP5": (147, 128, 42),
    "TQP6": (148, 128, 50),
    "TQP7": (149, 128, 58),
}


def require(condition, msg):
    if not condition:
        raise ValueError(msg)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def validate_pin(m, strict=False):
    repo, rev, files = m["repo"], m["revision"], m["files"]
    require(re.fullmatch(r"[\w.-]+/[\w.-]+", repo, re.ASCII) and ".." not in repo
            and "." not in repo.split("/") and re.fullmatch("[0-9a-f]{40}", rev), "invalid pin")
    require(re.fullmatch(r"[\w.-]+", m["architecture"], re.ASCII)
            and m["counts"] and all(t in TYPES and type(n) is int and n > 0
                                    for t, n in m["counts"].items()), "invalid inventory")
    require(isinstance(files, list) and 1 <= len(files) <= 256, "invalid file list")
    stem = None
    for j, s in enumerate(files):
        name = s["file"]
        require(len(name) <= 512 and re.fullmatch(r"(?:[\w.-]+/)*[\w.-]+\.gguf", name, re.ASCII)
                and not {".", ".."}.intersection(name.split("/")), "invalid relative path")
        if len(files) > 1:
            suffix = f"-{j+1:05}-of-{len(files):05}.gguf"
            require(name.endswith(suffix), "wrong shard order")
            if j == 0:
                stem = name[:-len(suffix)]
            require(stem and name == stem + suffix, "mismatched shard family")
        n = s["header"]
        require(type(n) is int and 24 <= n <= 32 << 20 and not n % 8, "invalid header plan")
        if strict:
            empty = s.get("metadata_only", False)
            require(type(empty) is bool and type(s["size"]) is int and n <= s["size"] < (1 << 63)
                    and empty == (n == s["size"]) and (not empty or (j == 0 and len(files) > 1))
                    and re.fullmatch("[0-9a-f]{64}", s["sha256"]), "invalid header pin")


def models(profile="six"):
    require(profile in ("six", "top"), "unknown source profile")
    top = profile == "top"
    raw = (TOP if top else SOURCES).read_bytes()
    if top:
        require(sha(raw.replace(b"\r\n", b"\n")) == TOP_MANIFEST, "manifest pin mismatch")
    data = json.loads(raw)
    require(len(data) == (48 if top else 6), "unexpected source count")
    seen = set()
    for m in data:
        validate_pin(m, strict=top)
        for s in m["files"]:
            key = (m["repo"], m["revision"], s["file"])
            require(key not in seen, "duplicate source")
            seen.add(key)
    return data


class RangeRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        url = urllib.parse.urlsplit(newurl)
        host = url.hostname or ""
        require(url.scheme == "https" and url.port in (None, 443) and url.username is None
                and (host == "huggingface.co" or host.endswith((".hf.co", ".huggingface.co"))),
                "untrusted redirect")
        return super().redirect_request(req, fp, code, msg, headers, newurl)


def check_headers(response, start, size, total):
    require(response.status == 206, "server did not return partial content")
    h = response.headers
    value = h.get_all("Content-Range", [])
    require(len(value) == 1, "ambiguous Content-Range")
    match = re.fullmatch(r"bytes (\d+)-(\d+)/(\d+)", value[0])
    require(match, "invalid Content-Range")
    a, b, length = map(int, match.groups())
    require(start == a and b == start+size-1 and b < length < (1 << 63)
            and size < length and (total is None or total == length), "unexpected byte range")
    require(h.get_all("Content-Length") == [str(size)] and not h.get("Transfer-Encoding")
            and h.get("Content-Encoding", "identity") == "identity", "invalid response length or encoding")
    return length


def partial(m, part, start, size, total=None):
    require(0 <= start < (1 << 63) and 0 < size <= 32 << 20 and
            (total is None or start+size <= total), "range outside file")
    url = f"https://huggingface.co/{m['repo']}/resolve/{m['revision']}/{part['file']}"
    req = urllib.request.Request(url, headers={"Range": f"bytes={start}-{start+size-1}",
                                               "Accept-Encoding": "identity"})
    for attempt in range(3):
        try:
            with urllib.request.build_opener(RangeRedirect()).open(req, timeout=80) as r:
                length = check_headers(r, start, size, total)
                data = r.read(size+1)
                require(len(data) == size, "short/oversized body")
                return data, length, attempt+1
        except urllib.error.HTTPError as exc:
            exc.close()
            if exc.code not in (408, 429, 500, 502, 503, 504):
                raise RuntimeError(f"HTTP {exc.code} on pinned range") from None
        except (TimeoutError, ConnectionError, urllib.error.URLError):
            pass
        if attempt < 2:
            time.sleep(2**attempt)
    raise RuntimeError(f"range transfer failed after three attempts for {m['repo']}")


def read_prefix(m, s):
    n = s["header"]
    if s.get("metadata_only"):
        # This is a complete metadata-only first shard. Refuse a one-shot
        # whole-file response, or a nonzero tensor count, before reading the rest.
        lead, size, tries = partial(m, s, 0, 24, s["size"])
        require(lead[:16] == b"GGUF\x03\0\0\0" + bytes(8) and len(lead) == 24
                and size == n, "not a metadata-only header")
        rest, _, more = partial(m, s, 24, n-24, size)
        data = lead + rest
        tries += more
    else:
        data, size, tries = partial(m, s, 0, n, s.get("size"))
    require(data[:8] == b"GGUF\x03\0\0\0" and len(data) == n, "expected GGUF v3")
    require("sha256" not in s or sha(data) == s["sha256"], "header hash mismatch")
    return data, size, tries


def headers(root, profile="six"):
    def get(arg):
        i, j, m, s = arg
        data, size, tries = read_prefix(m, s)
        name = f"m{i}s{j}.header"
        (root / name).write_bytes(data)
        print(name, len(data), "of", size, sha(data), flush=True)
        return dict(model=i, part=j, file=s["file"], repo=m["repo"], revision=m["revision"],
                    name=name, size=size, received=len(data), attempts=tries, sha256=sha(data))
    with concurrent.futures.ThreadPoolExecutor(3) as pool:
        report = list(pool.map(get, [(i, j, m, s) for i, m in enumerate(models(profile))
                                    for j, s in enumerate(m["files"])]))
    (root / "headers.json").write_text(json.dumps(report, indent=2)+"\n", encoding="utf8")

def plan(root, checker, profile="six"):
    indices = json.loads((root / "headers.json").read_bytes())
    records = []
    sources = models(profile)
    require(len(indices) == sum(len(m["files"]) for m in sources), "missing or extra header")
    for i, m in enumerate(sources):
        parts = [v for v in indices if v["model"] == i]
        require(len(parts) == len(m["files"]), "wrong shard count")
        cmd = [str(checker.resolve()), "--parts", m["architecture"]]
        for j, (v, s) in enumerate(zip(parts, m["files"], strict=True)):
            name = f"m{i}s{j}.header"
            require(v["name"] == name and v["part"] == j and v["repo"] == m["repo"]
                    and v["revision"] == m["revision"] and v["file"] == s["file"]
                    and v["received"] == s["header"] and 0 < v["size"] < (1 << 63)
                    and v["size"] == s.get("size", v["size"])
                    and v["sha256"] == s.get("sha256", v["sha256"])
                    and (root / name).stat().st_size == s["header"]
                    and sha((root / name).read_bytes()) == v["sha256"], "header integrity error")
            cmd.extend([str(v["size"]), str(root / name), str(root / f"m{i}s{j}.csv")])
        subprocess.run(cmd, check=True, timeout=90)
        by_type = collections.defaultdict(list)
        for j, v in enumerate(parts):
            with (root / f"m{i}s{j}.csv").open(newline="", encoding="utf8") as f:
                for t in csv.DictReader(f):
                    by_type[t["type"]].append((j, t))
        require({q: len(rows) for q, rows in by_type.items()} == m["counts"],
                f"inventory mismatch model {i}")
        for q, rows in sorted(by_type.items()):
            code, width, stride = TYPES[q]
            rows.sort(key=lambda x: (x[0], int(x[1]["start"])))
            for k in sorted({0, len(rows)//2, len(rows)-1}):
                j, t = rows[k]
                total = int(t["blocks"])
                # Three disjoint windows where possible. Keep entire small tensors once.
                n = min(2048//width, total//3)
                if n:
                    windows = [(0, n), ((total-n)//2, n), (total-n, n)]
                else:
                    windows = [(0, total)]
                require(code == int(t["id"]) and total*stride == int(t["bytes"]),
                        "block geometry mismatch")
                for offset, count in windows:
                    begin = int(t["start"])+offset*stride
                    require(0 < count and begin >= int(t["data_start"])
                            and begin+count*stride <= int(t["end_exclusive"]), "bad selection")
                    records.append(dict(index=len(records), model=i, part=j, tensor=t["name"],
                                        type=q, code=code, first_block=offset, count=count,
                                        total_blocks=total, begin=begin, bytes=count*stride,
                                        elements=count*width, file_size=parts[j]["size"]))
    require(0 < len(records) <= 4096, "unsupported window count")
    return records


def get_window(cache, m, r):
    s = m["files"][r["part"]]
    start, length = r["begin"], r["bytes"]
    require(0 < length <= 8192 and s["header"] <= start and start+length <= r["file_size"]
            and s.get("size", r["file_size"]) == r["file_size"], "window outside payload")
    # The key binds the immutable revision and byte range. Check the body on
    # every cache hit. A failed network attempt cannot commit a partial record.
    key = sha(json.dumps([m["repo"], m["revision"], s["file"], r["file_size"],
                          start, length]).encode())
    path = cache / (key + ".window")
    if path.exists():
        require(path.stat().st_size == 33+length, "cache length mismatch")
        raw = path.read_bytes()
        body, tries = raw[33:], raw[32]
        require(1 <= tries <= 3 and bytes.fromhex(sha(body)) == raw[:32], "cache hash mismatch")
    else:
        body, _, tries = partial(m, s, start, length, r["file_size"])
        require(len(body) == length, "window length mismatch")
        tmp = path.with_suffix(".incoming")
        tmp.write_bytes(bytes.fromhex(sha(body)) + bytes([tries]) + body)
        tmp.replace(path)
    return dict(**r, sha256=sha(body), attempts=tries), body


def check_payload(profile, blob, notes):
    digest = sha(blob)
    if profile == "top":
        require(digest == TOP_PAYLOAD, "payload pin mismatch")
        stable = [{k: v for k, v in r.items() if k != "attempts"} for r in notes]
        plan_bytes = json.dumps(stable, sort_keys=True, separators=(",", ":")).encode()
        require(sha(plan_bytes) == TOP_SELECTION, "selection pin mismatch")
    return digest


def samples(root, records, profile="six"):
    sources = models(profile)
    cache = root / "cache"
    cache.mkdir(exist_ok=True)

    def get(r):
        return get_window(cache, sources[r["model"]], r)

    notes = []
    with concurrent.futures.ThreadPoolExecutor(4) as pool, (root / "windows.pending").open("wb") as packed:
        for r, block in pool.map(get, records):
            packed.write(block)
            notes.append(r)
            if len(notes) % 25 == 0:
                print("windows", len(notes), "/", len(records), flush=True)
    pending = root / "windows.pending"
    digest = check_payload(profile, pending.read_bytes(), notes)
    pending.replace(root / "windows.bin")
    out = dict(profile=profile, samples=notes, received=sum(v["bytes"] for v in notes),
               elements=sum(v["elements"] for v in notes), sha256=digest)
    (root / "samples.json").write_text(json.dumps(out, indent=2)+"\n", encoding="utf8")
    print("windows", len(notes), "elements", out["elements"], "bytes", out["received"], out["sha256"])


def verify(root, records, profile="six"):
    report = json.loads((root / "samples.json").read_bytes())
    blob = (root / "windows.bin").read_bytes()
    require(profile == report.get("profile", "six")
            and sum(r["elements"] for r in records) == report["elements"], "bad sample scope")
    digest = check_payload(profile, blob, report["samples"])
    require(digest == report["sha256"] and len(blob) == report["received"], "payload hash")
    pos = 0
    lines = []
    for r, note in zip(records, report["samples"], strict=True):
        size = r["bytes"]
        require(all(note[k] == value for k, value in r.items())
                and sha(blob[pos:pos+size]) == note["sha256"], "selection mismatch")
        lines.append(f"{r['index']} {r['code']} {r['count']}\n")
        pos += size
    require(pos == len(blob), "trailing data")
    (root / "windows.txt").write_text("".join(lines), encoding="ascii")
    print("verified", len(records), "windows", pos, "bytes", flush=True)

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    parser.add_argument("--profile", choices=("six", "top"), default="six")
    parser.add_argument("--inventory-only", action="store_true")
    parser.add_argument("--fetch-headers", action="store_true")
    parser.add_argument("--fetch-samples", action="store_true")
    parser.add_argument("--checker", type=Path)
    args = parser.parse_args()
    if args.inventory_only and (not args.checker or args.fetch_samples):
        parser.error("--inventory-only requires --checker and excludes --fetch-samples")
    if args.fetch_samples and not args.checker:
        parser.error("--fetch-samples requires --checker")
    args.out.mkdir(exist_ok=True, parents=True)
    if args.fetch_headers:
        headers(args.out, args.profile)
    if args.checker:
        wanted = plan(args.out, args.checker, args.profile)
        if args.fetch_samples:
            samples(args.out, wanted, args.profile)
        if not args.inventory_only:
            verify(args.out, wanted, args.profile)
        else:
            print("planned", len(wanted), "windows", sum(r["bytes"] for r in wanted), "bytes")
