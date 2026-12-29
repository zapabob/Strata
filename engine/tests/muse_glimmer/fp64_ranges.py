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
TYPES = {"F32": (0, 1, 4), "BF16": (30, 1, 2), "Q4_K": (12, 256, 144),
         "Q5_K": (13, 256, 176), "Q6_K": (14, 256, 210), "Q5_0": (6, 32, 22),
         "Q8_0": (8, 32, 34)}


def require(condition, msg):
    if not condition:
        raise ValueError(msg)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def models():
    data = json.loads(SOURCES.read_bytes())
    require(len(data) == 6, "expected six sources")
    for m in data:
        require(re.fullmatch(r"[\w.-]+/[\w.-]+", m["repo"], re.ASCII)
                and re.fullmatch("[0-9a-f]{40}", m["revision"]), "invalid pin")
        require(len(m["files"]) in (1, 2), "invalid file list")
        for s in m["files"]:
            require(re.fullmatch(r"[\w.-]+\.gguf", s["file"], re.ASCII)
                    and 24 <= s["header"] <= 32 << 20 and not s["header"] % 32, "invalid header plan")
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


def headers(root):
    def get(arg):
        i, j, m, s = arg
        data, size, tries = partial(m, s, 0, s["header"])
        require(data[:8] == b"GGUF\x03\0\0\0", "expected GGUF v3")
        name = f"m{i}s{j}.header"
        (root / name).write_bytes(data)
        print(name, len(data), "of", size, sha(data), flush=True)
        return dict(model=i, part=j, file=s["file"], repo=m["repo"], revision=m["revision"],
                    name=name, size=size, received=len(data), attempts=tries, sha256=sha(data))
    with concurrent.futures.ThreadPoolExecutor(3) as pool:
        report = list(pool.map(get, [(i, j, m, s) for i, m in enumerate(models())
                                    for j, s in enumerate(m["files"])]))
    (root / "headers.json").write_text(json.dumps(report, indent=2)+"\n", encoding="utf8")

def plan(root, checker):
    indices = json.loads((root / "headers.json").read_bytes())
    records = []
    sources = models()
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
    return records


def samples(root, records):
    sources = models()

    def get(r):
        m = sources[r["model"]]
        s = m["files"][r["part"]]
        body, _, tries = partial(m, s, r["begin"], r["bytes"], r["file_size"])
        return dict(**r, sha256=sha(body), attempts=tries), body

    notes = []
    with concurrent.futures.ThreadPoolExecutor(4) as pool, (root / "windows.bin").open("wb") as packed:
        for r, block in pool.map(get, records):
            packed.write(block)
            notes.append(r)
            if len(notes) % 25 == 0:
                print("windows", len(notes), "/", len(records), flush=True)
    out = dict(samples=notes, received=sum(v["bytes"] for v in notes),
               elements=sum(v["elements"] for v in notes), sha256=sha((root / "windows.bin").read_bytes()))
    (root / "samples.json").write_text(json.dumps(out, indent=2)+"\n", encoding="utf8")
    print("windows", len(notes), "elements", out["elements"], "bytes", out["received"], out["sha256"])


def verify(root, records):
    report = json.loads((root / "samples.json").read_bytes())
    blob = (root / "windows.bin").read_bytes()
    require(sha(blob) == report["sha256"] and len(blob) == report["received"], "payload hash")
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
    parser.add_argument("--fetch-headers", action="store_true")
    parser.add_argument("--fetch-samples", action="store_true")
    parser.add_argument("--checker", type=Path)
    args = parser.parse_args()
    if args.fetch_samples and not args.checker:
        parser.error("--fetch-samples requires --checker")
    args.out.mkdir(exist_ok=True, parents=True)
    if args.fetch_headers:
        headers(args.out)
    if args.checker:
        wanted = plan(args.out, args.checker)
        if args.fetch_samples:
            samples(args.out, wanted)
        verify(args.out, wanted)
