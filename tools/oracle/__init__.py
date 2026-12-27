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
- ``hierarchical_o1_kv_ref``: Strict Total-O(1) Hierarchical KV, FP64 Cody-Waite RoPE, log(m_r) attention, Dual Abstention, Julietta Cayley rebase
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
from .cross_quant import (
    QuantToleranceProfile,
    TokenizerFingerprint,
    assert_same_tokenizer,
    compare_cross_quant_logits,
    diff_gguf_quant_maps,
    estimate_effective_bpw,
    inspect_gguf_for_cross_quant,
    select_quant_tolerance,
    tokenizer_fingerprint_from_hf,
    tokenizer_fingerprint_from_vocab,
)
from .hierarchical_o1_kv_ref import (
    DualAbstentionResult,
    HierarchicalO1KvOracle,
    SBox8SparseColdRing,
    SalienceNeedleVault,
    apply_cody_waite_rope_fp64,
    cayley_rotate_pair_fp64,
    cody_waite_sincos_fp64,
    dual_abstention_recall_fp64,
    fit_strided4_tile_fp64,
    mass_corrected_attention_fp64,
    qbox_kbox_upper_bound_fp64,
    strided4_hyperbolic_attention_fp64,
    strided4_hyperbolic_factors_fp64,
)
from .parity import ParityReport, evaluate_parity_gate, kl_divergence, top1_agreement, topk_jaccard

__all__ = [
    "CATALOG",
    "CatalogEntry",
    "CatalogSource",
    "DualAbstentionResult",
    "HierarchicalO1KvOracle",
    "ParityReport",
    "QuantToleranceProfile",
    "SBox8SparseColdRing",
    "SalienceNeedleVault",
    "TokenizerFingerprint",
    "apply_cody_waite_rope_fp64",
    "assert_same_tokenizer",
    "cayley_rotate_pair_fp64",
    "cody_waite_sincos_fp64",
    "compare_cross_quant_logits",
    "diff_gguf_quant_maps",
    "dual_abstention_recall_fp64",
    "estimate_effective_bpw",
    "evaluate_parity_gate",
    "fit_strided4_tile_fp64",
    "inspect_gguf_for_cross_quant",
    "inspect_gguf_header",
    "inspect_hf_config",
    "kl_divergence",
    "list_catalog",
    "lookup_model",
    "mass_corrected_attention_fp64",
    "qbox_kbox_upper_bound_fp64",
    "select_quant_tolerance",
    "strided4_hyperbolic_attention_fp64",
    "strided4_hyperbolic_factors_fp64",
    "tokenizer_fingerprint_from_hf",
    "tokenizer_fingerprint_from_vocab",
    "top1_agreement",
    "topk_jaccard",
]
