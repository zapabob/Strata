"""Multi-Token Prediction (MTP) Oracle Reference Implementation.

Cleanroom FP64/FP32 reference for sequential MTP heads used by:
- DeepSeek-V4.1-Flash-1214 (``dsv41``)
- NemoChonk-Nano-95B-A7B (``nemochonk``)
- Qwen4-35B-A3B (``q4_lite``)
- GLM-5.4 (``glm-loop``)
- Ling-3.2-Air (``ling32``)

Contract for MTP depth k = 1..D:
  1. Normalize previous hidden state ``h_{k-1}`` and next-token embedding ``e_{i+k}``
     with independent RMSNorm weights.
  2. Concatenate ``[RMSNorm(h_{k-1}); RMSNorm(e_{i+k})]`` -> project via ``W_proj``
     from ``2H -> H``.
  3. Run the MTP transformer block ``block_fn(x)`` -> ``h_k``.
  4. Project ``RMSNorm(h_k) @ W_lm_head^T`` to obtain draft logits for token ``i+k+1``.
  5. Verify draft chain losslessly via greedy or residual rejection sampling.
"""
from __future__ import annotations

from dataclasses import dataclass
from typing import Callable

import numpy as np

from .dflash2 import DraftVerifyResult, rms_norm, verify_draft_block_greedy, verify_draft_block_stochastic


@dataclass(frozen=True)
class MtpLayerWeights:
    h_norm: np.ndarray        # [H]
    e_norm: np.ndarray        # [H]
    proj: np.ndarray          # [H, 2*H]
    out_norm: np.ndarray      # [H]


def mtp_step_forward(
    h_prev: np.ndarray,
    next_token_embed: np.ndarray,
    weights: MtpLayerWeights,
    lm_head: np.ndarray,
    *,
    block_fn: Callable[[np.ndarray], np.ndarray] | None = None,
    eps: float = 1e-6,
) -> tuple[np.ndarray, np.ndarray]:
    """Single MTP depth step: returns ``(h_k, logits_k)`` in float64."""
    h_n = rms_norm(h_prev, weights.h_norm, eps=eps)
    e_n = rms_norm(next_token_embed, weights.e_norm, eps=eps)
    cat = np.concatenate([h_n, e_n], axis=-1)
    fused = cat @ np.asarray(weights.proj, dtype=np.float64).T
    h_k = block_fn(fused) if block_fn is not None else fused
    h_out = rms_norm(h_k, weights.out_norm, eps=eps)
    logits = h_out @ np.asarray(lm_head, dtype=np.float64).T
    return h_k, logits


def mtp_draft_chain_greedy(
    h_main: np.ndarray,
    first_token: int,
    embed_table: np.ndarray,
    lm_head: np.ndarray,
    mtp_layers: list[MtpLayerWeights],
    *,
    block_fn: Callable[[np.ndarray], np.ndarray] | None = None,
    eps: float = 1e-6,
) -> tuple[list[int], np.ndarray]:
    """Roll out a greedy MTP draft chain of length ``len(mtp_layers)``."""
    h = np.asarray(h_main, dtype=np.float64)
    tok = int(first_token)
    draft_tokens: list[int] = []
    draft_logits: list[np.ndarray] = []
    emb = np.asarray(embed_table, dtype=np.float64)

    for layer in mtp_layers:
        h, logits = mtp_step_forward(h, emb[tok], layer, lm_head, block_fn=block_fn, eps=eps)
        tok = int(np.argmax(logits))
        draft_tokens.append(tok)
        draft_logits.append(logits)

    return draft_tokens, np.stack(draft_logits, axis=0)


def verify_mtp_chain(
    draft_tokens: list[int],
    target_logits: np.ndarray,
    *,
    draft_logits: np.ndarray | None = None,
    rng: np.random.Generator | None = None,
) -> DraftVerifyResult:
    """Verify an MTP draft chain losslessly (greedy if ``rng is None``, else stochastic)."""
    if rng is None:
        return verify_draft_block_greedy(draft_tokens, target_logits)
    if draft_logits is None:
        raise ValueError("draft_logits is required for stochastic MTP verification")
    return verify_draft_block_stochastic(draft_tokens, draft_logits, target_logits, rng)
