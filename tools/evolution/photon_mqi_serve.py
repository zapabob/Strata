"""PHOTON Multi-Query Integration (MQI) parallel inference harness for Strata OpenAI API.

Implements the Multi-Query Integration paradigm from PHOTON (arXiv:2512.20687, ACL 2026):
shares a single coarse KV prefix across N concurrent reformulated / diverse-temperature queries
against Strata (`http://127.0.0.1:8080/v1/chat/completions`), then aggregates answers via
logprob-weighted majority voting or Best-of-N selection to boost quality while amortizing KV traffic.
"""
from __future__ import annotations

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
import json
import math
import os
import re
import time
import urllib.request
from typing import Any


@dataclass
class MqiCandidate:
    query_id: int
    prompt: str
    text: str
    answer_key: str
    mean_logprob: float
    latency_s: float


def extract_answer_key(text: str) -> str:
    """Normalizes final answer / numeric / boxed span for majority voting."""
    m = re.findall(r"\\boxed\{([^}]+)\}", text)
    if m:
        return m[-1].strip()
    lines = [ln.strip() for ln in text.strip().splitlines() if ln.strip()]
    return lines[-1][:160] if lines else ""


def build_paraphrased_queries(prompt: str, n: int) -> list[str]:
    """Generates N light-weight perspective variants sharing the exact same system/context prefix."""
    suffixes = [
        "",
        "\n\n要点を整理し、論理的根拠を簡潔に示して回答してください。",
        "\n\n前提条件を検算しながら段階的に結論を導いてください。",
        "\n\n反例や境界条件がないか確認した上で最終回答を述べてください。",
        "\n\n別解の視点からも検証し、最も確実な結論を出力してください。",
    ]
    return [prompt + suffixes[i % len(suffixes)] for i in range(n)]


def aggregate_candidates(cands: list[MqiCandidate], mode: str = "weighted_vote") -> tuple[MqiCandidate, dict[str, Any]]:
    """Aggregates N parallel PHOTON MQI candidates by logprob-weighted majority vote or Best-of-N."""
    if not cands:
        raise ValueError("No candidates to aggregate")
    if mode == "best_of_n":
        winner = max(cands, key=lambda c: c.mean_logprob)
        return winner, {"mode": mode, "agreement": 1.0 / len(cands)}

    scores: dict[str, float] = {}
    counts = Counter(c.answer_key for c in cands)
    for c in cands:
        lp = c.mean_logprob if (isinstance(c.mean_logprob, (int, float)) and math.isfinite(c.mean_logprob)) else -10.0
        w = math.exp(max(-10.0, min(0.0, lp)))
        scores[c.answer_key] = scores.get(c.answer_key, 0.0) + w
    best_key = max(scores.items(), key=lambda kv: kv[1])[0]
    matching = [c for c in cands if c.answer_key == best_key]
    winner = max(matching, key=lambda c: c.mean_logprob)
    return winner, {
        "mode": mode,
        "agreement": counts[best_key] / len(cands),
        "votes": dict(counts),
        "weighted_scores": {k: round(v, 4) for k, v in scores.items()},
    }


def query_strata_one(base_url: str, api_key: str, model: str, prompt: str, qid: int, max_tokens: int, temp: float) -> MqiCandidate:
    t0 = time.perf_counter()
    payload = json.dumps({
        "model": model,
        "messages": [{"role": "user", "content": prompt}],
        "max_tokens": max_tokens,
        "temperature": temp,
        "logprobs": True,
    }).encode("utf-8")
    req = urllib.request.Request(
        f"{base_url.rstrip('/')}/chat/completions",
        data=payload,
        headers={
            "Content-Type": "application/json",
            **({"Authorization": f"Bearer {api_key}"} if api_key else {}),
        },
        method="POST",
    )
    with urllib.request.urlopen(req, timeout=180) as resp:
        data = json.loads(resp.read().decode("utf-8"))
    choice = data["choices"][0]
    text = choice["message"]["content"] or ""
    lp_items = (choice.get("logprobs") or {}).get("content") or []
    mean_lp = sum(float(x.get("logprob", -0.5)) for x in lp_items) / len(lp_items) if lp_items else -0.5
    return MqiCandidate(
        query_id=qid,
        prompt=prompt,
        text=text,
        answer_key=extract_answer_key(text),
        mean_logprob=mean_lp,
        latency_s=round(time.perf_counter() - t0, 3),
    )


def run_mqi(base_url: str, api_key: str, model: str, prompt: str, n: int = 4, max_tokens: int = 512, mode: str = "weighted_vote") -> dict[str, Any]:
    queries = build_paraphrased_queries(prompt, n)
    t0 = time.perf_counter()
    with ThreadPoolExecutor(max_workers=n) as ex:
        futs = [
            ex.submit(query_strata_one, base_url, api_key, model, q, i, max_tokens, 0.25 if i == 0 else 0.65)
            for i, q in enumerate(queries)
        ]
        cands = [f.result() for f in futs]
    winner, meta = aggregate_candidates(cands, mode=mode)
    return {
        "winner_text": winner.text,
        "winner_id": winner.query_id,
        "wall_s": round(time.perf_counter() - t0, 3),
        "meta": meta,
    }




def serve_mqi_proxy(listen_host: str, listen_port: int, base_url: str, api_key: str, default_n: int, mode: str) -> None:
    """OpenAI-compatible local proxy forwarding /v1/chat/completions through PHOTON Multi-Query Integration."""
    from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

    class Handler(BaseHTTPRequestHandler):
        def do_POST(self) -> None:
            length = int(self.headers.get("Content-Length", "0"))
            body = json.loads(self.rfile.read(length).decode("utf-8"))
            msgs = body.get("messages") or []
            user_prompt = next((m.get("content", "") for m in reversed(msgs) if m.get("role") == "user"), "")
            model = body.get("model", "qwen4-35b-a3b")
            max_tok = int(body.get("max_tokens", 512))
            n_q = int(body.get("photon_n", default_n))
            out = run_mqi(base_url, api_key, model, user_prompt, n=n_q, max_tokens=max_tok, mode=mode)
            resp = {
                "id": f"photon-mqi-{int(time.time())}",
                "object": "chat.completion",
                "model": model,
                "choices": [{"index": 0, "message": {"role": "assistant", "content": out["winner_text"]}, "finish_reason": "stop"}],
                "photon_meta": out["meta"],
            }
            raw = json.dumps(resp, ensure_ascii=False).encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Content-Length", str(len(raw)))
            self.end_headers()
            self.wfile.write(raw)

    print(f"PHOTON MQI OpenAI proxy listening on http://{listen_host}:{listen_port}/v1 -> {base_url} (N={default_n}, mode={mode})")
    ThreadingHTTPServer((listen_host, listen_port), Handler).serve_forever()


def main() -> int:
    ap = argparse.ArgumentParser(description="PHOTON Multi-Query Integration client for Strata")
    ap.add_argument("--base-url", default="http://127.0.0.1:8080/v1")
    ap.add_argument("--api-key", default=os.environ.get("STRATA_API_KEY", ""))
    ap.add_argument("--model", default="qwen4-35b-a3b")
    ap.add_argument("--prompt", default="")
    ap.add_argument("--listen", default="", help="Start OpenAI-compatible PHOTON MQI proxy (e.g. 127.0.0.1:8081)")
    ap.add_argument("-n", "--num-queries", type=int, default=4)
    ap.add_argument("--max-tokens", type=int, default=512)
    ap.add_argument("--mode", choices=("weighted_vote", "best_of_n"), default="weighted_vote")
    args = ap.parse_args()
    if args.listen:
        host, _, port_s = args.listen.partition(":")
        serve_mqi_proxy(host or "127.0.0.1", int(port_s or "8081"), args.base_url, args.api_key, args.num_queries, args.mode)
        return 0
    if not args.prompt:
        ap.error("--prompt or --listen is required")
    res = run_mqi(args.base_url, args.api_key, args.model, args.prompt, args.num_queries, args.max_tokens, args.mode)
    print(json.dumps(res, ensure_ascii=False, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
