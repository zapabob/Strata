"""Train Julietta with an explicit unknown-input embedding; tune on dev only."""
from __future__ import annotations

import argparse
from collections import Counter
from functools import lru_cache
from pathlib import Path

import numpy as np

from distill_scan_jtd import MODEL_SHA, check, export_jtd, read, samples, sha, update, write
from julietta_corpus import PREV_TRAIN


def recent_copy(seq, threshold):
    # Match the GPU: at most 256 earlier IDs, a suffix of at most 12, newest on ties.
    best, guess = threshold - 1, -1
    for lag in range(1, min(256, len(seq))):
        if seq[-1-lag] != seq[-1]:
            continue
        m = 1
        while m < 12 and lag + m < min(256, len(seq)) and seq[-1-m] == seq[-1-lag-m]:
            m += 1
        if m > best:
            best, guess = m, seq[-lag]
            if best == 12:
                break
    return guess


def validate(params, mapping, ids, dev):
    emb, w, b, h, o = params

    @lru_cache(maxsize=65536)
    def neural(tail):
        idx = mapping[list(tail)]
        scores = h @ np.maximum(0, w @ emb[idx].ravel() + b) + o
        k = int(scores.argmax())
        if k == len(ids):
            return -1, 0
        return int(ids[k]), float(scores[k] - np.partition(scores, -2)[-2])

    @lru_cache(maxsize=65536)
    def copy(seq, threshold):
        return recent_copy(seq, threshold)

    for threshold in (2, 3, 4):
        for margin in (0.5, 0.75, 1., 1.25, 1.5, 1.75, 2., 2.5, 3., 3.5, 4.):
            counts = {"ja": Counter(), "en": Counter()}
            for lang, x, y in dev:
                i = 1
                stats = counts[lang]
                while i < len(y):
                    context = x + y[:i]
                    guesses = []
                    for _ in range(min(4, 36-i-1, 63-(len(context)-1) % 64)):
                        seq = context + guesses
                        g = copy(tuple(seq[-256:]), threshold)
                        if g < 0:
                            g, diff = neural(tuple(seq[-3:]))
                            if g < 0 or diff < margin:
                                break
                        guesses.append(g)
                        # Only extend confident chains; do not count the draft of a bonus.
                        if g == 2:
                            break
                    hits = 0
                    for j, (a, t) in enumerate(zip(guesses, y[i:])):
                        if a != t:
                            break
                        hits += 1
                        if t == 2:
                            break
                    stats.update(dict(hits=hits, offered=len(guesses), covered=int(bool(guesses)), rounds=1))
                    i += hits + 1
            utility = 0
            for s in counts.values():
                s["rate"] = s["hits"] / max(1, s["offered"])
                s["saved"] = s["hits"] - 0.65 * (s["offered"] - s["hits"])
                # Require useful absolute coverage as well as accuracy in both languages.
                utility += s["saved"] - max(0., .56 - s["rate"]) * 350
            yield dict(utility=utility, margin=margin, suffix=threshold, **counts)


def fit(args):
    check(sha(args.old / "train.json") == PREV_TRAIN and sha(args.model) == MODEL_SHA, "training lineage")
    hashed = read(args.root / "frozen.json")
    for k in ("pool", "tune"):
        check(sha(args.root / (k + ".json")) == hashed["sha256"][k], "changed split")
    teaching = read(args.root / "teach.json")
    dev = read(args.root / "valid.json")
    check([[lang, x] for lang, x, y in teaching] == read(args.root / "pool.json"), "wrong teacher set")
    check([[lang, x] for lang, x, y in dev] ==
          [[k, x] for k, g in read(args.root / "tune.json").items() for x in g], "wrong dev set")
    old = read(args.old / "train.json")
    train = samples(old + [(x, y) for lang, x, y in teaching])
    ids = np.asarray([t for t, _ in Counter(train.flatten().tolist()).most_common(1024)], dtype=np.int32)
    size = len(ids) + 1
    mapping = np.full(49152, len(ids), dtype=np.int32)
    mapping[ids] = np.arange(len(ids))
    # The last class is an input feature for out-of-vocabulary tokens and an
    # abstention class at the output. Original JTD1 readers remain conservative.
    batch = mapping[train]
    rng = np.random.default_rng(9121)
    def rand(n, m):
        return rng.normal(0, 0.2, (n, m)).astype("f")
    params = [rand(size, 16), rand(32, 48), np.zeros(32, "f"), rand(size, 32), np.zeros(size, "f")]
    opt = [(np.zeros_like(p), np.zeros_like(p)) for p in params]
    records, best, step = [], None, 0
    for epoch in range(1, 33):
        rng.shuffle(batch)
        for i in range(0, len(batch), 384):
            step += 1
            update(params, opt, batch[i:i + 384], step)
        if epoch % 4:
            continue
        for entry in validate(params, mapping, ids, dev):
            records.append(dict(epoch=epoch, **entry))
            score = (entry["utility"], min(entry["ja"]["hits"], entry["en"]["hits"]))
            if best is None or score > best[0]:
                best = score, records[-1], [p.copy() for p in params]
        print(epoch, best[1], flush=True)
    _, chosen, weights = best
    for param in weights[-2:]:
        param *= 2. / chosen["margin"]
    dest = args.root / "open-smol.jtd"
    export_jtd(args.model, dest, weights, ids)
    report = dict(examples=len(train), total_tokens=len(train)+len(old)+len(teaching),
                  train_per_language=dict(Counter(lang for lang, _, _ in teaching)),
                  old_examples=len(old), unknown_rows=int((batch[:, :3]==len(ids)).any(axis=1).sum()),
                  dev_tokens=sum(len(y) for _, _, y in dev), chosen=chosen, trace=records,
                  train_sha=sha(args.root / "teach.json"), dev_sha=sha(args.root / "valid.json"),
                  jtd=sha(dest), model=MODEL_SHA, seed=9121, classes=size)
    write(args.root / "fit.json", report)
    print(dest, report["jtd"], flush=True)


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("--root", type=Path, default=Path("reuse/data"))
    p.add_argument("--old", type=Path, default=Path("distill"))
    p.add_argument("--model", type=Path, default=Path("smol135.gguf"))
    fit(p.parse_args())
