"""Compare the C++ Q4D4 adapter and an independent causal DSV4.1 tokenizer."""
from collections import Counter
import hashlib
import json
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
for sub in ("terminal/tools","tools/evolution","tools/ds4_to_qwen4_engram"):
    sys.path.insert(0,str(ROOT/sub))
from strata_tokenizer import Tokenizer
from ds4_engram_hash import Ds4EngramSpec
from muse_engram_cache import pack_tokenizer

PROBES = {
    "ja": ["雨がやんだら、京都駅で会いましょう。", "数学の定理を日本語で説明してください。",
           "年齢は27歳、部屋番号はＢ－３０１号室です。", "寿司と珈琲、🍵をお願いします。"],
    "en": ["We shouldn't join the numbers 42 and 056.", "Why is the sky blue?",
           "A quick brown fox jumps over the lazy dog.", "Alpha-beta isn't coöperation."],
    "code": ["for (int n=0; n<10; ++n) a[n] = n*n;", "def hello(x):\n    return f'Hi, {x}!'\n",
             "const id = 90210; // 日本語\n", "if x >= 1 and x < 256: print(x)"],
    "mixed": ["x🙂y🌕終", "温度−3.5°C, value=42.", "①② x=π×2.\r\nOK?", "e\u0301quipe 🎶 A"],
}


def test(exe, map_path, gguf, pack, out):
    muse = Tokenizer.from_gguf(gguf)
    ds = pack_tokenizer(pack/"tokenizer")
    spec = Ds4EngramSpec.from_engram_bin(pack/"engram.bin")
    def special(tid):
        return bool(muse.token_types and muse.token_types[tid] in (3,4))
    def direct(seq):
        if any(tid < 0 or tid >= len(muse.tokens) for tid in seq):
            return "-"
        raw = b""
        for tid in seq[-8:]:
            if special(tid):
                raw = b""
            else:
                raw += muse.token_bytes(tid)
        if not raw:
            return "-"
        try:
            text = raw.decode("utf8")
        except UnicodeDecodeError:
            return "-"
        target = ds.encode(text, parse_special=False)
        if ds.decode(target, errors="strict")!=text or not target:
            raise ValueError("DSV4.1 round trip")
        ctok = spec.compress_tokens(target)
        fields = [int(ctok[-1])]
        for layer in range(2):
            fields.extend(int(v) for v in spec.hash_rows(ctok,layer)[-1])
        return " ".join(str(v) for v in fields)
    cases = []
    for key, group in PROBES.items():
        for i, text in enumerate(group):
            ids = muse.encode(text, parse_special=False)
            if muse.decode(ids, errors="strict")!=text:
                raise ValueError("source round trip")
            for t in range(1,len(ids)+1):
                cases.append((key, i, ids[:t]))
    e = next(i for i in range(len(muse.tokens)) if special(i))
    prefix = muse.encode("World",parse_special=False)
    for j, ids in enumerate([[], [-1], [len(muse.tokens)], prefix+[e], prefix+[e]+prefix,
                             prefix+[-1], [e], [e,e]]):
        cases.append(("bounds",j,ids))
    byte_ids = {muse.token_bytes(i):i for i in range(len(muse.tokens)) if not special(i) and len(muse.token_bytes(i))==1}
    for j, txt in enumerate(["語","𠮷","🙂","é"]):
        pieces = [byte_ids[bytes([b])] for b in txt.encode()]
        for k in range(1,len(pieces)+1):
            cases.append(("frag",j,prefix+pieces[:k]))
    lines = "".join(" ".join(map(str,ids))+"\n" for _,_,ids in cases)
    run = subprocess.run([str(exe.resolve()),str(map_path.resolve()),str(len(muse.tokens))], text=True,
                         input=lines, stdout=subprocess.PIPE, check=True, timeout=90)
    hits = Counter()
    counts = Counter()
    failed = []
    records = []
    for (key,i,ids), line in zip(cases,run.stdout.splitlines(),strict=True):
        want = direct(ids)
        counts[key]+=1
        hits[key] += int(want==line)
        item = dict(category=key,case=i,ids=ids,reference=want,observed=line)
        if line!=want:
            failed.append(item)
        records.append(item)
    result = dict(counts=counts, hits=hits, cases=len(records), failures=len(failed),
                  mapping_sha256=hashlib.sha256(map_path.read_bytes()).hexdigest(),
                  binary_sha256=hashlib.sha256(exe.read_bytes()).hexdigest(), records=records)
    out.write_text(json.dumps(result,indent=2)+"\n",encoding="utf8")
    print({k:[hits[k],counts[k]] for k in counts},len(failed),"of",len(cases))
    if failed:
        print("first mismatch", {k:str(v)[:44] for k,v in failed[0].items()})
        raise SystemExit(1)


if __name__=="__main__":
    test(*(Path(x) for x in sys.argv[1:]))
