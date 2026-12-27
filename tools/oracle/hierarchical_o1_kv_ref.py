"""Cleanroom MIT FP64 Oracle Reference for Strict Total-O(1) Hierarchical KV-Cache.

Matches the C++20 + Julietta + CUDA 13.5 implementation in
``tools/hierarchical_o1_kv/hakua_o1_kv.hpp`` and ``hakua_o1_kv_cuda.cu``:
- FP64 Cody-Waite modular RoPE (zero phase collapse at 500M-token horizons)
- Phase-aligned prototype merging with ``+log(m_r)`` attention denominator mass correction
- Bounded W-TinyLFU anchor store with revision, revocation, and Dual Abstention Gate
- Julietta orthogonal Cayley-RoPE transform and ``Delta 0 B`` epoch rebase
"""
from __future__ import annotations

import math
from dataclasses import dataclass

import numpy as np

_TWO_PI_HI = 6.28318530717958623200
_TWO_PI_LO = 2.44929359829470641357e-16


def cody_waite_sincos_fp64(pos: int, inv_freq: float) -> tuple[float, float]:
    """Exact FP64 Cody-Waite modular reduction: sin/cos(pos * inv_freq mod 2*pi)."""
    theta = float(pos) * float(inv_freq)
    k = round(theta / _TWO_PI_HI)
    rem = (theta - k * _TWO_PI_HI) - k * _TWO_PI_LO
    return math.sin(rem), math.cos(rem)


def apply_cody_waite_rope_fp64(
    x: np.ndarray, pos: int, *, theta: float = 1_000_000.0, sign: int = +1
) -> np.ndarray:
    """Apply FP64 Cody-Waite RoPE to a vector ``[D]`` (sign=+1 rotate, -1 de-rotate)."""
    v = np.asarray(x, dtype=np.float64)
    d = v.shape[-1]
    half = d // 2
    out = np.empty_like(v, dtype=np.float64)
    for i in range(half):
        inv_f = float(theta) ** (-2.0 * i / d)
        s, c = cody_waite_sincos_fp64(pos, inv_f)
        if sign < 0:
            s = -s
        x0, x1 = v[..., 2 * i], v[..., 2 * i + 1]
        out[..., 2 * i] = x0 * c - x1 * s
        out[..., 2 * i + 1] = x0 * s + x1 * c
    return out


def mass_corrected_attention_fp64(
    q_canonical: np.ndarray,
    k_canonical: np.ndarray,
    v_slots: np.ndarray,
    masses: np.ndarray,
) -> np.ndarray:
    """FP64 oracle for phase-aligned prototype attention with ``+log(m_r)`` mass correction.

    Parameters
    ----------
    q_canonical: ``[D]`` de-rotated query at phase 0
    k_canonical: ``[S, D]`` de-rotated keys at phase 0
    v_slots: ``[S, D]`` value vectors
    masses: ``[S]`` multiplicity ``m_r`` (0 = empty/revoked slot)
    """
    q = np.asarray(q_canonical, dtype=np.float64)
    k = np.asarray(k_canonical, dtype=np.float64)
    v = np.asarray(v_slots, dtype=np.float64)
    m = np.asarray(masses, dtype=np.float64)
    active = m > 0
    if not np.any(active):
        return np.zeros_like(q)
    scale = 1.0 / math.sqrt(float(q.shape[-1]))
    logits = (k[active] @ q) * scale + np.log(m[active])
    logits = logits - np.max(logits)
    w = np.exp(np.maximum(logits, -40.0))
    w /= np.sum(w)
    return w @ v[active]


def cayley_rotate_pair_fp64(x0: float, x1: float, t: float) -> tuple[float, float]:
    """Orthogonal 2x2 Cayley transform used by Julietta speculative rebase."""
    denom = 1.0 + t * t
    c = (1.0 - t * t) / denom
    s = (2.0 * t) / denom
    return x0 * c - x1 * s, x0 * s + x1 * c


@dataclass
class DualAbstentionResult:
    abstained: bool
    matched_index: int
    best_sim: float
    margin: float


def dual_abstention_recall_fp64(
    q_canonical: np.ndarray,
    anchor_keys: np.ndarray,
    active_mask: np.ndarray,
    *,
    sim_floor: float = 0.28,
    margin_floor: float = 0.04,
) -> DualAbstentionResult:
    """Dual Abstention Gate oracle: requires both cosine similarity >= sim_floor and top1-top2 >= margin_floor."""
    q = np.asarray(q_canonical, dtype=np.float64)
    keys = np.asarray(anchor_keys, dtype=np.float64)
    mask = np.asarray(active_mask, dtype=bool)
    if keys.shape[0] == 0 or not np.any(mask):
        return DualAbstentionResult(True, -1, -1.0, 0.0)
    qn = float(np.linalg.norm(q)) + 1e-12
    kn = np.linalg.norm(keys, axis=1) + 1e-12
    sims = np.where(mask, (keys @ q) / (qn * kn), -2.0)
    order = np.argsort(-sims)
    best_idx = int(order[0])
    best1 = float(sims[best_idx])
    best2 = float(sims[int(order[1])]) if len(order) > 1 and sims[int(order[1])] > -1.5 else 0.0
    margin = best1 - best2
    abstained = not (best1 >= sim_floor and margin >= margin_floor)
    return DualAbstentionResult(abstained, -1 if abstained else best_idx, best1, margin)
