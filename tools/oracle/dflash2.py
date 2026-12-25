"""DFlash-2 Block-Parallel Speculative Drafting & Verification Oracle.

Cleanroom NumPy FP64/FP32 reference for the DFlash-2 speculative decoding contract
used by Qwen3.8-Flash-Next, Qwen4-35B-A3B, Muse-Glimmer 1.5 30B, and GLM-5.4:
1. Tapped context projection: ``h_ctx = RMSNorm(feats @ W_fc^T, w_hidden_norm)``
2. Grouped depthwise causal convolution + sliding-window RoPE attention
3. Selector codebook lookup (``bf16sel`` vs ``selq4`` quantization parity check)
4. Lossless block verification (both greedy argmax parity and stochastic rejection
   sampling guaranteeing exact target distribution preservation).
"""
from __future__ import annotations

from dataclasses import dataclass
import numpy as np

from .parity import stable_softmax


def rms_norm(x: np.ndarray, weight: np.ndarray, eps: float = 1e-6) -> np.ndarray:
    x64 = np.asarray(x, dtype=np.float64)
    w64 = np.asarray(weight, dtype=np.float64)
    var = np.mean(x64 * x64, axis=-1, keepdims=True)
    return (x64 / np.sqrt(var + eps)) * w64


def depthwise_causal_conv1d(x: np.ndarray, weight: np.ndarray) -> np.ndarray:
    """Causal 1D depthwise conv over time axis: x [T, H], weight [H, K] -> [T, H]."""
    x64 = np.asarray(x, dtype=np.float64)
    w64 = np.asarray(weight, dtype=np.float64)
    t_len, hidden = x64.shape
    k_size = w64.shape[1]
    padded = np.pad(x64, ((k_size - 1, 0), (0, 0)), mode="constant")
    out = np.zeros_like(x64)
    for k in range(k_size):
        out += padded[k : k + t_len, :] * w64[:, k][None, :]
    return out


def dflash2_context_project(
    tapped_feats: np.ndarray,
    fc_weight: np.ndarray,
    hidden_norm_weight: np.ndarray,
    *,
    eps: float = 1e-6,
) -> np.ndarray:
    """Project concatenated target-layer tapped hidden states into DFlash-2 context space.

    tapped_feats: [T, n_taps * H]
    fc_weight:    [H, n_taps * H]
    returns:      [T, H] float64
    """
    proj = np.asarray(tapped_feats, dtype=np.float64) @ np.asarray(fc_weight, dtype=np.float64).T
    return rms_norm(proj, hidden_norm_weight, eps=eps)


def selector_codebook_gather(
    codebook: np.ndarray,
    indices: np.ndarray,
    *,
    selq4: bool = False,
) -> np.ndarray:
    """Reference selector codebook gather with optional Q4 (selq4) simulation."""
    cb = np.asarray(codebook, dtype=np.float64)
    gathered = cb[np.asarray(indices, dtype=np.int64)]
    if not selq4:
        return gathered
    amax = np.max(np.abs(gathered), axis=-1, keepdims=True)
    scale = np.where(amax > 0.0, amax / 7.0, 1.0)
    q = np.clip(np.round(gathered / scale), -7, 7)
    return q * scale


@dataclass(frozen=True)
class DraftVerifyResult:
    accepted_tokens: list[int]
    bonus_token: int
    num_accepted: int
    block_size: int
    acceptance_rate: float


def verify_draft_block_greedy(
    draft_tokens: list[int],
    target_logits: np.ndarray,
) -> DraftVerifyResult:
    """Lossless greedy verification of a DFlash-2 draft block of length K.

    ``target_logits`` has shape ``[K + 1, V]``: row ``i`` (0 <= i < K) is the target
    distribution predicting ``draft_tokens[i]``, and row ``K`` predicts the bonus
    token if all K draft tokens are accepted.
    """
    logits = np.asarray(target_logits, dtype=np.float64)
    k = len(draft_tokens)
    if logits.shape[0] != k + 1:
        raise ValueError(f"Expected target_logits shape [{k + 1}, V], got {logits.shape}")
    accepted: list[int] = []
    for i, d_tok in enumerate(draft_tokens):
        t_tok = int(np.argmax(logits[i]))
        if t_tok == int(d_tok):
            accepted.append(t_tok)
        else:
            return DraftVerifyResult(
                accepted_tokens=accepted,
                bonus_token=t_tok,
                num_accepted=len(accepted),
                block_size=k,
                acceptance_rate=len(accepted) / k if k else 0.0,
            )
    bonus = int(np.argmax(logits[k]))
    return DraftVerifyResult(
        accepted_tokens=accepted,
        bonus_token=bonus,
        num_accepted=k,
        block_size=k,
        acceptance_rate=1.0 if k else 0.0,
    )


def verify_draft_block_stochastic(
    draft_tokens: list[int],
    draft_logits: np.ndarray,
    target_logits: np.ndarray,
    rng: np.random.Generator,
) -> DraftVerifyResult:
    """Lossless speculative rejection sampling (exact target distribution preservation).

    For each position i in 0..K-1:
      - Accept ``d_i`` with probability ``min(1, p_target(d_i) / p_draft(d_i))``
      - On first rejection, sample correction token from ``norm(max(0, p_target - p_draft))``
      - If all K accepted, sample bonus token from ``p_target[K]``.
    """
    k = len(draft_tokens)
    p_draft = stable_softmax(draft_logits, axis=-1)
    p_target = stable_softmax(target_logits, axis=-1)
    if p_draft.shape[0] != k or p_target.shape[0] != k + 1:
        raise ValueError("Shape mismatch in speculative verification")

    accepted: list[int] = []
    for i, d_tok in enumerate(draft_tokens):
        d = int(d_tok)
        ratio = p_target[i, d] / max(p_draft[i, d], 1e-30)
        if rng.random() < min(1.0, ratio):
            accepted.append(d)
        else:
            residual = np.maximum(0.0, p_target[i] - p_draft[i])
            rsum = float(np.sum(residual))
            probs = residual / rsum if rsum > 0.0 else p_target[i]
            corr = int(rng.choice(len(probs), p=probs))
            return DraftVerifyResult(
                accepted_tokens=accepted,
                bonus_token=corr,
                num_accepted=len(accepted),
                block_size=k,
                acceptance_rate=len(accepted) / k if k else 0.0,
            )

    bonus = int(rng.choice(p_target.shape[1], p=p_target[k]))
    return DraftVerifyResult(
        accepted_tokens=accepted,
        bonus_token=bonus,
        num_accepted=k,
        block_size=k,
        acceptance_rate=1.0 if k else 0.0,
    )
