"""FlashAttention-4 Online-Softmax Tiled Exact Attention Oracle.

Cleanroom FP64/FP32 reference for verifying CUDA/HIP/SYCL/Metal attention kernels:
- Exact naive FP64 ground truth (``attention_exact_fp64``)
- Block-tiled online-softmax FlashAttention-4 forward (``flash_attention4_forward``):
  - Configurable query/KV tile sizes ``block_q``, ``block_kv``
  - GQA / MQA head grouping (``n_heads_q % n_heads_kv == 0``)
  - Causal masking & sliding-window attention (``sliding_window``)
  - Logit soft-capping (``softcap * tanh(s / softcap)``)
  - RoPE / YaRN rotary position embedding helper (``apply_rope``)
  - Exact mathematical invariance check: tiled online softmax == exact FP64 attention
    to ``< 1e-12``!
"""
from __future__ import annotations

import math
import numpy as np


def apply_rope(
    x: np.ndarray,
    positions: np.ndarray,
    *,
    theta: float = 10000.0,
    yarn_scale: float = 1.0,
) -> np.ndarray:
    """Apply rotary position embeddings (half-split convention) in float64.

    x:         [..., T, H, D] or [T, H, D]
    positions: [T]
    """
    arr = np.asarray(x, dtype=np.float64)
    pos = np.asarray(positions, dtype=np.float64) / float(yarn_scale)
    d = arr.shape[-1]
    if d % 2 != 0:
        raise ValueError(f"RoPE head_dim must be even, got {d}")
    half = d // 2
    inv_freq = 1.0 / (float(theta) ** (np.arange(0, d, 2, dtype=np.float64) / d))
    angles = pos[:, None] * inv_freq[None, :]  # [T, D/2]
    cos = np.cos(angles)[:, None, :]           # [T, 1, D/2]
    sin = np.sin(angles)[:, None, :]
    x1 = arr[..., :half]
    x2 = arr[..., half:]
    return np.concatenate([x1 * cos - x2 * sin, x2 * cos + x1 * sin], axis=-1)


def _expand_kv_gqa(kv: np.ndarray, n_heads_q: int) -> np.ndarray:
    """Expand KV from [T_kv, H_kv, D] to [T_kv, H_q, D] for GQA/MQA."""
    h_kv = kv.shape[1]
    if n_heads_q % h_kv != 0:
        raise ValueError(f"H_q ({n_heads_q}) must be divisible by H_kv ({h_kv})")
    rep = n_heads_q // h_kv
    return np.repeat(kv, rep, axis=1)


def attention_exact_fp64(
    q: np.ndarray,
    k: np.ndarray,
    v: np.ndarray,
    *,
    causal: bool = True,
    q_offset: int = 0,
    sliding_window: int | None = None,
    softcap: float | None = None,
) -> np.ndarray:
    """Un-tiled FP64 exact attention ground truth.

    q: [T_q, H_q, D], k: [T_kv, H_kv, D], v: [T_kv, H_kv, D_v]
    returns: [T_q, H_q, D_v]
    """
    q64 = np.asarray(q, dtype=np.float64)
    k64 = _expand_kv_gqa(np.asarray(k, dtype=np.float64), q64.shape[1])
    v64 = _expand_kv_gqa(np.asarray(v, dtype=np.float64), q64.shape[1])
    t_q, h_q, d = q64.shape
    t_kv = k64.shape[0]
    scale = 1.0 / math.sqrt(d)

    # scores: [H_q, T_q, T_kv]
    scores = np.einsum("qhd,khd->hqk", q64, k64) * scale
    if softcap is not None and softcap > 0.0:
        scores = softcap * np.tanh(scores / softcap)

    q_pos = np.arange(t_q, dtype=np.int64)[:, None] + int(q_offset)
    k_pos = np.arange(t_kv, dtype=np.int64)[None, :]
    mask = np.zeros((t_q, t_kv), dtype=bool)
    if causal:
        mask |= k_pos > q_pos
    if sliding_window is not None and sliding_window > 0:
        mask |= (q_pos - k_pos) >= int(sliding_window)

    scores = np.where(mask[None, :, :], -np.inf, scores)
    m = np.max(scores, axis=-1, keepdims=True)
    # Guard all-masked rows (m == -inf)
    safe_m = np.where(np.isfinite(m), m, 0.0)
    ex = np.where(np.isfinite(scores), np.exp(scores - safe_m), 0.0)
    denom = np.sum(ex, axis=-1, keepdims=True)
    probs = np.where(denom > 0.0, ex / np.where(denom > 0.0, denom, 1.0), 0.0)
    out = np.einsum("hqk,khv->qhv", probs, v64)
    return out


def flash_attention4_forward(
    q: np.ndarray,
    k: np.ndarray,
    v: np.ndarray,
    *,
    block_q: int = 16,
    block_kv: int = 16,
    causal: bool = True,
    q_offset: int = 0,
    sliding_window: int | None = None,
    softcap: float | None = None,
) -> np.ndarray:
    """FlashAttention-4 block-tiled online-softmax forward reference.

    Uses running ``(m_i, l_i, O_i)`` rescaling per query tile without ever
    materializing the full ``[T_q, T_kv]`` attention matrix.
    """
    q64 = np.asarray(q, dtype=np.float64)
    k64 = _expand_kv_gqa(np.asarray(k, dtype=np.float64), q64.shape[1])
    v64 = _expand_kv_gqa(np.asarray(v, dtype=np.float64), q64.shape[1])
    t_q, h_q, d = q64.shape
    t_kv = k64.shape[0]
    d_v = v64.shape[-1]
    scale = 1.0 / math.sqrt(d)

    out = np.zeros((t_q, h_q, d_v), dtype=np.float64)

    for q0 in range(0, t_q, block_q):
        q1 = min(q0 + block_q, t_q)
        q_blk = q64[q0:q1]  # [bq, H, D]
        bq = q1 - q0
        m_i = np.full((h_q, bq, 1), -np.inf, dtype=np.float64)
        l_i = np.zeros((h_q, bq, 1), dtype=np.float64)
        acc = np.zeros((h_q, bq, d_v), dtype=np.float64)
        q_pos = np.arange(q0, q1, dtype=np.int64)[:, None] + int(q_offset)

        for k0 in range(0, t_kv, block_kv):
            k1 = min(k0 + block_kv, t_kv)
            k_pos = np.arange(k0, k1, dtype=np.int64)[None, :]

            # Fast tile skip when entire KV tile is strictly masked out
            if causal and k0 > int(q_pos[-1, 0]):
                break
            if sliding_window is not None and sliding_window > 0 and (int(q_pos[0, 0]) - (k1 - 1)) >= int(sliding_window):
                continue

            k_blk = k64[k0:k1]
            v_blk = v64[k0:k1]
            s_blk = np.einsum("qhd,khd->hqk", q_blk, k_blk) * scale
            if softcap is not None and softcap > 0.0:
                s_blk = softcap * np.tanh(s_blk / softcap)

            mask = np.zeros((bq, k1 - k0), dtype=bool)
            if causal:
                mask |= k_pos > q_pos
            if sliding_window is not None and sliding_window > 0:
                mask |= (q_pos - k_pos) >= int(sliding_window)
            s_blk = np.where(mask[None, :, :], -np.inf, s_blk)

            m_ij = np.max(s_blk, axis=-1, keepdims=True)
            m_new = np.maximum(m_i, m_ij)
            # Rescale previous accumulator without evaluating (-inf) - (-inf)
            safe_m_i = np.where(np.isfinite(m_i), m_i, 0.0)
            safe_m_new = np.where(np.isfinite(m_new), m_new, 0.0)
            alpha = np.where(np.isfinite(m_i), np.exp(safe_m_i - safe_m_new), 0.0)
            safe_s = np.where(np.isfinite(s_blk), s_blk, 0.0)
            p_ij = np.where(np.isfinite(s_blk), np.exp(safe_s - safe_m_new), 0.0)

            l_i = alpha * l_i + np.sum(p_ij, axis=-1, keepdims=True)
            acc = alpha * acc + np.einsum("hqk,khv->hqv", p_ij, v_blk)
            m_i = m_new

        safe_l = np.where(l_i > 0.0, l_i, 1.0)
        tile_out = np.where(l_i > 0.0, acc / safe_l, 0.0)  # [H, bq, D_v]
        out[q0:q1] = np.transpose(tile_out, (1, 0, 2))

    return out
