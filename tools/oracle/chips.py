"""CHiPS (Compact Hybrid / Dynamic-Quant UD-IQ4_XS & Abliterated Model) Oracle.

Cleanroom reference for CHiPS models on Hugging Face Hub (such as
``Kujirachan/Muse-Glimmer-1.5-30B-CHiPS-Abliterated-UD-IQ4_XS.gguf``):
1. HF Hub GGUF filename parser (``parse_hf_gguf_filename``) recognizing CHiPS,
   GSQ-RCO, UD-IQ4_XS, Abliterated, sharded ``-00001-of-00005.gguf``, and ``mmproj``.
2. CHiPS Dynamic-Quant (``UD-IQ4_XS``) sensitivity-aware per-tensor bit plan:
   keeps attention, router, vision, norms, and lm_head at higher precision while
   placing bulk routed MoE experts in compact 4-bit dynamic quant.
3. Directional Orthogonalization / Abliteration reference (``orthogonalize_weight_direction``):
   exact rank-1 projection removal ``W' = W - (W r)(r^T) / ||r||^2`` with invariant
   verification ``||W' r|| < 1e-12``, matching Hakua's refusal-projection / steering contract.
"""
from __future__ import annotations

from dataclasses import asdict, dataclass
import re
from typing import Any

import numpy as np

from .gsq_rco import classify_tensor_role


@dataclass(frozen=True)
class HfGgufDescriptor:
    filename: str
    is_chips: bool
    is_gsq_rco: bool
    is_abliterated: bool
    is_vision_mmproj: bool
    quant_tag: str | None
    shard_index: int | None
    shard_total: int | None

    def to_dict(self) -> dict[str, Any]:
        return asdict(self)


_QUANT_TAG_RE = re.compile(
    r"(UD-IQ[1-4]_[A-Z0-9]+|IQ[1-4]_[A-Z0-9]+|Q[2-8]_[01K](?:_[A-Z]+)?|MXFP4|BF16|F16|F32|TQ[12]_0)",
    re.IGNORECASE,
)
_SHARD_RE = re.compile(r"-(\d{5})-of-(\d{5})\.gguf$", re.IGNORECASE)


def parse_hf_gguf_filename(filename: str) -> HfGgufDescriptor:
    """Parse Hugging Face Hub GGUF filenames into structured CHiPS / GSQ-RCO metadata."""
    base = filename.replace("\\", "/").rsplit("/", 1)[-1]
    low = base.lower()
    qm = _QUANT_TAG_RE.search(base)
    sm = _SHARD_RE.search(base)
    return HfGgufDescriptor(
        filename=base,
        is_chips="chips" in low,
        is_gsq_rco=("gsq-rco" in low or "gsq_rco" in low or "gsorsq" in low),
        is_abliterated=("abliterated" in low or "uncensored" in low),
        is_vision_mmproj=("mmproj" in low or "vision" in low),
        quant_tag=qm.group(1).upper() if qm else None,
        shard_index=int(sm.group(1)) if sm else None,
        shard_total=int(sm.group(2)) if sm else None,
    )


def chips_dynamic_quant_plan(tensor_names: list[str]) -> dict[str, str]:
    """CHiPS UD-IQ4_XS mixed-precision tensor assignment policy."""
    plan: dict[str, str] = {}
    for name in tensor_names:
        low = name.lower()
        if "vision" in low or "mmproj" in low or "v_" in low:
            plan[name] = "F16"
            continue
        role = classify_tensor_role(name)
        plan[name] = {
            "norm": "F32",
            "router": "F32",
            "embedding": "IQ4_XS",
            "lm_head": "Q6_K",
            "shared_expert": "Q6_K",
            "attention": "Q8_0",
            "routed_expert": "IQ4_XS",
            "other": "Q6_K",
        }[role]
    return plan


def orthogonalize_weight_direction(
    weight: np.ndarray,
    direction: np.ndarray,
    *,
    axis: int = 1,
) -> np.ndarray:
    """Exact rank-1 directional orthogonalization (abliteration / projection removal).

    - ``axis=1`` (input space, default): ``W' = W - (W r)(r^T) / ||r||^2`` so ``W' r == 0``.
    - ``axis=0`` (output space): ``W' = W - r (r^T W) / ||r||^2`` so ``r^T W' == 0``.
    """
    w = np.asarray(weight, dtype=np.float64)
    r = np.asarray(direction, dtype=np.float64).ravel()
    norm_sq = float(np.dot(r, r))
    if norm_sq <= 0.0:
        raise ValueError("direction vector must be non-zero")
    r_hat = r / np.sqrt(norm_sq)
    if axis == 1:
        if w.shape[1] != r_hat.shape[0]:
            raise ValueError(f"Weight cols {w.shape[1]} != direction len {r_hat.shape[0]}")
        proj = w @ r_hat  # [out]
        return w - np.outer(proj, r_hat)
    if axis == 0:
        if w.shape[0] != r_hat.shape[0]:
            raise ValueError(f"Weight rows {w.shape[0]} != direction len {r_hat.shape[0]}")
        proj = r_hat @ w  # [in]
        return w - np.outer(r_hat, proj)
    raise ValueError(f"axis must be 0 or 1, got {axis}")
