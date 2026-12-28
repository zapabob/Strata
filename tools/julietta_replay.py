"""Diagnose the original JTD1 pipeline on archived, public synthetic prompts."""
from __future__ import annotations

import argparse
from collections import Counter
import json
from pathlib import Path
import struct

import numpy as np

from distill_scan_jtd import check, read, sha


class Head:
    def __init__(self, path):
        with path.open("rb") as f:
            magic, v, n, _ = struct.unpack("<4sIIQ", f.read(20))
            check(magic == b"JTD1" and v == 49152 and 0 < n <= 1024, "mismatched head")
            self.ids = np.fromfile(f, "<i4", n)
            self.index = np.full(v, n)
            self.index[self.ids] = np.arange(n)
            self.emb, self.w, self.b, self.h, self.o = [
                np.fromfile(f, "<f4", int(np.prod(shape))).reshape(shape)
                for shape in ((n + 1, 16), (32, 48), (32,), (n + 1, 32), (n + 1,))]
            check(not f.read(), "head length")

    def predict(self, tail):
        idx = self.index[tail[-3:]]
        if max(idx) >= len(self.ids):
            return None, "oov"
        scores = self.h @ np.maximum(0, self.w @ self.emb[idx].ravel() + self.b) + self.o
        k = int(scores.argmax())
        if k == len(self.ids):
            return None, "reject_class"
        if scores[k] - np.partition(scores, -2)[-2] < 2:
            return None, "low_margin"
        return int(self.ids[k]), "issued"


def diagnose(head, prompts, record):
    counters = Counter(rounds=0, hits=0, offered=0, ahead=0, reused=0, covered=0, bonus=0)
    events = []
    for prompt_id, (x, row) in enumerate(zip(prompts, record["rows"])):
        y = row["ids"] + ([2] if row["stop"] == "stop" else [])
        i = 1
        while i < len(y):
            context = x + y[:i]
            pos = len(context) - 1
            cap = min(5, 32 - i, 64 - pos % 64)
            guesses = []
            for j in range(5):
                g, cause = head.predict(context + guesses)
                if g is None:
                    break
                guesses.append(g)
            n = min(cap, len(guesses) + 1)
            hits = 0
            for a, b in zip(guesses[:n - 1], y[i:]):
                if a != b:
                    break
                hits += 1
                if b == 2:
                    break
            keep = min(hits + 1, len(y) - i)
            counters.update(dict(rounds=1, hits=hits, offered=n - 1, covered=int(n > 1),
                                 bonus=int(n > 1 and keep == n)))
            if n == 5 and 32 - i > n:
                counters["ahead"] += 1
                if hits < 4:
                    reason = f"mismatch_{hits + 1}"
                elif keep < 5 or y[i + 4] == 2:
                    reason = "stop"
                elif len(guesses) < 5:
                    reason = "bonus_abstain_" + cause
                elif guesses[4] != y[i + 4]:
                    reason = "bonus_mismatch"
                else:
                    reason = "reused"
                counters[reason] += 1
                events.append(dict(prompt=prompt_id, position=pos, hits=hits, predicted=len(guesses),
                                   reason=reason))
            elif cap < 5 or 32 - i <= 5:
                counters["page_or_limit"] += 1
            else:
                counters["short_" + cause] += 1
            i += keep
    for k in ("rounds", "offered", "hits", "covered", "bonus", "ahead", "reused"):
        check(counters[k] == record[k], (k, counters[k], record[k]))
    return dict(counts=dict(counters), events=events)


def main():
    p = argparse.ArgumentParser()
    p.add_argument("distill", type=Path)
    p.add_argument("suite", type=Path)
    a = p.parse_args()
    path = a.distill / "memory-smol.jtd"
    check(sha(path) == read(a.distill / "training.json")["sha256"], "head changed")
    prompts = read(a.distill / "test.json")
    head = Head(path)
    report = {}
    for d in (0, 1):
        records = [json.loads(line) for line in (a.suite / f"suite{d}.jsonl").read_text().splitlines()]
        for lang in prompts:
            rows = [r for r in records if r["lang"] == lang and r["mode"] == "async"]
            check(len(rows) == 3, "missing trial")
            for r in rows:
                result = diagnose(head, prompts[lang], r)
                check(result == report.setdefault(lang, result), "unexpected GPU disagreement")
    print(json.dumps(report, indent=2))


if __name__ == "__main__":
    main()
