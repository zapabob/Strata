"""QSA (Quantized Sparse Attention) Oracle Reference Implementation.

Matches ``engine/include/strata/kernels/qsa_indexer.cuh`` semantics identically:
- ``top_k_indices(scores, budget, guard=True)``:
  - Non-finite scores (when ``guard=True``) or NaN (when ``guard=False``) map to ``-inf``.
  - Ties strictly prefer earlier token positions (smaller index).
  - Selected positions are returned sorted in ascending chronological time order.
- Supports mandatory attention sinks (first ``n_sink`` tokens) and local sliding-window
  tail retention (last ``n_tail`` tokens) plus quantized key-summary block scoring.
"""
from __future__ import annotations

import math
import numpy as np

from .parity import stable_softmax


def top_k_indices(scores: np.ndarray, budget: int, *, guard: bool = True) -> list[int]:
    """Exact mirror of ``strata::kernels::qsa::top_k_indices``."""
    arr = np.asarray(scores, dtype=np.float64).ravel()
    count = int(arr.size)
    if count < 0 or budget < 0:
        raise ValueError("invalid sparse attention selection size")
    k = min(count, int(budget))
    if k == 0:
        return []
    if k == count:
        return list(range(count))

    def _safe_score(idx: int) -> float:
        v = float(arr[idx])
        if guard:
            return v if math.isfinite(v) else -math.inf
        return v if not math.isnan(v) else -math.inf

    # Sort descending by safe score, ties broken by ascending index (earlier token wins)
    ranked = sorted(range(count), key=lambda i: (-_safe_score(i), i))
    return sorted(ranked[:k])


def select_qsa_positions(
    scores: np.ndarray,
    budget: int,
    *,
    n_sink: int = 4,
    n_tail: int = 64,
    guard: bool = True,
) -> list[int]:
    """Select chronological KV positions: mandatory sinks + top-k middle + mandatory tail."""
    arr = np.asarray(scores, dtype=np.float64).ravel()
    n = int(arr.size)
    if budget <= 0 or n == 0:
        return []
    if budget >= n:
        return list(range(n))

    sink = list(range(min(n_sink, n)))
    tail_start = max(len(sink), n - n_tail)
    tail = list(range(tail_start, n))
    mandatory = sorted(set(sink) | set(tail))
    if len(mandatory) >= budget:
        # Preserve sinks first, then most recent tail tokens up to budget
        keep_tail = max(0, budget - len(sink))
        return sorted(set(sink[:budget]) | set(tail[len(tail) - keep_tail :] if keep_tail else []))

    rem = budget - len(mandatory)
    mid_indices = [i for i in range(n) if i not in set(mandatory)]
    mid_scores = arr[mid_indices]
    picked_rel = top_k_indices(mid_scores, rem, guard=guard)
    picked_mid = [mid_indices[r] for r in picked_rel]
    return sorted(set(mandatory) | set(picked_mid))


def qsa_quantized_key_scores(
    q: np.ndarray,
    k_cache: np.ndarray,
    *,
    quant_bits: int = 4,
) -> np.ndarray:
    """Compute QSA indexer proxy scores using symmetrically quantized key summaries.

    q:       [D]
    k_cache: [T, D]
    returns: [T] float64 scores
    """
    q64 = np.asarray(q, dtype=np.float64)
    k64 = np.asarray(k_cache, dtype=np.float64)
    qmax = (1 << (quant_bits - 1)) - 1
    amax = np.max(np.abs(k64), axis=-1, keepdims=True)
    scale = np.where(amax > 0.0, amax / qmax, 1.0)
    k_q = np.clip(np.round(k64 / scale), -qmax, qmax) * scale
    return (k_q @ q64) / math.sqrt(q64.shape[-1])


def qsa_attention_ref(
    q: np.ndarray,
    k: np.ndarray,
    v: np.ndarray,
    *,
    budget: int,
    n_sink: int = 4,
    n_tail: int = 16,
    quant_bits: int = 4,
    scores_override: np.ndarray | None = None,
) -> tuple[np.ndarray, list[int]]:
    """Single-query QSA attention reference: returns ``(output [D], selected_indices)``."""
    q64 = np.asarray(q, dtype=np.float64)
    k64 = np.asarray(k, dtype=np.float64)
    v64 = np.asarray(v, dtype=np.float64)
    idx_scores = (
        np.asarray(scores_override, dtype=np.float64)
        if scores_override is not None
        else qsa_quantized_key_scores(q64, k64, quant_bits=quant_bits)
    )
    selected = select_qsa_positions(idx_scores, budget, n_sink=n_sink, n_tail=n_tail)
    if not selected:
        return np.zeros(v64.shape[-1], dtype=np.float64), []
    k_sel = k64[selected]
    v_sel = v64[selected]
    logits = (k_sel @ q64) / math.sqrt(q64.shape[-1])
    weights = stable_softmax(logits, axis=-1)
    return weights @ v_sel, selected
