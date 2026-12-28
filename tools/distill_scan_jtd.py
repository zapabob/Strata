"""Local SmolLM2 greedy sequence distillation into a Julietta JTD1 head.

Only an allowlisted topic projection from active memory enters the private
training store. The source is opened read-only. No remote inference or upload.
"""
from __future__ import annotations

import argparse
from collections import Counter
from difflib import SequenceMatcher
import hashlib
import json
from pathlib import Path
import sqlite3
import struct
import subprocess
import sys
import tempfile
import unicodedata

import numpy as np
import regex

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"terminal/tools"))
from gguf_reader import GGUFFile
from strata_tokenizer import BYTE_TO_UNICODE

MODEL_SHA = "5a1395716f7913741cc51d98581b9b1228d80987a9f7d3664106742eb06bba83"
WHEEL_SHA = "05fb5c4da6bb1223cbb05e41bda9173c13a426a72b95690ce114547b7e91f0d8"
TOKENIZER_SHA = "9ca9acddb6525a194ec8ac7a87f24fbba7232a9a15ffa1af0c1224fcd888e47c"

# Frozen before collection. The three domains use different tasks in each split.
TEST = {
    "ja": ["雨上がりに虹が見える理由を短く説明して。", "北海道の冬に必要な服装を三つ教えて。", "お茶をおいしく入れる手順は？"],
    "en": ["Why do leaves turn orange in autumn?", "Name three instruments in a jazz band.", "How can I keep bread fresh for longer?"],
    "code": ["Write Python to reverse a tuple.", "Implement factorial in JavaScript.", "Give a C function to count set bits."],
}
DEV = {
    "ja": ["月の満ち欠けはなぜ起こる？", "砂漠ではどうやって水を確保するの？"],
    "en": ["How do magnets work?", "Describe a quiet mountain village."],
    "code": ["Implement a queue in Python.", "Show an SQL query for a row count."],
}
TOPICS = ("memory", "cache", "model", "python", "GPU", "CUDA", "tensor", "token", "server",
          "test", "network", "vector", "file", "text", "error", "system", "script", "data",
          "関数", "計算", "検証", "学習", "推論", "検索", "処理", "保存", "実行", "記録")
PAT = regex.compile(r"""'s|'t|'re|'ve|'m|'ll|'d| ?\p{L}+| ?\p{N}+| ?[^\s\p{L}\p{N}]+|\s+(?!\S)|\s+""")


def check(ok, why):
    if not ok:
        raise RuntimeError(why)


def write(path, obj):
    path.write_text(json.dumps(obj, ensure_ascii=False, indent=2)+"\n", encoding="utf8")


def read(path):
    return json.loads(path.read_text(encoding="utf8"))


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def encoder(model, tokenizer):
    check(sha(tokenizer)==TOKENIZER_SHA, "wrong tokenizer revision")
    spec = read(tokenizer)
    vocab = spec["model"]["vocab"]
    md = GGUFFile(model).metadata
    check(all(md["tokenizer.ggml.tokens"][i]==t for t,i in vocab.items()), "vocabulary mismatch")
    check(spec["model"]["merges"]==md["tokenizer.ggml.merges"], "BPE mismatch")
    ranks = {tuple(pair.split(" ")): i for i,pair in enumerate(spec["model"]["merges"])}

    def encode(text):
        # SmolLM pretokenization is Digits(individual) then ByteLevel(GPT-2).
        ids = []
        for chunk in regex.split(r"(\p{N})", text):
            for word in PAT.findall(chunk):
                parts = [BYTE_TO_UNICODE[b] for b in word.encode("utf8")]
                for _ in range(len(parts)-1):
                    r,j = min((ranks.get((a,b),10**9), i)
                              for i,(a,b) in enumerate(zip(parts,parts[1:])))
                    if r==10**9:
                        break
                    parts[j:j+2] = [parts[j]+parts[j+1]]
                ids.extend(vocab[t] for t in parts)
        return ids

    def chat(text):
        return [1]+encode("user\n"+text)+[2]+encode("\n")+[1]+encode("assistant\n")
    return chat


def projection(source):
    # SQLite returns aggregates only. No raw content, tags, URLs, identities or IDs.
    db = sqlite3.connect(source.resolve().as_uri()+"?mode=ro", uri=True, timeout=5)
    try:
        db.execute("pragma query_only=on")
        db.execute("pragma trusted_schema=off")
        where = "state='active' and access_state='accessible' and belief_status='current'"
        return [(word,db.execute("select count(*) from memories where "+where+
                " and instr(lower(content),lower(?))>0",(word,)).fetchone()[0]) for word in TOPICS]
    finally:
        db.close()


def examples(args):
    check(sha(args.wheel)==WHEEL_SHA,"unexpected PyPI wheel")
    sys.path.insert(0,str(args.wheel.resolve()))
    from hakua_memory.ebbinghaus.store import EbbinghausMemoryStore
    pool = projection(args.memory)
    # Only reusable generic concepts may leave this store. Counts are coarse ranks.
    with tempfile.TemporaryDirectory() as tmp:
        store = EbbinghausMemoryStore(Path(tmp)/"topics.db")
        try:
            for word, count in pool:
                if count>=3:
                    store.remember("Topic "+word, tags=["compute",word],
                                   salience=0.65 if count<20 else 0.85,source="approved-vocabulary")
            topics = []
            for word, count in pool:
                if count>=3:
                    hits = store.recall(word, limit=8, min_score=0.01, reinforce=False)
                    if any(x["content"]=="Topic "+word for x in hits):
                        topics.append(word)
        finally:
            store.close()
    check(len(topics)>=6,"too few safe memory topics")
    en = ["What is {}?", "Explain how {} works in one paragraph.", "List three uses of {}.",
          "Give a brief definition of {}.", "How can I improve {} performance?"]
    ja = ["{}の意味を説明してください。", "{}について簡潔に教えて。", "{}の例を一つ挙げてください。"]
    code = ["Write Python to process {} values.", "Show a JavaScript example using {}.",
            "Write a C function for {} processing."]
    candidates = []
    for topic in topics:
        templates = ja if not topic.isascii() else en+ja+code
        candidates.extend(t.format(topic) for t in templates)
    return candidates, len(topics)


def clean(candidates):
    def norm(s):
        return regex.sub(r"\W","",unicodedata.normalize("NFKC",s).casefold())
    fixed = [norm(s) for split in [DEV, TEST] for group in split.values() for s in group]
    seen = set()
    for s in candidates:
        key = norm(s)
        if key in seen or any(SequenceMatcher(None,key,t).ratio()>=0.70 for t in fixed):
            continue
        seen.add(key)
        yield s


def teacher(args, prompts):
    cmd = [args.exe,"--model",args.model,"--device",str(args.device),"--ctx","256","--serve"]
    text = "".join("GEN 36 temp=0 rep=1 "+",".join(map(str,p))+"\n" for p in prompts)+"QUIT\n"
    result = subprocess.run(cmd,input=text,text=True,stdout=subprocess.PIPE,stderr=subprocess.PIPE,
                            timeout=420,check=True)
    check("backend=CUDA" in result.stderr,"teacher was not CUDA")
    rows, y = [], []
    for line in result.stdout.splitlines():
        if line.startswith("T "):
            y.append(int(line.split()[1]))
        elif line.startswith("DONE "):
            if line.endswith(" stop"):
                y.append(2)
            rows.append(y)
            y = []
        elif line.startswith("ERR"):
            raise RuntimeError("teacher rejected a request")
    check(len(rows)==len(prompts),"incomplete teacher trace")
    return rows


def collect(args):
    encode = encoder(args.model,args.tokenizer)
    examples_raw, ntopics = examples(args)
    prompts = list(clean(examples_raw))
    check(len(prompts)>10,"too few isolated examples")
    splits = {k:[encode(s) for s in g] for k,g in TEST.items()}
    write(args.out/"test.json",splits)
    dev = [encode(s) for g in DEV.values() for s in g]
    train = [encode(s) for s in prompts]
    check(len(set(tuple(p) for p in train+dev+sum(splits.values(),[])))==
          len(train)+len(dev)+sum(map(len,splits.values())),"split leak")
    write(args.out/"protocol.json",dict(train=len(train),dev=len(dev),test=sum(map(len,splits.values())),
          topics=ntopics,split_hash=sha(args.out/"test.json"),model=MODEL_SHA,tokenizer=TOKENIZER_SHA,
          hakua_memory=WHEEL_SHA,source="active accessible current concept counts only"))
    print("Frozen splits",len(train),len(dev),len(splits),"topics",ntopics,flush=True)
    for tag,inputs in [("train",train),("dev",dev)]:
        outputs = teacher(args, inputs)
        write(args.out/(tag+".json"),list(zip(inputs,outputs)))
        print(tag,"teacher tokens",sum(map(len,outputs)),flush=True)


def samples(rows):
    return np.asarray([(x+y[:i])[-3:]+[y[i]] for x,y in rows for i in range(1,len(y))],dtype=np.int32)


def update(params, moments, batch, t):
    emb, w, b, head, bias = params
    inputs = batch[:,:3]
    x = emb[inputs].reshape(len(inputs),48)
    hidden = np.maximum(x@w.T+b,0)
    prob = hidden@head.T+bias
    prob -= prob.max(axis=1,keepdims=True)
    np.exp(prob,out=prob)
    prob /= prob.sum(axis=1,keepdims=True)
    prob[np.arange(len(prob)),batch[:,3]] -= 1
    prob /= len(prob)
    dh = (prob@head)*(hidden>0)
    de = np.zeros_like(emb)
    np.add.at(de, inputs, (dh@w).reshape(-1,3,16))
    grads = (de,dh.T@x,dh.sum(axis=0),prob.T@hidden,prob.sum(axis=0))
    for p,g,(m,v) in zip(params,grads,moments):
        m *= 0.9
        m += 0.1*g
        v *= 0.999
        v += 0.001*g*g
        p -= 0.008*(m/(1-0.9**t))/(np.sqrt(v/(1-0.999**t))+1e-8)


def validation(params, mapping, ids, dev):
    emb, w, b, head, bias = params
    batch = mapping[dev[:,:3]]
    features = np.maximum(emb[batch].reshape(-1,48)@w.T+b,0)
    logits = features@head.T+bias
    best = logits.argmax(axis=1)
    margin = np.diff(np.partition(logits,-2,axis=1)[:,-2:],axis=1).ravel()
    valid = (best<len(ids)) & (batch<len(ids)).all(axis=1)
    for threshold in (0.25,0.5,1,1.5,2,3,4,6):
        mask = valid & (margin>=threshold)
        offered = int(mask.sum())
        hits = int((ids[best[mask]]==dev[mask,3]).sum())
        # An incorrect guess consumes extra rows. Abstaining has zero utility.
        yield dict(utility=hits-0.75*(offered-hits),offered=offered,hits=hits,margin=threshold)


def export_jtd(model, path, params, ids):
    signature = 14695981039346656037
    with model.open("rb") as f:
        for byte in f.read(GGUFFile(model).data_start):
            signature = ((signature ^ byte)*1099511628211)&0xffffffffffffffff
    with path.open("xb") as f:
        f.write(struct.pack("<4sIIQ", b"JTD1",49152,len(ids),signature))
        np.asarray(ids,dtype="<i4").tofile(f)
        for weight in params:
            check(np.isfinite(weight).all(),"nonfinite weights")
            np.asarray(weight,dtype="<f4").tofile(f)


def fit(args):
    train = samples(read(args.out/"train.json"))
    dev = samples(read(args.out/"dev.json"))
    counts = Counter(train.flatten().tolist())
    ids = np.array([i for i,_ in counts.most_common(1024)],dtype=np.int32)
    size = len(ids)+1
    mapping = np.full(49152,len(ids),dtype=np.int32)
    mapping[ids] = np.arange(len(ids))
    batch = mapping[train]
    batch = batch[(batch[:,:3]<len(ids)).all(axis=1)]
    rng = np.random.default_rng(141)
    def rand(n,m):
        return rng.normal(0,0.2,(n,m)).astype("f")
    params = [rand(size,16),rand(32,48),np.zeros(32,"f"),rand(size,32),np.zeros(size,"f")]
    moments = [(np.zeros_like(a),np.zeros_like(a)) for a in params]
    trace = []
    best = None
    t = 0
    for epoch in range(1,41):
        rng.shuffle(batch)
        for i in range(0,len(batch),192):
            t += 1
            update(params,moments,batch[i:i+192],t)
        if epoch%4==0:
            for stats in validation(params,mapping,ids,dev):
                trace.append(dict(epoch=epoch, **stats))
                key = (stats["utility"],stats["hits"],-stats["offered"])
                if best is None or key>best[0]:
                    best = key,trace[-1],[p.copy() for p in params]
    _, chosen, weights = best
    # Preserve the native JTD1 decision margin 2 by calibrating both output terms.
    for p in weights[-2:]:
        p *= 2/chosen["margin"]
    path = args.out/"memory-smol.jtd"
    export_jtd(args.model,path,weights,ids)
    report = dict(examples=len(train),eligible=len(batch),dev=len(dev),classes=size,
                  selected=chosen,sha256=sha(path),trace=trace,seed=141)
    write(args.out/"training.json",report)
    print({k:v for k,v in report.items() if k!="trace"})


def widths(root):
    # Calibrate the number of future guesses on validation traces only.
    with (root/"memory-smol.jtd").open("rb") as f:
        _,v,n,_ = struct.unpack("<4sIIQ",f.read(20))
        ids = np.fromfile(f,"<i4",n)
        mapping = np.full(v,n)
        mapping[ids] = np.arange(n)
        emb,w,b,h,o = [np.fromfile(f,"<f4",int(np.prod(shape))).reshape(shape)
                       for shape in ((n+1,16),(32,48),(32,),(n+1,32),(n+1,))]
    def predict(tail):
        idx = mapping[tail[-3:]]
        if max(idx)>=n:
            return None
        logits = h@np.maximum(0,w@emb[idx].ravel()+b)+o
        k = int(logits.argmax())
        if k==n or logits[k]-np.partition(logits,-2)[-2]<2:
            return None
        return int(ids[k])
    results = []
    for width in range(1,5):
        calls = committed = wasted = 0
        for x,y in read(root/"dev.json"):
            i = 1
            while i<len(y):
                tail = x+y[:i]
                guesses = []
                for _ in range(min(width,len(y)-i-1,63-len(tail[:-1])%64)):
                    guess = predict(tail+guesses)
                    if guess is None:
                        break
                    guesses.append(guess)
                accepted = 0
                for a,bid in zip(guesses,y[i:]):
                    if a!=bid:
                        break
                    accepted+=1
                wasted+=len(guesses)-accepted
                calls+=1
                committed+=accepted+1
                i+=accepted+1
        results.append(dict(width=width,rows_per_round=committed/calls,wasted=wasted,rounds=calls))
    write(root/"widths.json",results)
    print(results)


def main():
    p = argparse.ArgumentParser()
    p.add_argument("stage",choices=["collect","fit","widths"])
    p.add_argument("exe",type=Path)
    p.add_argument("model",type=Path)
    p.add_argument("out",type=Path)
    p.add_argument("--wheel",type=Path,default=Path("hakua_memory-0.5.1-py3-none-any.whl"))
    p.add_argument("--tokenizer",type=Path,default=Path("smol_tokenizer.json"))
    p.add_argument("--memory",type=Path,default=Path.home()/".hermes/ebbinghaus_memory.db")
    p.add_argument("--device",type=int,default=1)
    args=p.parse_args()
    args.out.mkdir(parents=True,exist_ok=True)
    check(sha(args.model)==MODEL_SHA,"GGUF mismatch")
    if args.stage=="collect":
        collect(args)
    elif args.stage=="widths":
        widths(args.out)
    else:
        fit(args)


if __name__=="__main__":
    main()
