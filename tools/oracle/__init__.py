"""Hakua / Strata Cleanroom Oracle Reference Suite.

Provides deterministic FP64/FP32 reference implementations and catalog/HF-Hub
contract specifications for every model family and core engine technique in
both upstream Strata (Niko1221/Strata) and Hakua's custom catalog:

- ``catalog``: Unified upstream + Hakua custom catalog + HF Hub / GGUF inspector
- ``gsq_rco``: GSQ-RCO (Grouped Sub-byte Quantization + Row-Column Orthogonalization)
- ``dflash2``: DFlash-2 block-parallel speculative drafting & verification
- ``mtp``: Multi-Token Prediction (MTP) head & lossless speculative verification
- ``qsa``: Quantized Sparse Attention (matching ``qsa_indexer.cuh``)
- ``dsa``: DeepSeek Sparse Attention (Lightning Indexer) + Absorbed MLA
- ``loop``: Looped Transformer (``glm-loop`` & ``inkling2`` entropy-guarded loop)
- ``flash_attention4``: FlashAttention-4 online-softmax tiled exact attention
- ``chips``: CHiPS dynamic-quant (UD-IQ4_XS) & directional orthogonalization
- ``parity``: Golden-36 KLD, Top-1, Top-100 Jaccard, and hidden-stage parity metrics

100% cleanroom: zero external ML framework dependencies (pure Python + NumPy),
zero copied third-party quantization tables or runtime code.
"""
from __future__ import annotations

from .catalog import (
    CATALOG,
    CatalogEntry,
    CatalogSource,
    inspect_gguf_header,
    inspect_hf_config,
    list_catalog,
    lookup_model,
)
from .parity import ParityReport, evaluate_parity_gate, kl_divergence, top1_agreement, topk_jaccard

__all__ = [
    "CATALOG",
    "CatalogEntry",
    "CatalogSource",
    "ParityReport",
    "evaluate_parity_gate",
    "inspect_gguf_header",
    "inspect_hf_config",
    "kl_divergence",
    "list_catalog",
    "lookup_model",
    "top1_agreement",
    "topk_jaccard",
]
