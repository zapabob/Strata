"""Numerical Parity & Golden-36 Verification Metrics for Engine Oracles.

Every metric computes in float64 to avoid catastrophic cancellation when
comparing a candidate engine (FP16/BF16/CUDA/HIP/SYCL/Metal/quantized)
against a golden FP64/FP32 oracle reference.
"""
from __future__ import annotations

from dataclasses import asdict, dataclass
from typing import Any

import numpy as np


def stable_softmax(logits: np.ndarray, axis: int = -1) -> np.ndarray:
    """Numerically stable float64 softmax."""
    x = np.asarray(logits, dtype=np.float64)
    x_max = np.max(x, axis=axis, keepdims=True)
    ex = np.exp(x - x_max)
    return ex / np.sum(ex, axis=axis, keepdims=True)


def kl_divergence(logits_ref: np.ndarray, logits_cand: np.ndarray, *, eps: float = 1e-12) -> float:
    """Mean forward KL divergence D_KL(P_ref || P_cand) in nats over the last axis."""
    p = np.clip(stable_softmax(logits_ref, axis=-1), eps, 1.0)
    q = np.clip(stable_softmax(logits_cand, axis=-1), eps, 1.0)
    p = p / np.sum(p, axis=-1, keepdims=True)
    q = q / np.sum(q, axis=-1, keepdims=True)
    kl = np.sum(p * (np.log(p) - np.log(q)), axis=-1)
    return float(np.mean(kl))


def top1_agreement(logits_ref: np.ndarray, logits_cand: np.ndarray) -> float:
    """Fraction of positions where argmax(logits_ref) == argmax(logits_cand)."""
    a = np.argmax(np.asarray(logits_ref, dtype=np.float64), axis=-1)
    b = np.argmax(np.asarray(logits_cand, dtype=np.float64), axis=-1)
    return float(np.mean(a == b))


def topk_jaccard(logits_ref: np.ndarray, logits_cand: np.ndarray, k: int = 100) -> float:
    """Mean Jaccard similarity between top-k token sets along the last axis."""
    r = np.asarray(logits_ref, dtype=np.float64)
    c = np.asarray(logits_cand, dtype=np.float64)
    if r.ndim == 1:
        r = r[None, :]
        c = c[None, :]
    r = r.reshape(-1, r.shape[-1])
    c = c.reshape(-1, c.shape[-1])
    kk = min(k, r.shape[-1])
    scores = []
    for row_r, row_c in zip(r, c):
        set_r = set(np.argpartition(row_r, -kk)[-kk:].tolist())
        set_c = set(np.argpartition(row_c, -kk)[-kk:].tolist())
        union = len(set_r | set_c)
        scores.append(len(set_r & set_c) / union if union else 1.0)
    return float(np.mean(scores))


def hidden_stage_error(h_ref: np.ndarray, h_cand: np.ndarray) -> dict[str, float]:
    """Compare intermediate hidden states (e.g. L00_mixer / L00_ffn) in float64."""
    a = np.asarray(h_ref, dtype=np.float64).ravel()
    b = np.asarray(h_cand, dtype=np.float64).ravel()
    if a.shape != b.shape:
        raise ValueError(f"Shape mismatch: {a.shape} vs {b.shape}")
    diff = a - b
    max_abs = float(np.max(np.abs(diff))) if diff.size else 0.0
    rmse = float(np.sqrt(np.mean(diff * diff))) if diff.size else 0.0
    denom = float(np.linalg.norm(a) * np.linalg.norm(b))
    cos = float(np.dot(a, b) / denom) if denom > 0.0 else (1.0 if max_abs == 0.0 else 0.0)
    return {"max_abs": max_abs, "rmse": rmse, "cosine_sim": cos}


@dataclass(frozen=True)
class ParityReport:
    name: str
    passed: bool
    kld: float
    top1: float
    topk_jaccard: float
    max_abs_err: float
    cosine_sim: float
    details: dict[str, Any]

    def to_dict(self) -> dict[str, Any]:
        return asdict(self)


def evaluate_parity_gate(
    name: str,
    logits_ref: np.ndarray,
    logits_cand: np.ndarray,
    *,
    max_kld: float = 1e-3,
    min_top1: float = 1.0,
    min_jaccard: float = 0.95,
    k: int = 100,
) -> ParityReport:
    """Evaluate a candidate engine's logits against golden reference logits."""
    kld = kl_divergence(logits_ref, logits_cand)
    t1 = top1_agreement(logits_ref, logits_cand)
    jac = topk_jaccard(logits_ref, logits_cand, k=k)
    err = hidden_stage_error(logits_ref, logits_cand)
    passed = (kld <= max_kld) and (t1 >= min_top1) and (jac >= min_jaccard)
    return ParityReport(
        name=name,
        passed=passed,
        kld=kld,
        top1=t1,
        topk_jaccard=jac,
        max_abs_err=err["max_abs"],
        cosine_sim=err["cosine_sim"],
        details={
            "thresholds": {"max_kld": max_kld, "min_top1": min_top1, "min_jaccard": min_jaccard, "k": k},
            "rmse": err["rmse"],
        },
    )
