"""Additional Engine-Specific Oracle Primitives (GDN, Mamba-2, Spin8 KV, mHC, Sigmoid-MoE, PQ2, 4-Layer Block).

Completes 100% coverage across every engine binary in Hakua / Strata:
- ``gdn_step_ref``: Gated DeltaNet recurrent linear attention (Qwen3.6 / Ornith-1.5 / Qwen3.8-Flash-Next / Universal)
- ``mamba2_step_ref``: Mamba-2 state-space recurrence (Universal)
- ``spin8_kv_quantize`` / ``spin8_kv_dequantize``: Spin8 Hadamard-rotated 8-bit KV cache (Qwen3.8 Dense ``strata-q38``)
- ``mhc_mix_ref``: Manifold-Constrained Hyper-Connections via Sinkhorn doubly-stochastic mixing (DeepSeek-V4.1)
- ``sigmoid_moe_ref``: Top-k Sigmoid-routed MoE + optional shared expert (DeepSeek-V4.1, GLM-5.4, Muse-Glimmer, Ling-3.2)
- ``pq2_quantize`` / ``pq2_dequantize``: 2-bit Product Quantization codebook reference (Inkling-2-Mini ``strata-inkling``)
- ``universal_block_forward``: Four-layer orthogonal residual/norm contract from ``ORACLE_LAYERS.md`` (ALL engines)
"""
from __future__ import annotations

from typing import Callable

import numpy as np

from .dflash2 import rms_norm
from .gsq_rco import rco_rotate_rows, rco_unrotate_rows
from .loop import sigmoid


def gdn_step_ref(
    state: np.ndarray,   # [H, D_k, D_v]
    q: np.ndarray,       # [H, D_k]
    k: np.ndarray,       # [H, D_k]
    v: np.ndarray,       # [H, D_v]
    alpha: np.ndarray,   # [H] decay gate in (0, 1)
    beta: np.ndarray,    # [H] delta write gate in (0, 1)
) -> tuple[np.ndarray, np.ndarray]:
    """Single-step Gated DeltaNet (GDN) recurrence in float64.

    S_t = alpha_t * S_{t-1} + beta_t * k_t (v_t - (alpha_t * S_{t-1})^T k_t)^T
    y_t = S_t^T q_t
    """
    s_prev = np.asarray(state, dtype=np.float64)
    q64 = np.asarray(q, dtype=np.float64)
    k64 = np.asarray(k, dtype=np.float64)
    v64 = np.asarray(v, dtype=np.float64)
    a64 = np.asarray(alpha, dtype=np.float64)[:, None, None]
    b64 = np.asarray(beta, dtype=np.float64)[:, None]

    decayed = a64 * s_prev                               # [H, D_k, D_v]
    pred_v = np.einsum("hkv,hk->hv", decayed, k64)       # [H, D_v]
    err = v64 - pred_v                                   # [H, D_v]
    s_new = decayed + np.einsum("hk,hv->hkv", b64 * k64, err)
    y = np.einsum("hkv,hk->hv", s_new, q64)
    return s_new, y


def mamba2_step_ref(
    state: np.ndarray,   # [H, P, N]
    x: np.ndarray,       # [H, P]
    a_decay: np.ndarray, # [H] exp(dt * A) in (0, 1)
    b_in: np.ndarray,    # [H, N]
    c_out: np.ndarray,   # [H, N]
    d_skip: np.ndarray,  # [H]
    dt: np.ndarray,      # [H]
) -> tuple[np.ndarray, np.ndarray]:
    """Single-step Mamba-2 structured state-space recurrence in float64."""
    s = np.asarray(state, dtype=np.float64)
    x64 = np.asarray(x, dtype=np.float64)
    a64 = np.asarray(a_decay, dtype=np.float64)[:, None, None]
    b64 = np.asarray(b_in, dtype=np.float64)
    c64 = np.asarray(c_out, dtype=np.float64)
    d64 = np.asarray(d_skip, dtype=np.float64)[:, None]
    dt64 = np.asarray(dt, dtype=np.float64)[:, None, None]

    s_new = a64 * s + dt64 * np.einsum("hp,hn->hpn", x64, b64)
    y = np.einsum("hpn,hn->hp", s_new, c64) + d64 * x64
    return s_new, y


def spin8_kv_quantize(kv: np.ndarray, *, block_size: int = 32) -> tuple[np.ndarray, np.ndarray]:
    """Spin8 rotated 8-bit KV cache quantization (Hadamard rotation + symmetric int8)."""
    rot = rco_rotate_rows(np.asarray(kv, dtype=np.float64), block_size=block_size)
    amax = np.max(np.abs(rot), axis=-1, keepdims=True)
    scale = np.where(amax > 0.0, amax / 127.0, 1.0).astype(np.float32)
    q = np.clip(np.round(rot / scale.astype(np.float64)), -127, 127).astype(np.int8)
    return q, scale


def spin8_kv_dequantize(q: np.ndarray, scale: np.ndarray, *, block_size: int = 32) -> np.ndarray:
    """Inverse Spin8 KV cache reconstruction in float64."""
    rot = q.astype(np.float64) * scale.astype(np.float64)
    return rco_unrotate_rows(rot, block_size=block_size)


def sinkhorn_knopp(log_matrix: np.ndarray, *, iters: int = 20) -> np.ndarray:
    """Project a square matrix onto the Birkhoff polytope (doubly stochastic) for mHC."""
    m = np.exp(np.asarray(log_matrix, dtype=np.float64) - np.max(log_matrix))
    for _ in range(iters):
        m = m / np.sum(m, axis=-1, keepdims=True)
        m = m / np.sum(m, axis=-2, keepdims=True)
    return m


def mhc_mix_ref(
    streams: np.ndarray,        # [S, H] multi-stream residual state
    h_res_logits: np.ndarray,   # [S, S]
    h_pre_logits: np.ndarray,   # [S]
    h_post_logits: np.ndarray,  # [S]
    layer_fn: Callable[[np.ndarray], np.ndarray],
) -> np.ndarray:
    """Manifold-Constrained Hyper-Connections (mHC) golden reference (DeepSeek-V4.1)."""
    x = np.asarray(streams, dtype=np.float64)
    m_res = sinkhorn_knopp(h_res_logits)
    w_pre = sigmoid(h_pre_logits)
    w_post = 2.0 * sigmoid(h_post_logits)
    layer_in = np.einsum("s,sh->h", w_pre, x)
    delta = np.asarray(layer_fn(layer_in), dtype=np.float64)
    return (m_res @ x) + np.outer(w_post, delta)


def sigmoid_moe_ref(
    x: np.ndarray,                                # [H]
    router_weight: np.ndarray,                    # [E, H]
    expert_fns: list[Callable[[np.ndarray], np.ndarray]],
    *,
    top_k: int = 2,
    router_bias: np.ndarray | None = None,
    shared_expert_fn: Callable[[np.ndarray], np.ndarray] | None = None,
    routed_scaling_factor: float = 1.0,
) -> tuple[np.ndarray, list[int], np.ndarray]:
    """Sigmoid-routed top-k MoE + optional shared expert (DeepSeek-V4.1 / GLM-5.4 / Glimmer)."""
    x64 = np.asarray(x, dtype=np.float64)
    scores = sigmoid(np.asarray(router_weight, dtype=np.float64) @ x64)
    sel_scores = scores + np.asarray(router_bias, dtype=np.float64) if router_bias is not None else scores
    top_idx = sorted(range(len(expert_fns)), key=lambda i: (-float(sel_scores[i]), i))[:top_k]
    raw_w = np.array([scores[i] for i in top_idx], dtype=np.float64)
    norm_w = (raw_w / max(float(np.sum(raw_w)), 1e-12)) * float(routed_scaling_factor)

    out = np.zeros_like(x64)
    for idx, w in zip(top_idx, norm_w):
        out += w * np.asarray(expert_fns[idx](x64), dtype=np.float64)
    if shared_expert_fn is not None:
        out += np.asarray(shared_expert_fn(x64), dtype=np.float64)
    return out, top_idx, norm_w


def pq2_quantize(w: np.ndarray, centroids: np.ndarray) -> np.ndarray:
    """2-bit Product Quantization (Inkling-2-Mini): map sub-vectors to nearest of 4 centroids.

    w:         [..., M * sub_dim]
    centroids: [M, 4, sub_dim]
    returns:   codes [..., M] uint8 in {0, 1, 2, 3}
    """
    arr = np.asarray(w, dtype=np.float64)
    c = np.asarray(centroids, dtype=np.float64)
    m, k, sub_dim = c.shape
    if k != 4 or arr.shape[-1] != m * sub_dim:
        raise ValueError(f"Expected 4 centroids and last dim {m * sub_dim}, got {c.shape} / {arr.shape}")
    reshaped = arr.reshape(*arr.shape[:-1], m, sub_dim)
    # Squared L2 distance: [..., M, 4]
    diff = reshaped[..., :, None, :] - c
    dist2 = np.sum(diff * diff, axis=-1)
    return np.argmin(dist2, axis=-1).astype(np.uint8)


def pq2_dequantize(codes: np.ndarray, centroids: np.ndarray) -> np.ndarray:
    """Reconstruct PQ2 quantized tensor from 2-bit codes and codebook centroids."""
    idx = np.asarray(codes, dtype=np.int64)
    c = np.asarray(centroids, dtype=np.float64)
    m, _, sub_dim = c.shape
    out = np.take_along_axis(
        np.broadcast_to(c, (*idx.shape[:-1], m, 4, sub_dim)),
        idx[..., :, None, None],
        axis=-2,
    ).squeeze(-2)
    return out.reshape(*idx.shape[:-1], m * sub_dim)


def universal_block_forward(
    x: np.ndarray,
    *,
    pre_mixer_norm_w: np.ndarray,
    mixer_fn: Callable[[np.ndarray], np.ndarray],
    ffn_norm_w: np.ndarray,
    ffn_fn: Callable[[np.ndarray], np.ndarray],
    post_attn_norm_w: np.ndarray | None = None,
    post_ffn_norm_w: np.ndarray | None = None,
    parallel_residual: bool = False,
    eps: float = 1e-6,
) -> dict[str, np.ndarray]:
    """Four-Layer Orthogonal Block Oracle (Layer 2 contract in ``ORACLE_LAYERS.md``).

    Returns stage dumps ``{'mixer_out', 'post_mixer', 'ffn_out', 'output'}`` so engine
    implementations can diff ``L%02d_mixer.f32`` and ``L%02d_ffn.f32`` stage-by-stage.
    """
    x64 = np.asarray(x, dtype=np.float64)
    m_in = rms_norm(x64, pre_mixer_norm_w, eps=eps)
    mixer_delta = np.asarray(mixer_fn(m_in), dtype=np.float64)

    if parallel_residual:
        f_in = rms_norm(x64, ffn_norm_w, eps=eps)
        ffn_delta = np.asarray(ffn_fn(f_in), dtype=np.float64)
        if post_attn_norm_w is not None:
            mixer_delta = rms_norm(mixer_delta, post_attn_norm_w, eps=eps)
        if post_ffn_norm_w is not None:
            ffn_delta = rms_norm(ffn_delta, post_ffn_norm_w, eps=eps)
        post_mixer = x64 + mixer_delta
        out = post_mixer + ffn_delta
    else:
        # Residual add BEFORE post-attn norm (Layer 2 contract)
        post_mixer = x64 + mixer_delta
        f_base = rms_norm(post_mixer, post_attn_norm_w, eps=eps) if post_attn_norm_w is not None else post_mixer
        f_in = rms_norm(f_base, ffn_norm_w, eps=eps)
        ffn_delta = np.asarray(ffn_fn(f_in), dtype=np.float64)
        if post_ffn_norm_w is not None:
            ffn_delta = rms_norm(ffn_delta, post_ffn_norm_w, eps=eps)
        out = post_mixer + ffn_delta

    return {
        "mixer_out": mixer_delta,
        "post_mixer": post_mixer,
        "ffn_out": ffn_delta,
        "output": out,
    }
