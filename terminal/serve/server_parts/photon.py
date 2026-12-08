"""PHOTON Multi-Query Integration for /v1/chat/completions.

Runs N queries over a shared pinned KV prefix (pin=N, ckpt=0) and integrates
them via logprob-weighted majority voting, Best-of-N, or unweighted majority.
"""
from __future__ import annotations

import concurrent.futures
import math
import queue
import random
import re
import threading

MODES = ("weighted_majority", "best_of_n", "majority", "ab_mcts")
SCORES = ("mean_logprob", "sum_logprob")
EXTRACTORS = ("boxed_or_last", "full", "last_line")
MAX_N = 16


def parse_config(req: dict, engine, max_req: int, batch_slots_fn) -> dict | None:
    """Validate req['strata_photon'] -> normalized config dict, or None when inactive."""
    raw = req.get("strata_photon")
    if raw is None or raw is False:
        return None
    if not isinstance(raw, dict):
        raise ValueError("strata_photon must be a JSON object")
    n = raw.get("n", 4)
    if isinstance(n, bool) or not isinstance(n, int) or not 1 <= n <= MAX_N:
        raise ValueError(f"strata_photon.n must be an integer between 1 and {MAX_N}")
    if n == 1:
        return None
    mode = raw.get("mode", "weighted_majority")
    if mode not in MODES:
        raise ValueError(f"strata_photon.mode must be one of {', '.join(MODES)}")
    score = raw.get("score", "mean_logprob")
    if score not in SCORES:
        raise ValueError(f"strata_photon.score must be one of {', '.join(SCORES)}")
    extractor = raw.get("answer_extractor", "boxed_or_last")
    if extractor not in EXTRACTORS:
        raise ValueError(f"strata_photon.answer_extractor must be one of {', '.join(EXTRACTORS)}")
    tw = raw.get("temperature_weight", 1.0)
    if isinstance(tw, bool) or not isinstance(tw, (int, float)) or not math.isfinite(float(tw)) or float(tw) <= 0:
        raise ValueError("strata_photon.temperature_weight must be a positive finite number")
    temp = req.get("temperature")
    if isinstance(temp, (int, float)) and not isinstance(temp, bool) and float(temp) <= 0.0:
        raise ValueError("strata_photon requires non-greedy sampling (temperature > 0)")

    need_lp = mode in ("weighted_majority", "best_of_n", "ab_mcts")
    is_bt_parallel = batch_slots_fn(engine) and not int(getattr(engine, "multi", 0) or 0)
    if need_lp and is_bt_parallel and max_req != 1:
        raise ValueError(
            f'strata_photon mode "{mode}" requires token logprobs, which with "--parallel" '
            'is only available for max_tokens=1; use mode="majority", run without "--parallel", '
            'or use "--replicas"'
        )
    esr = raw.get("early_stop_ratio", 0.0)
    if isinstance(esr, bool) or not isinstance(esr, (int, float)) or not math.isfinite(float(esr)) or not 0.0 <= float(esr) <= 1.0:
        raise ValueError("strata_photon.early_stop_ratio must be a number in [0.0, 1.0]")
    default_quorum = max(2, (n // 2) + 1)
    mq = raw.get("min_quorum", default_quorum)
    if isinstance(mq, bool) or not isinstance(mq, int) or not 1 <= mq <= n:
        raise ValueError(f"strata_photon.min_quorum must be an integer between 1 and {n}")
    return {
        "n": n,
        "mode": mode,
        "score": score,
        "temperature_weight": float(tw),
        "answer_extractor": extractor,
        "warmup_prefix": bool(raw.get("warmup_prefix", True)),
        "return_candidates": bool(raw.get("return_candidates", False)),
        "early_stop_ratio": float(esr),
        "min_quorum": mq,
        "qmc_stratify": bool(raw.get("qmc_stratify", True)),
        "need_lp": need_lp,
    }


def _extract_key(text: str, mode: str) -> str:
    s = (text or "").strip()
    if mode == "full" or not s:
        return re.sub(r"\s+", " ", s)
    if mode == "boxed_or_last":
        # Balanced-brace extractor handles nested LaTeX like \boxed{\frac{1}{2}} or \boxed{2^{10}}
        boxed = []
        idx = 0
        while True:
            pos = s.find(r"\boxed{", idx)
            if pos < 0:
                break
            start = pos + 7
            depth = 1
            j = start
            while j < len(s) and depth > 0:
                if s[j] == "{":
                    depth += 1
                elif s[j] == "}":
                    depth -= 1
                j += 1
            if depth == 0:
                inner = s[start:j - 1].strip()
                if inner:
                    boxed.append(inner)
                idx = j
            else:
                idx = start
        if boxed:
            return re.sub(r"\s+", " ", boxed[-1])
    lines = [ln.strip() for ln in s.splitlines() if ln.strip()]
    return re.sub(r"\s+", " ", lines[-1]) if lines else ""


def _candidate_score(reply: dict, metric: str) -> float:
    lps = (reply["choices"][0].get("logprobs") or {}).get("content") or []
    vals = [float(e["logprob"]) for e in lps if isinstance(e.get("logprob"), (int, float)) and math.isfinite(e["logprob"])]
    if not vals:
        return -1e9
    return (sum(vals) / len(vals)) if metric == "mean_logprob" else sum(vals)


def integrate(candidates: list[dict], cfg: dict) -> dict:
    """Select winning candidate via weighted_majority, best_of_n, or majority."""
    scores = [_candidate_score(c, cfg["score"]) for c in candidates]
    keys = [_extract_key(c["choices"][0]["message"].get("content") or "", cfg["answer_extractor"]) for c in candidates]
    mode = cfg["mode"]

    if mode == "best_of_n":
        best_idx = max(range(len(candidates)), key=lambda i: scores[i])
        votes = {}
    else:
        tw = cfg["temperature_weight"]
        mx = max(scores)
        safe_tw = tw if (isinstance(tw, (int, float)) and math.isfinite(tw) and tw > 1e-9) else 1.0
        safe_mx = mx if (isinstance(mx, (int, float)) and math.isfinite(mx)) else 0.0
        weights = [
            1.0 if mode == "majority" else (
                math.exp(max(-50.0, min(50.0, (s - safe_mx) / safe_tw)))
                if (isinstance(s, (int, float)) and math.isfinite(s)) else 0.0
            )
            for s in scores
        ]
        buckets: dict[str, list[int]] = {}
        totals: dict[str, float] = {}
        for i, (k, w) in enumerate(zip(keys, weights)):
            buckets.setdefault(k, []).append(i)
            totals[k] = totals.get(k, 0.0) + w
        win_key = max(totals, key=lambda k: totals[k])
        best_idx = max(buckets[win_key], key=lambda i: scores[i])
        votes = {k: round(v, 6) for k, v in sorted(totals.items(), key=lambda kv: -kv[1])}

    winner = dict(candidates[best_idx])
    winner["choices"] = [dict(candidates[best_idx]["choices"][0])]
    prompt_toks = candidates[0]["usage"]["prompt_tokens"]
    comp_toks = sum(c["usage"]["completion_tokens"] for c in candidates)
    cached_toks = sum((c["usage"].get("prompt_tokens_details") or {}).get("cached_tokens", 0) for c in candidates)
    reason_toks = sum((c["usage"].get("completion_tokens_details") or {}).get("reasoning_tokens", 0) for c in candidates)
    winner["usage"] = {
        "prompt_tokens": prompt_toks,
        "completion_tokens": comp_toks,
        "total_tokens": prompt_toks + comp_toks,
        "prompt_tokens_details": {"cached_tokens": cached_toks},
        "completion_tokens_details": {"reasoning_tokens": reason_toks},
    }
    meta = {
        "mode": mode,
        "n": len(candidates),
        "selected_index": best_idx,
        "scores": [round(s, 6) for s in scores],
        "votes": votes,
    }
    if cfg["return_candidates"]:
        meta["candidates"] = [
            {
                "index": i,
                "answer_key": keys[i],
                "score": round(scores[i], 6),
                "content": c["choices"][0]["message"].get("content"),
                "finish_reason": c["choices"][0]["finish_reason"],
            }
            for i, c in enumerate(candidates)
        ]
    winner["strata_photon"] = meta
    return winner



def _run_ab_mcts(svc, req: dict, ids, thinking, tools, max_new: int, parent_cancel: threading.Event,
                 cfg: dict, *, chunks_fn, collect_fn, structured_fn=None, validator=None, force=None) -> dict:
    """Sakana AI AB-MCTS (Adaptive Branching MCTS, arXiv:2503.04412) over shared KV prefix.

    Dynamically chooses between widening (virtual GEN node -> new independent trajectory)
    and deepening (refining the highest-posterior existing candidate via Thompson Sampling
    over Beta(alpha, beta) reward posteriors derived from normalized logprob confidence).
    """
    budget = cfg["n"]
    base_seed = req.get("seed") if isinstance(req.get("seed"), int) and req["seed"] > 0 else random.randint(1, 2**31 - MAX_N - 1)
    rng = random.Random(base_seed)
    shared_prefix = req.get("strata_prefix")
    if not shared_prefix and len(ids) >= 3:
        shared_prefix = {"tokens": len(ids) - 1}

    # Virtual GEN node prior Beta(1, 1) for widening; each generated node tracks its own Beta(alpha, beta)
    gen_alpha, gen_beta = 1.0, 1.0
    nodes: list[dict] = []  # {"reply": dict, "score": float, "reward": float, "alpha": float, "beta": float, "depth": int}
    actions: list[str] = []

    def reward_from_score(sc: float) -> float:
        # Map mean_logprob (<= 0) monotonically to [0, 1] probability confidence
        return max(0.01, min(0.99, math.exp(max(-10.0, sc))))

    def sample_branch(step_idx: int, parent_node: dict | None) -> dict:
        branch = {k: v for k, v in req.items() if k != "strata_photon"}
        branch["seed"] = base_seed + step_idx
        branch["strata_checkpoint"] = False
        if shared_prefix:
            branch["strata_prefix"] = dict(shared_prefix)
        if branch.get("logprobs") is None:
            branch["logprobs"] = True
            branch.setdefault("top_logprobs", 0)
        # Deepening uses a slightly lower temperature for focused refinement; widening uses Weyl QMC spread
        base_t = float(branch.get("temperature", 0.7))
        if parent_node is not None:
            branch["temperature"] = round(max(0.05, base_t * 0.85), 4)
            branch["_ab_mcts_parent_content"] = parent_node["reply"]["choices"][0]["message"].get("content") or ""
        else:
            u = ((step_idx + 0.5) * 0.6180339887498949) % 1.0
            branch["temperature"] = round(max(0.05, base_t * (0.90 + 0.20 * u)), 4)
        ev = threading.Event()
        if parent_cancel.is_set():
            ev.set()
        for attr in ("_strata_key", "_strata_cache_scope", "_strata_memory_private", "_strata_ja_literals"):
            val = getattr(parent_cancel, attr, None)
            if val is not None:
                setattr(ev, attr, val)
        stream = chunks_fn(svc, branch, ids, thinking, tools, max_new, ev, force=force)
        if validator is not None and structured_fn is not None:
            stream = structured_fn(stream, validator)
        return collect_fn(stream)

    for step in range(budget):
        if parent_cancel.is_set():
            break
        # Step 1: Thompson Sampling between GEN (widen) and existing nodes (deepen)
        chosen_parent = None
        if nodes:
            best_draw = rng.betavariate(gen_alpha, gen_beta)
            for nd in nodes:
                draw = rng.betavariate(nd["alpha"], nd["beta"])
                if draw > best_draw:
                    best_draw = draw
                    chosen_parent = nd
        actions.append("deepen" if chosen_parent is not None else "widen")
        reply = sample_branch(step, chosen_parent)
        sc = _candidate_score(reply, cfg["score"])
        rew = reward_from_score(sc)
        new_node = {
            "reply": reply,
            "score": sc,
            "reward": rew,
            "alpha": 1.0 + rew,
            "beta": 1.0 + (1.0 - rew),
            "depth": 0 if chosen_parent is None else (chosen_parent["depth"] + 1),
        }
        nodes.append(new_node)
        if chosen_parent is None:
            gen_alpha += rew
            gen_beta += (1.0 - rew)
        else:
            chosen_parent["alpha"] += rew
            chosen_parent["beta"] += (1.0 - rew)

    cands = [nd["reply"] for nd in nodes]
    out = integrate(cands, {**cfg, "mode": "best_of_n"})
    out["strata_photon"]["mode"] = "ab_mcts"
    out["strata_photon"]["ab_mcts_actions"] = actions
    out["strata_photon"]["widen_count"] = actions.count("widen")
    out["strata_photon"]["deepen_count"] = actions.count("deepen")
    out["strata_photon"]["max_depth"] = max((nd["depth"] for nd in nodes), default=0)
    return out

def run_all(svc, req: dict, ids, thinking, tools, max_new: int, parent_cancel: threading.Event,
            cfg: dict, *, chunks_fn, collect_fn, structured_fn=None, validator=None, force=None) -> dict:
    """Execute N queries over the shared KV prefix and return the integrated OpenAI response."""
    if cfg["mode"] == "ab_mcts":
        return _run_ab_mcts(svc, req, ids, thinking, tools, max_new, parent_cancel, cfg,
                            chunks_fn=chunks_fn, collect_fn=collect_fn,
                            structured_fn=structured_fn, validator=validator, force=force)
    n = cfg["n"]
    base_seed = req.get("seed") if isinstance(req.get("seed"), int) and req["seed"] > 0 else random.randint(1, 2**31 - MAX_N - 1)

    shared_prefix = req.get("strata_prefix")
    if not shared_prefix and len(ids) >= 3:
        shared_prefix = {"tokens": len(ids) - 1}

    child_cancels = [threading.Event() for _ in range(n)]
    stop_watch = threading.Event()

    def propagate_cancel():
        while not stop_watch.wait(0.1):
            if parent_cancel.is_set():
                for ev in child_cancels:
                    ev.set()
                return

    watcher = threading.Thread(target=propagate_cancel, daemon=True)
    watcher.start()

    _PHI_INV = 0.6180339887498949  # Weyl golden-ratio low-discrepancy generator (level-repulsion spacing)

    def make_branch_req(i: int) -> dict:
        branch = {k: v for k, v in req.items() if k != "strata_photon"}
        branch["seed"] = base_seed + i
        branch["strata_checkpoint"] = False
        if cfg.get("qmc_stratify") and n >= 3:
            # Low-discrepancy temperature stratification around base temperature (+/-12%)
            # reduces duplicate-branch variance without degrading per-branch quality.
            base_t = float(branch.get("temperature", 0.7))
            if base_t > 0.05:
                u = ((i + 0.5) * _PHI_INV) % 1.0  # equidistributed in (0, 1)
                branch["temperature"] = round(max(0.05, base_t * (0.88 + 0.24 * u)), 4)
        if shared_prefix:
            branch["strata_prefix"] = dict(shared_prefix)
        if cfg["need_lp"] and branch.get("logprobs") is None:
            branch["logprobs"] = True
            branch.setdefault("top_logprobs", 0)
        return branch

    def run_one(i: int) -> dict:
        ev = child_cancels[i]
        for attr in ("_strata_key", "_strata_cache_scope", "_strata_memory_private", "_strata_ja_literals"):
            val = getattr(parent_cancel, attr, None)
            if val is not None:
                setattr(ev, attr, val)
        branch_req = make_branch_req(i)
        stream = chunks_fn(svc, branch_req, ids, thinking, tools, max_new, ev, force=force)
        if validator is not None and structured_fn is not None:
            stream = structured_fn(stream, validator)
        return collect_fn(stream)

    results: list[dict | None] = [None] * n
    early_stopped = False
    esr = cfg.get("early_stop_ratio", 0.0)
    min_quorum = cfg.get("min_quorum", max(2, (n // 2) + 1))

    def _can_early_stop(done_list: list[dict]) -> bool:
        if esr <= 0.0 or cfg["mode"] == "best_of_n" or len(done_list) < min_quorum:
            return False
        counts: dict[str, int] = {}
        for r in done_list:
            k = _extract_key(r["choices"][0]["message"].get("content") or "", cfg["answer_extractor"])
            counts[k] = counts.get(k, 0) + 1
        top_cnt = max(counts.values())
        return (top_cnt / float(n)) >= esr

    try:
        start_idx = 0
        if cfg["warmup_prefix"]:
            results[0] = run_one(0)
            start_idx = 1
        if start_idx < n:
            pool = concurrent.futures.ThreadPoolExecutor(max_workers=n - start_idx)
            try:
                futs = {pool.submit(run_one, i): i for i in range(start_idx, n)}
                for fut in concurrent.futures.as_completed(futs):
                    idx = futs[fut]
                    results[idx] = fut.result()
                    done_now = [r for r in results if r is not None]
                    if _can_early_stop(done_now):
                        early_stopped = True
                        for j, ev in enumerate(child_cancels):
                            if results[j] is None:
                                ev.set()
                        for other_f in futs:
                            other_f.cancel()
                        break
            finally:
                pool.shutdown(wait=not early_stopped, cancel_futures=early_stopped)
    except Exception:
        for ev in child_cancels:
            ev.set()
        raise
    finally:
        stop_watch.set()
        watcher.join(timeout=1.0)

    completed = [r for r in results if r is not None]
    out = integrate(completed, cfg)
    out["strata_photon"]["requested_n"] = n
    out["strata_photon"]["completed_branches"] = len(completed)
    out["strata_photon"]["early_stopped"] = early_stopped
    return out


def stream_chunks(svc, req: dict, ids, thinking, tools, max_new: int, cancel: threading.Event,
                  cfg: dict, *, chunks_fn, collect_fn, structured_fn=None, validator=None, force=None):
    """Generator yielding keep-alive None during parallel execution, then final OpenAI SSE chunks."""
    out_q: queue.Queue = queue.Queue(maxsize=1)

    def worker():
        try:
            res = run_all(svc, req, ids, thinking, tools, max_new, cancel, cfg,
                          chunks_fn=chunks_fn, collect_fn=collect_fn,
                          structured_fn=structured_fn, validator=validator, force=force)
            out_q.put(("ok", res))
        except BaseException as exc:
            out_q.put(("err", exc))

    t = threading.Thread(target=worker, daemon=True)
    t.start()
    while True:
        try:
            kind, payload = out_q.get(timeout=5.0)
            break
        except queue.Empty:
            if cancel.is_set():
                return
            yield None
    if kind == "err":
        raise payload

    res = payload
    cid, created, model = res["id"], res["created"], res["model"]
    choice = res["choices"][0]
    msg = choice["message"]

    def mk(delta, finish=None):
        return {"id": cid, "object": "chat.completion.chunk", "created": created, "model": model,
                "choices": [{"index": 0, "delta": delta, "finish_reason": finish}]}

    yield mk({"role": "assistant", "content": ""})
    if msg.get("reasoning_content"):
        yield mk({"reasoning_content": msg["reasoning_content"]})
    if msg.get("content"):
        yield mk({"content": msg["content"]})
    if msg.get("tool_calls"):
        yield mk({"tool_calls": msg["tool_calls"]})
    tail = mk({}, choice["finish_reason"])
    tail["usage"] = res["usage"]
    tail["strata_photon"] = res["strata_photon"]
    if res.get("timings"):
        tail["timings"] = res["timings"]
    yield tail
