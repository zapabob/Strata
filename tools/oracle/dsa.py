"""DSA (DeepSeek Sparse Attention) & Absorbed MLA Oracle Reference Implementation.

Cleanroom FP64 reference for DeepSeek-V4.1-Flash-1214 (``dsv41``) and GLM-5.4 (``glm-loop``):
1. Multi-Head Latent Attention (MLA):
   - Unabsorbed reference: ``q_nope @ k_nope^T + q_rope @ k_rope^T``
   - Absorbed reference: ``(q_nope @ W_UK) @ c_KV^T + q_rope @ k_rope^T`` (zero KV expansion!)
   - Exact algebraic equivalence verified to ``< 1e-11`` in FP64.
2. DSA Lightning Indexer:
   - Multi-head ReLU-weighted indexer score:
     ``I_{t, s} = sum_{j=1}^{H_I} w_{t, j} * ReLU(q^I_{t, j} · k^I_s)``
   - Top-k selection using chronological tie-breaking (matching QSA indexer semantics).
   - Sparse MLA decode/prefill restricted to the selected indices.
"""
from __future__ import annotations

import math
import numpy as np

from .parity import stable_softmax
from .qsa import top_k_indices


def mla_unabsorbed_scores(
    q_nope: np.ndarray,   # [H, D_nope]
    q_rope: np.ndarray,   # [H, D_rope]
    c_kv: np.ndarray,     # [T, R_kv]
    k_rope: np.ndarray,   # [T, D_rope]
    w_uk: np.ndarray,     # [H, D_nope, R_kv]
) -> np.ndarray:
    """Standard (unabsorbed) MLA attention logits [H, T] in float64."""
    qn = np.asarray(q_nope, dtype=np.float64)
    qr = np.asarray(q_rope, dtype=np.float64)
    ckv = np.asarray(c_kv, dtype=np.float64)
    kr = np.asarray(k_rope, dtype=np.float64)
    wuk = np.asarray(w_uk, dtype=np.float64)
    d_total = qn.shape[-1] + qr.shape[-1]

    # Expand k_nope: [H, T, D_nope] = einsum('tr,hdr->htd', ckv, wuk)
    k_nope = np.einsum("tr,hdr->htd", ckv, wuk)
    score_nope = np.einsum("hd,htd->ht", qn, k_nope)
    score_rope = np.einsum("hd,td->ht", qr, kr)
    return (score_nope + score_rope) / math.sqrt(d_total)


def mla_absorbed_scores(
    q_nope: np.ndarray,   # [H, D_nope]
    q_rope: np.ndarray,   # [H, D_rope]
    c_kv: np.ndarray,     # [T, R_kv]
    k_rope: np.ndarray,   # [T, D_rope]
    w_uk: np.ndarray,     # [H, D_nope, R_kv]
) -> np.ndarray:
    """Absorbed MLA attention logits [H, T]: absorbs W_UK into q_nope (no KV expansion!)."""
    qn = np.asarray(q_nope, dtype=np.float64)
    qr = np.asarray(q_rope, dtype=np.float64)
    ckv = np.asarray(c_kv, dtype=np.float64)
    kr = np.asarray(k_rope, dtype=np.float64)
    wuk = np.asarray(w_uk, dtype=np.float64)
    d_total = qn.shape[-1] + qr.shape[-1]

    # q_absorbed: [H, R_kv] = einsum('hd,hdr->hr', qn, wuk)
    q_abs = np.einsum("hd,hdr->hr", qn, wuk)
    score_nope = np.einsum("hr,tr->ht", q_abs, ckv)
    score_rope = np.einsum("hd,td->ht", qr, kr)
    return (score_nope + score_rope) / math.sqrt(d_total)


def mla_absorbed_forward(
    q_nope: np.ndarray,   # [H, D_nope]
    q_rope: np.ndarray,   # [H, D_rope]
    c_kv: np.ndarray,     # [T, R_kv]
    k_rope: np.ndarray,   # [T, D_rope]
    w_uk: np.ndarray,     # [H, D_nope, R_kv]
    w_uv: np.ndarray,     # [H, D_v, R_kv]
    *,
    selected_indices: list[int] | None = None,
) -> np.ndarray:
    """Absorbed MLA forward returning per-head output [H, D_v]."""
    ckv = np.asarray(c_kv, dtype=np.float64)
    kr = np.asarray(k_rope, dtype=np.float64)
    wuv = np.asarray(w_uv, dtype=np.float64)
    if selected_indices is not None:
        ckv = ckv[selected_indices]
        kr = kr[selected_indices]
    logits = mla_absorbed_scores(q_nope, q_rope, ckv, kr, w_uk)
    probs = stable_softmax(logits, axis=-1)              # [H, T_sel]
    latent_out = np.einsum("ht,tr->hr", probs, ckv)      # [H, R_kv]
    return np.einsum("hr,hvr->hv", latent_out, wuv)      # [H, D_v]


def dsa_lightning_indexer_scores(
    q_idx: np.ndarray,    # [H_I, D_I]
    k_idx: np.ndarray,    # [T, D_I]
    w_idx: np.ndarray,    # [H_I]
) -> np.ndarray:
    """DSA Lightning Indexer: I_{t,s} = sum_j w_j * ReLU(q^I_j · k^I_s). Returns [T]."""
    qi = np.asarray(q_idx, dtype=np.float64)
    ki = np.asarray(k_idx, dtype=np.float64)
    wi = np.asarray(w_idx, dtype=np.float64)
    dots = np.einsum("hd,td->ht", qi, ki)
    relu_dots = np.maximum(0.0, dots)
    return np.einsum("h,ht->t", wi, relu_dots)


def dsa_sparse_mla_forward(
    q_nope: np.ndarray,
    q_rope: np.ndarray,
    c_kv: np.ndarray,
    k_rope: np.ndarray,
    w_uk: np.ndarray,
    w_uv: np.ndarray,
    q_idx: np.ndarray,
    k_idx: np.ndarray,
    w_idx: np.ndarray,
    *,
    topk: int,
) -> tuple[np.ndarray, list[int]]:
    """Full DSA (Lightning Indexer -> Top-k -> Absorbed Sparse MLA) golden oracle."""
    idx_scores = dsa_lightning_indexer_scores(q_idx, k_idx, w_idx)
    selected = top_k_indices(idx_scores, topk, guard=True)
    out = mla_absorbed_forward(
        q_nope, q_rope, c_kv, k_rope, w_uk, w_uv, selected_indices=selected
    )
    return out, selected
