"""GSQ-RCO / GSORSQ (Grouped Sub-byte Quantization + Row-Column Orthogonalization) Oracle.

Cleanroom FP64/FP32 mathematical reference for:
1. Row-Column Orthogonalization (RCO) via normalized Walsh-Hadamard block transforms
   (exact orthogonal transform Q with Q^T Q = I, reducing outlier dynamic range prior
   to sub-byte quantization, and inverse transform on activation/weight reconstruction).
2. Grouped Sub-byte Quantization (GSQ) reference codecs for 1-bit (sign-scale),
   2-bit (4-level symmetric), 4-bit (16-level non-linear/uniform group), and
   8-bit (symmetric Q8_0-style) with exact Layer-1 ``dequant_row`` and ``vec_dot``.
3. GSQ-RCO Mixed-Precision Tensor Policy mapping HF Hub / GGUF tensor roles
   (embeddings, attn, router, shared_expert, routed_expert, lm_head) to bit-widths.

100% cleanroom: pure mathematical definitions, zero copied third-party codebooks.
"""
from __future__ import annotations

from dataclasses import dataclass
import math
import re
from typing import Literal

import numpy as np

QuantScheme = Literal["GSQ1_S", "GSQ2_XXS", "GSQ4_XS", "GSQ8_0"]


def hadamard_matrix(n: int) -> np.ndarray:
    """Normalized Sylvester Walsh-Hadamard orthogonal matrix H of order n (power of 2)."""
    if n < 1 or (n & (n - 1)) != 0:
        raise ValueError(f"Hadamard block size must be a power of 2, got {n}")
    h = np.array([[1.0]], dtype=np.float64)
    while h.shape[0] < n:
        h = np.block([[h, h], [h, -h]])
    return h / math.sqrt(n)


def rco_rotate_rows(x: np.ndarray, block_size: int = 32) -> np.ndarray:
    """Apply blockwise orthogonal RCO rotation along the last dimension: y = x @ H."""
    arr = np.asarray(x, dtype=np.float64)
    if arr.shape[-1] % block_size != 0:
        raise ValueError(f"Last dim {arr.shape[-1]} must be divisible by block_size {block_size}")
    h = hadamard_matrix(block_size)
    orig = arr.shape
    blocks = arr.reshape(-1, block_size)
    return (blocks @ h).reshape(orig)


def rco_unrotate_rows(y: np.ndarray, block_size: int = 32) -> np.ndarray:
    """Inverse blockwise RCO rotation (since H is symmetric orthogonal, H^T = H)."""
    return rco_rotate_rows(y, block_size=block_size)


def rco_rotate_2d(w: np.ndarray, row_block: int = 32, col_block: int = 32) -> np.ndarray:
    """Full Row-Column Orthogonalization: W_rco = H_r @ W @ H_c (exact norm preservation)."""
    arr = np.asarray(w, dtype=np.float64)
    if arr.ndim != 2:
        raise ValueError("rco_rotate_2d expects a 2D weight matrix [out_features, in_features]")
    # Rotate columns (last dim) then rows (first dim)
    tmp = rco_rotate_rows(arr, block_size=col_block)
    return rco_rotate_rows(tmp.T, block_size=row_block).T


def rco_unrotate_2d(w_rco: np.ndarray, row_block: int = 32, col_block: int = 32) -> np.ndarray:
    """Inverse 2D Row-Column Orthogonalization."""
    return rco_rotate_2d(w_rco, row_block=row_block, col_block=col_block)


# Cleanroom symmetric non-linear 4-bit Gaussian-quantile grid (16 levels in [-1, 1])
_GSQ4_GRID = np.array(
    [
        -1.0000, -0.7850, -0.6100, -0.4600, -0.3300, -0.2150, -0.1150, -0.0350,
        +0.0350, +0.1150, +0.2150, +0.3300, +0.4600, +0.6100, +0.7850, +1.0000,
    ],
    dtype=np.float64,
)

# Cleanroom 2-bit symmetric 4-level grid
_GSQ2_GRID = np.array([-1.0, -0.3333333333333333, 0.3333333333333333, 1.0], dtype=np.float64)


@dataclass(frozen=True)
class QuantizedBlock:
    """Quantized grouped representation with optional RCO rotation metadata."""

    scheme: QuantScheme
    group_size: int
    rco_block: int
    shape: tuple[int, ...]
    scales: np.ndarray     # float32 [n_groups]
    codes: np.ndarray      # int8/uint8 [n_groups, group_size]


def quantize_gsq(
    w: np.ndarray,
    scheme: QuantScheme = "GSQ4_XS",
    *,
    group_size: int = 32,
    rco_block: int = 32,
) -> QuantizedBlock:
    """Reference GSQ-RCO quantizer (optional RCO row rotation + grouped sub-byte quant)."""
    arr = np.asarray(w, dtype=np.float64)
    if arr.shape[-1] % group_size != 0:
        raise ValueError(f"Last dim {arr.shape[-1]} must be divisible by group_size {group_size}")
    work = rco_rotate_rows(arr, block_size=rco_block) if rco_block > 0 else arr
    groups = work.reshape(-1, group_size)

    if scheme == "GSQ1_S":
        # 1-bit sign quantization with per-group L1-optimal scale alpha = mean(|x|)
        scales = np.mean(np.abs(groups), axis=1).astype(np.float32)
        codes = np.where(groups >= 0.0, 1, -1).astype(np.int8)
    elif scheme == "GSQ2_XXS":
        amax = np.max(np.abs(groups), axis=1)
        scales = np.where(amax > 0.0, amax, 1.0).astype(np.float32)
        norm = groups / scales[:, None]
        idx = np.argmin(np.abs(norm[:, :, None] - _GSQ2_GRID[None, None, :]), axis=-1)
        codes = idx.astype(np.uint8)
    elif scheme == "GSQ4_XS":
        amax = np.max(np.abs(groups), axis=1)
        scales = np.where(amax > 0.0, amax, 1.0).astype(np.float32)
        norm = groups / scales[:, None]
        idx = np.argmin(np.abs(norm[:, :, None] - _GSQ4_GRID[None, None, :]), axis=-1)
        codes = idx.astype(np.uint8)
    elif scheme == "GSQ8_0":
        amax = np.max(np.abs(groups), axis=1)
        scales = np.where(amax > 0.0, amax / 127.0, 1.0).astype(np.float32)
        codes = np.clip(np.round(groups / scales[:, None]), -127, 127).astype(np.int8)
    else:
        raise ValueError(f"Unknown GSQ scheme: {scheme}")

    return QuantizedBlock(
        scheme=scheme,
        group_size=group_size,
        rco_block=rco_block,
        shape=arr.shape,
        scales=scales,
        codes=codes,
    )


def dequantize_gsq(qb: QuantizedBlock) -> np.ndarray:
    """Layer-1 Golden ``dequant_row`` reference (FP64 reconstruction + inverse RCO)."""
    scales = qb.scales.astype(np.float64)[:, None]
    if qb.scheme == "GSQ1_S":
        rec = qb.codes.astype(np.float64) * scales
    elif qb.scheme == "GSQ2_XXS":
        rec = _GSQ2_GRID[qb.codes] * scales
    elif qb.scheme == "GSQ4_XS":
        rec = _GSQ4_GRID[qb.codes] * scales
    elif qb.scheme == "GSQ8_0":
        rec = qb.codes.astype(np.float64) * scales
    else:
        raise ValueError(f"Unknown GSQ scheme: {qb.scheme}")
    out = rec.reshape(qb.shape)
    return rco_unrotate_rows(out, block_size=qb.rco_block) if qb.rco_block > 0 else out


def gsq_rco_vec_dot(qb: QuantizedBlock, x: np.ndarray) -> np.ndarray:
    """Layer-1 Golden ``vec_dot`` / GEMV: y = W_dequant @ x.

    Notice the key RCO property: because H is orthogonal, ``(W H) @ (x H) == W @ x``.
    An engine can rotate activation ``x`` once by ``H`` and compute the dot product
    directly in the quantized RCO domain without ever unrotating ``W``.
    """
    w_deq = dequantize_gsq(qb)
    x64 = np.asarray(x, dtype=np.float64)
    return w_deq @ x64


def gsq_rco_vec_dot_fused(qb: QuantizedBlock, x: np.ndarray) -> np.ndarray:
    """Fused-domain GEMV oracle: rotates activation ``x`` into RCO domain once and dots directly."""
    scales = qb.scales.astype(np.float64)[:, None]
    if qb.scheme == "GSQ1_S":
        w_rot = (qb.codes.astype(np.float64) * scales).reshape(qb.shape)
    elif qb.scheme == "GSQ2_XXS":
        w_rot = (_GSQ2_GRID[qb.codes] * scales).reshape(qb.shape)
    elif qb.scheme == "GSQ4_XS":
        w_rot = (_GSQ4_GRID[qb.codes] * scales).reshape(qb.shape)
    elif qb.scheme == "GSQ8_0":
        w_rot = (qb.codes.astype(np.float64) * scales).reshape(qb.shape)
    else:
        raise ValueError(f"Unknown GSQ scheme: {qb.scheme}")
    x_rot = rco_rotate_rows(np.asarray(x, dtype=np.float64), block_size=qb.rco_block) if qb.rco_block > 0 else np.asarray(x, dtype=np.float64)
    return w_rot @ x_rot


# ---------------------------------------------------------------------------
# GSQ-RCO Mixed-Precision Tensor Policy (HF Hub GGUF conventions)
# ---------------------------------------------------------------------------

_ROLE_RULES: tuple[tuple[str, str], ...] = (
    (r"(?:token_embd|embed_tokens)", "embedding"),
    (r"(?:output\.weight|lm_head)", "lm_head"),
    (r"(?:ffn_gate_inp|router|gate\.weight)", "router"),
    (r"(?:shexp|shared_expert)", "shared_expert"),
    (r"(?:attn_q|attn_k|attn_v|attn_o|kv_a_proj|kv_b_proj|q_a_proj|q_b_proj|indexer)", "attention"),
    (r"(?:ffn_gate|ffn_up|ffn_down|exps|experts)", "routed_expert"),
    (r"(?:norm|layernorm)", "norm"),
)


def classify_tensor_role(tensor_name: str) -> str:
    """Classify a GGUF or HF Safetensors tensor name into its sensitivity role."""
    low = tensor_name.lower()
    for pat, role in _ROLE_RULES:
        if re.search(pat, low):
            return role
    return "other"


def gsq_rco_tensor_plan(tensor_names: list[str], *, target_tier: str = "IQ1_M") -> dict[str, str]:
    """Reference GSQ-RCO mixed-precision tensor map for HF Hub / GGUF models.

    Sensitive tensors (norms, routers, embeddings, lm_head, shared experts, attention)
    stay at higher precision while bulk routed MoE experts use the sub-byte target tier.
    """
    tier_map = {
        "norm": "F32",
        "router": "F32",
        "embedding": "IQ4_XS",
        "lm_head": "Q6_K",
        "shared_expert": "Q4_K",
        "attention": "Q8_0" if target_tier in ("IQ4_XS", "Q4_K") else "Q4_K",
        "routed_expert": target_tier,
        "other": "Q4_K",
    }
    return {name: tier_map[classify_tensor_role(name)] for name in tensor_names}
