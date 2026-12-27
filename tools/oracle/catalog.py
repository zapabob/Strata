"""Unified Upstream + Hakua Custom Model Catalog & HF Hub / GGUF Contract Inspector.

This module is the single machine-readable reference for engine implementers
targeting any model in:
  1. Upstream Strata (Niko1221/Strata v0.2.42) catalog
  2. Hakua custom catalog (GLM-5.4 / glm-loop, Qwen3.8 Dense Spin8, Ergo, CHiPS, Universal)
  3. Arbitrary Hugging Face Hub repositories (via ``config.json`` or GGUF header inspection)

Every entry names the exact HF Hub repositories, artifact formats, quantization
schemes (GSQ-RCO, CHiPS UD-IQ4_XS, IQ1_S/M, Q4_K, MXFP4, PQ2, Spin8), engine
component/shape ID, and the set of algorithmic oracle contracts required.
"""
from __future__ import annotations

import json
import re
import struct
from dataclasses import asdict, dataclass, field
from pathlib import Path
from typing import Any, BinaryIO, Literal

CatalogSource = Literal["upstream", "hakua-custom"]


@dataclass(frozen=True)
class CatalogEntry:
    """Authoritative reference contract for one model family / catalog entry."""

    id: str
    name: str
    source: CatalogSource
    family: str
    arch: str
    shape: str | None
    engine_component: str
    hf_repos: tuple[str, ...]
    artifact_formats: tuple[str, ...]
    quant_schemes: tuple[str, ...]
    features: tuple[str, ...]
    gguf_architectures: tuple[str, ...] = ()
    hf_model_types: tuple[str, ...] = ()
    context_limit: int = 131072
    vision_supported: bool = False
    drafter_type: str | None = None
    notes: str = ""

    def to_dict(self) -> dict[str, Any]:
        return asdict(self)


# ---------------------------------------------------------------------------
# Authoritative Upstream (v0.2.42) + Hakua Custom Catalog
# ---------------------------------------------------------------------------

CATALOG: tuple[CatalogEntry, ...] = (
    # --- Upstream Strata v0.2.42 Catalog ---
    CatalogEntry(
        id="qwen3.8-flash-next",
        name="Qwen3.8-Flash-Next",
        source="upstream",
        family="qwen4exp",
        arch="qwen35moe",
        shape=None,
        engine_component="strata-engine",
        hf_repos=(
            "ISTA-DASLab/Qwen3.8-Flash-Next-GSQ-RCO-GGUF",
            "unsloth/Qwen3.8-Flash-Next-GGUF",
        ),
        artifact_formats=("gguf", "dflash2-pack"),
        quant_schemes=("GSQ-RCO", "IQ4_XS", "Q4_K_M", "Q2_K"),
        features=("gsq_rco", "dflash2", "fa4", "qsa", "vision"),
        gguf_architectures=("qwen3moe", "qwen35moe", "qwen4exp"),
        hf_model_types=("qwen3_moe", "qwen3_5_moe"),
        context_limit=262144,
        vision_supported=True,
        drafter_type="dflash2",
        notes="Primary flash_next geometry; supports DFlash-2 (bf16sel / selq4) and Vision.",
    ),
    CatalogEntry(
        id="qwen4-35b-a3b",
        name="Qwen4-35B-A3B",
        source="upstream",
        family="qwen4exp_q4_lite",
        arch="qwen4_lite",
        shape="q4_lite",
        engine_component="strata-q4-lite",
        hf_repos=(
            "ISTA-DASLab/Qwen4-35B-A3B-GSQ-RCO-GGUF",
            "unsloth/Qwen4-35B-A3B-GGUF",
        ),
        artifact_formats=("gguf", "strata-pack", "dflash2-pack"),
        quant_schemes=("GSQ-RCO", "IQ4_XS", "Q4_K_XL", "Q6_K_XL"),
        features=("gsq_rco", "dflash2", "mtp", "fa4", "ngram", "vision"),
        gguf_architectures=("qwen4", "qwen4moe", "qwen4_lite"),
        hf_model_types=("qwen4_moe",),
        context_limit=262144,
        vision_supported=True,
        drafter_type="dflash2",
        notes="Dedicated q4_lite shape; recommendation priority ISTA-DASLab -> Unsloth -> Gyro.",
    ),
    CatalogEntry(
        id="qwen3.6-35b-a3b",
        name="Qwen3.6-35B-A3B / Ornith-1.5",
        source="upstream",
        family="qwen35moe",
        arch="qwen35moe",
        shape=None,
        engine_component="strata-engine",
        hf_repos=(
            "unsloth/Qwen3.6-35B-A3B-GGUF",
            "ISTA-DASLab/Ornith-1.5-GGUF",
        ),
        artifact_formats=("gguf",),
        quant_schemes=("IQ4_XS", "Q4_K_M", "Q5_K_M", "Q6_K"),
        features=("fa4", "vision"),
        gguf_architectures=("qwen3moe", "qwen35moe"),
        hf_model_types=("qwen3_moe",),
        context_limit=131072,
        vision_supported=True,
        drafter_type=None,
        notes="MoE with GDN/linear hybrid attention support.",
    ),
    CatalogEntry(
        id="nemochonk-nano-95b-a7b",
        name="NemoChonk-Nano-95B-A7B",
        source="upstream",
        family="nemochonk",
        arch="nemochonk",
        shape="nemochonk",
        engine_component="strata-nemochonk",
        hf_repos=(
            "ISTA-DASLab/NemoChonk-Nano-95B-A7B-GSQ-RCO-GGUF",
        ),
        artifact_formats=("gguf", "gguf-sharded", "strata-pack"),
        quant_schemes=("GSQ-RCO", "IQ1_S", "IQ1_M", "IQ2_XXS", "IQ3_S", "IQ4_XS"),
        features=("gsq_rco", "mtp", "fa4", "vision"),
        gguf_architectures=("nemochonk", "mistral_moe"),
        hf_model_types=("nemochonk", "mistral3"),
        context_limit=262144,
        vision_supported=True,
        drafter_type="mtp",
        notes="Ships 5 official ISTA-DASLab GSQ-RCO GGUFs + cleanroom IQ1_S (type 19) + NCX .strata v3.1.",
    ),
    CatalogEntry(
        id="muse-glimmer-1.5-30b",
        name="Muse-Glimmer 1.5 30B",
        source="upstream",
        family="glimmer",
        arch="muse-glimmer",
        shape="glimmer",
        engine_component="strata-glimmer",
        hf_repos=(
            "ISTA-DASLab/Muse-Glimmer-1.5-30B-GSQ-RCO-GGUF",
            "Kujirachan/Muse-Glimmer-1.5-30B-CHiPS-Abliterated-GGUF",
        ),
        artifact_formats=("gguf", "dflash2-pack"),
        quant_schemes=("GSQ-RCO", "CHiPS-UD-IQ4_XS", "IQ4_XS", "Q4_K_M", "Q8_0"),
        features=("gsq_rco", "chips", "dflash2", "fa4", "vision"),
        gguf_architectures=("muse-glimmer", "glimmer"),
        hf_model_types=("muse_glimmer", "glimmer"),
        context_limit=1048576,
        vision_supported=True,
        drafter_type="dflash2",
        notes="Includes Kujirachan CHiPS-Abliterated UD-IQ4_XS (14.60 GiB); shares DFlash-2 & Vision; up to 1M context.",
    ),
    CatalogEntry(
        id="deepseek-v4.1-flash-1214",
        name="DeepSeek-V4.1-Flash-1214",
        source="upstream",
        family="dsv41",
        arch="deepseek41",
        shape="dsv41",
        engine_component="strata-dsv41",
        hf_repos=(
            "ISTA-DASLab/DeepSeek-V4.1-Flash-1214-GSQ-RCO-GGUF",
        ),
        artifact_formats=("gguf-sharded", "gguf"),
        quant_schemes=("GSQ-RCO", "IQ1_S", "IQ1_M", "IQ2_XXS", "IQ4_NL", "MXFP4", "Q4_K", "Q8_0"),
        features=("gsq_rco", "dsa", "mla", "mtp", "fa4", "mhc", "engram", "vision"),
        gguf_architectures=("deepseek2", "deepseek41", "dsv41"),
        hf_model_types=("deepseek_v3", "deepseek_v4"),
        context_limit=262144,
        vision_supported=True,
        drafter_type="mtp",
        notes="Official 5-shard GSQ-RCO builds; absorbed MLA + DSA lightning indexer + Hakua mHC/Light-Cone + Engram.",
    ),
    CatalogEntry(
        id="hy4-flash",
        name="Tencent Hy4-Flash",
        source="upstream",
        family="hy4",
        arch="hy_v4_flash",
        shape="hy4",
        engine_component="strata-hy4",
        hf_repos=(
            "tencent/Hy4-Flash-GGUF",
        ),
        artifact_formats=("gguf", "strata-pack"),
        quant_schemes=("Q4_K_M", "IQ4_XS", "Q8_0"),
        features=("fa4", "qsa", "vision"),
        gguf_architectures=("hy4", "hy_v4_flash", "hunyuan"),
        hf_model_types=("hunyuan_v4", "hy4"),
        context_limit=262144,
        vision_supported=True,
        drafter_type=None,
        notes="Supports both GGUF (hy_v4_flash) and .strata pack (hy4) paths.",
    ),
    CatalogEntry(
        id="inkling-2-mini",
        name="Inkling 2 Mini",
        source="upstream",
        family="inkling2",
        arch="inkling2",
        shape="inkling2",
        engine_component="strata-inkling",
        hf_repos=(
            "thinking-machines/Inkling-2-Mini-strata",
        ),
        artifact_formats=("strata-pack", "gguf"),
        quant_schemes=("PQ2", "Q4_0", "Q8_0"),
        features=("loop", "fa4", "vision"),
        gguf_architectures=("inkling2",),
        hf_model_types=("inkling2",),
        context_limit=131072,
        vision_supported=True,
        drafter_type=None,
        notes="Looped MoE (.strata v1.1) with PQ2 quantization, Vision, and loop-entropy early-exit guard.",
    ),
    CatalogEntry(
        id="ling-3.2-air",
        name="Ling-3.2-Air",
        source="upstream",
        family="ling32",
        arch="ling32",
        shape="ling32",
        engine_component="strata-ling32",
        hf_repos=(
            "inclusionAI/Ling-3.2-Air",
        ),
        artifact_formats=("strata-pack", "gguf"),
        quant_schemes=("Q4_0", "IQ4_XS", "Q8_0"),
        features=("mtp", "fa4"),
        gguf_architectures=("ling32", "bailingmoe"),
        hf_model_types=("bailing_moe", "ling32"),
        context_limit=131072,
        vision_supported=False,
        drafter_type="mtp",
        notes="inclusionAI Ling-3.2-Air (.strata v1.1, Mode A).",
    ),
    # --- Hakua Custom Catalog ---
    CatalogEntry(
        id="glm-5.4-loop",
        name="GLM-5.4 (glm-loop)",
        source="hakua-custom",
        family="glm54",
        arch="glm-loop",
        shape=None,
        engine_component="strata-engine",
        hf_repos=(
            "AtomicChat/GLM-5.4-Uncensored-GSQ-RCO-GGUF",
        ),
        artifact_formats=("gguf-sharded", "gguf", "safetensors"),
        quant_schemes=("GSQ-RCO", "IQ1_M", "IQ2_XXS", "IQ4_XS", "Q4_K_M"),
        features=("gsq_rco", "dsa", "mla", "loop", "mtp", "dflash2", "fa4", "ngram"),
        gguf_architectures=("glm-loop", "glm54", "glm4_moe"),
        hf_model_types=("glm_loop", "glm5", "glm4_moe"),
        context_limit=262144,
        vision_supported=False,
        drafter_type="julietta",
        notes="Hakua dedicated glm-loop runner on universal core: absorbed MLA, DSA lightning indexer, 2-cycle loop region with gates, sigmoid-MoE + shared expert, optional Julietta draft & n-gram layer.",
    ),
    CatalogEntry(
        id="qwen3.8-dense-spin8",
        name="Qwen3.8 Dense (Spin8 KV)",
        source="hakua-custom",
        family="qwen35",
        arch="qwen38_dense",
        shape="qwen38_dense",
        engine_component="strata-engine",
        hf_repos=(
            "Qwen/Qwen3.8-Dense-GGUF",
        ),
        artifact_formats=("gguf", "safetensors"),
        quant_schemes=("Q4_K_M", "Q8_0", "Spin8"),
        features=("fa4", "spin8", "qsa"),
        gguf_architectures=("qwen3", "qwen35", "qwen38"),
        hf_model_types=("qwen3", "qwen3_8"),
        context_limit=262144,
        vision_supported=False,
        drafter_type=None,
        notes="Hakua dedicated dense Qwen3.8 engine with Spin8 rotated KV cache quantization.",
    ),
    CatalogEntry(
        id="amazon-fmr-ergo",
        name="Amazon-FMR / Ergo",
        source="hakua-custom",
        family="ergo",
        arch="ergo",
        shape=None,
        engine_component="strata-engine",
        hf_repos=(
            "amazon-fmr/Ergo-GGUF",
        ),
        artifact_formats=("gguf",),
        quant_schemes=("IQ4_XS", "Q4_K_M"),
        features=("fa4", "qsa"),
        gguf_architectures=("ergo",),
        hf_model_types=("ergo",),
        context_limit=131072,
        vision_supported=False,
        drafter_type=None,
        notes="Hakua 12 GB VRAM streaming engine for Amazon-FMR/Ergo.",
    ),
    CatalogEntry(
        id="chips-abliterated-series",
        name="CHiPS Abliterated Dynamic-Quant Series",
        source="hakua-custom",
        family="glimmer",
        arch="muse-glimmer",
        shape="glimmer",
        engine_component="strata-glimmer",
        hf_repos=(
            "Kujirachan/Muse-Glimmer-1.5-30B-CHiPS-Abliterated-GGUF",
        ),
        artifact_formats=("gguf", "safetensors"),
        quant_schemes=("CHiPS-UD-IQ4_XS", "GSQ-RCO", "IQ4_XS", "Q6_K", "Q8_0"),
        features=("chips", "gsq_rco", "dflash2", "fa4", "vision"),
        gguf_architectures=("muse-glimmer", "llama", "qwen3", "qwen3moe"),
        hf_model_types=("muse_glimmer", "llama", "qwen3", "qwen3_moe"),
        context_limit=1048576,
        vision_supported=True,
        drafter_type="dflash2",
        notes="CHiPS abliterated + dynamic mixed-precision UD-IQ4_XS tensor plan; reference for abliteration orthogonality & dynamic quant parity.",
    ),
    CatalogEntry(
        id="universal-gguf",
        name="Strata Universal GGUF (Generic HF Hub)",
        source="hakua-custom",
        family="universal",
        arch="universal",
        shape=None,
        engine_component="strata-engine",
        hf_repos=(),
        artifact_formats=("gguf", "gguf-sharded", "safetensors"),
        quant_schemes=(
            "F32", "F16", "BF16", "Q4_0", "Q4_1", "Q5_0", "Q5_1", "Q8_0",
            "Q2_K", "Q3_K", "Q4_K", "Q5_K", "Q6_K", "IQ1_S", "IQ1_M",
            "IQ2_XXS", "IQ2_XS", "IQ2_S", "IQ3_XXS", "IQ3_S", "IQ4_NL",
            "IQ4_XS", "MXFP4", "TQ1_0", "TQ2_0", "GSQ-RCO",
        ),
        features=("gsq_rco", "qsa", "dsa", "loop", "fa4", "mtp", "dflash2", "chips"),
        gguf_architectures=("llama", "qwen2", "qwen3", "qwen3moe", "gemma2", "mamba2", "qsa", "glm-loop"),
        hf_model_types=("llama", "qwen2", "qwen3", "qwen3_moe", "gemma2", "mamba2"),
        context_limit=262144,
        vision_supported=False,
        drafter_type=None,
        notes="Four-layer orthogonal oracle (Layer 1 codec, Layer 2 residual/norm, Layer 3 sequence mixer, Layer 4 channel mixer).",
    ),
)

_BY_ID = {entry.id: entry for entry in CATALOG}


def list_catalog(
    *,
    source: CatalogSource | None = None,
    feature: str | None = None,
) -> list[CatalogEntry]:
    """Return catalog entries filtered by source ('upstream'|'hakua-custom') and/or feature."""
    items = list(CATALOG)
    if source is not None:
        items = [e for e in items if e.source == source]
    if feature is not None:
        key = feature.strip().lower()
        items = [e for e in items if key in e.features]
    return items


def lookup_model(identifier: str) -> CatalogEntry | None:
    """Lookup by exact id, family, arch, shape, or substring of name/HF repo."""
    q = identifier.strip().lower()
    if q in _BY_ID:
        return _BY_ID[q]
    for e in CATALOG:
        if q in (e.family.lower(), e.arch.lower(), (e.shape or "").lower()):
            return e
    for e in CATALOG:
        if q in e.name.lower() or any(q in r.lower() for r in e.hf_repos):
            return e
    return None


# ---------------------------------------------------------------------------
# Hugging Face Hub config.json Inspector
# ---------------------------------------------------------------------------

def inspect_hf_config(config: dict[str, Any] | str | Path) -> dict[str, Any]:
    """Classify a Hugging Face Hub ``config.json`` into its Strata/Hakua oracle contract.

    Works completely offline on a dict or local ``config.json`` path. Identifies:
    - Attention contract: FA4 (GQA/MQA/softcap/sliding_window), MLA, DSA, QSA
    - Loop contract: ``glm-loop`` / ``inkling2`` recurrent layer loop parameters
    - Speculative contract: MTP (``num_nextn_predict_layers``) / DFlash-2 (``dflash_config``)
    - Quantization contract: GSQ-RCO / CHiPS / FP8 / MXFP4 hints
    - Best matching catalog entry (upstream or Hakua custom)
    """
    if isinstance(config, (str, Path)):
        cfg = json.loads(Path(config).read_text(encoding="utf-8"))
    else:
        cfg = dict(config)

    model_type = str(cfg.get("model_type", "")).lower()
    archs = [str(a) for a in (cfg.get("architectures") or [])]
    arch_blob = " ".join([model_type, *archs]).lower()

    features: list[str] = ["fa4"]
    contracts: dict[str, Any] = {}

    # MLA / DSA detection
    if any(k in cfg for k in ("kv_lora_rank", "q_lora_rank", "qk_nope_head_dim", "qk_rope_head_dim")):
        features.append("mla")
        contracts["mla"] = {
            "kv_lora_rank": cfg.get("kv_lora_rank"),
            "q_lora_rank": cfg.get("q_lora_rank"),
            "qk_nope_head_dim": cfg.get("qk_nope_head_dim"),
            "qk_rope_head_dim": cfg.get("qk_rope_head_dim"),
            "v_head_dim": cfg.get("v_head_dim"),
        }
    if any(k in cfg for k in ("index_n_heads", "index_head_dim", "index_topk", "dsa_topk")):
        features.append("dsa")
        contracts["dsa"] = {
            "index_n_heads": cfg.get("index_n_heads"),
            "index_head_dim": cfg.get("index_head_dim"),
            "index_topk": cfg.get("index_topk") or cfg.get("dsa_topk"),
        }

    # QSA detection
    if any(k in cfg for k in ("qsa_budget", "sparse_attention_topk", "qsa_block_size")) or "qsa" in arch_blob:
        features.append("qsa")
        contracts["qsa"] = {
            "budget": cfg.get("qsa_budget") or cfg.get("sparse_attention_topk"),
            "block_size": cfg.get("qsa_block_size", 64),
        }

    # Loop detection (glm-loop / inkling2)
    if any(k in cfg for k in ("loop_count", "num_loop_steps", "loop_start_layer", "loop_end_layer")) or "loop" in arch_blob or "inkling" in arch_blob:
        features.append("loop")
        contracts["loop"] = {
            "loop_count": cfg.get("loop_count") or cfg.get("num_loop_steps", 2),
            "loop_start_layer": cfg.get("loop_start_layer"),
            "loop_end_layer": cfg.get("loop_end_layer"),
        }

    # MTP detection
    mtp_layers = cfg.get("num_nextn_predict_layers") or cfg.get("mtp_num_hidden_layers") or 0
    if mtp_layers:
        features.append("mtp")
        contracts["mtp"] = {"num_predict_layers": int(mtp_layers)}

    # DFlash-2 detection
    if "dflash_config" in cfg:
        features.append("dflash2")
        dc = cfg["dflash_config"]
        contracts["dflash2"] = {
            "target_layer_ids": dc.get("target_layer_ids"),
            "selector_top_k": dc.get("selector_top_k"),
            "mask_token_id": dc.get("mask_token_id"),
            "conv_kernel_size": dc.get("conv_kernel_size"),
        }

    # Quantization hints
    qcfg = cfg.get("quantization_config") or {}
    qmethod = str(qcfg.get("quant_method", "")).lower()
    if "gsq" in qmethod or "rco" in qmethod:
        features.append("gsq_rco")
    if "chips" in arch_blob or "abliterated" in arch_blob:
        features.append("chips")

    # FA4 geometry summary
    contracts["fa4"] = {
        "num_attention_heads": cfg.get("num_attention_heads"),
        "num_key_value_heads": cfg.get("num_key_value_heads") or cfg.get("num_attention_heads"),
        "head_dim": cfg.get("head_dim") or (
            cfg["hidden_size"] // cfg["num_attention_heads"]
            if cfg.get("hidden_size") and cfg.get("num_attention_heads") else None
        ),
        "sliding_window": cfg.get("sliding_window"),
        "attn_logit_softcapping": cfg.get("attn_logit_softcapping"),
        "rope_theta": (cfg.get("rope_parameters") or {}).get("rope_theta", cfg.get("rope_theta")),
    }

    # Best catalog match
    matched = None
    for entry in CATALOG:
        if model_type and model_type in entry.hf_model_types:
            matched = entry.id
            break
    if matched is None:
        matched = "universal-gguf"

    return {
        "model_type": model_type or "unknown",
        "architectures": archs,
        "matched_catalog_id": matched,
        "features": sorted(set(features)),
        "contracts": contracts,
    }


# ---------------------------------------------------------------------------
# Pure-Python GGUF Header Inspector (zero external dependencies)
# ---------------------------------------------------------------------------

_GGUF_MAGIC = b"GGUF"
_GGUF_TYPE_FMT = {
    0: "<B",   # UINT8
    1: "<b",   # INT8
    2: "<H",   # UINT16
    3: "<h",   # INT16
    4: "<I",   # UINT32
    5: "<i",   # INT32
    6: "<f",   # FLOAT32
    7: "<?",   # BOOL
    10: "<Q",  # UINT64
    11: "<q",  # INT64
    12: "<d",  # FLOAT64
}

# Standard GGUF tensor type IDs (cleanroom specification table)
GGUF_QTYPE_NAMES: dict[int, str] = {
    0: "F32", 1: "F16", 2: "Q4_0", 3: "Q4_1", 6: "Q5_0", 7: "Q5_1",
    8: "Q8_0", 9: "Q8_1", 10: "Q2_K", 11: "Q3_K", 12: "Q4_K", 13: "Q5_K",
    14: "Q6_K", 15: "Q8_K", 16: "IQ2_XXS", 17: "IQ2_XS", 18: "IQ3_XXS",
    19: "IQ1_S", 20: "IQ4_NL", 21: "IQ3_S", 22: "IQ2_S", 23: "IQ4_XS",
    24: "I8", 25: "I16", 26: "I32", 27: "I64", 28: "F64", 29: "IQ1_M",
    30: "BF16", 34: "TQ1_0", 35: "TQ2_0", 39: "MXFP4", 40: "NVFP4",
}


def _read_gguf_str(fh: BinaryIO) -> str:
    n = struct.unpack("<Q", fh.read(8))[0]
    if n > 16 * 1024 * 1024:
        raise ValueError(f"GGUF string length too large: {n}")
    return fh.read(n).decode("utf-8", errors="replace")


def _read_gguf_val(fh: BinaryIO, vtype: int, *, max_array: int = 16) -> Any:
    if vtype == 8:  # STRING
        return _read_gguf_str(fh)
    if vtype == 9:  # ARRAY
        elem_type, count = struct.unpack("<IQ", fh.read(12))
        if elem_type in _GGUF_TYPE_FMT:
            sz = struct.calcsize(_GGUF_TYPE_FMT[elem_type])
            if count <= max_array:
                return [struct.unpack(_GGUF_TYPE_FMT[elem_type], fh.read(sz))[0] for _ in range(count)]
            fh.seek(sz * count, 1)
            return f"<array[{count}] type={elem_type}>"
        if elem_type == 8:
            if count <= max_array:
                return [_read_gguf_str(fh) for _ in range(count)]
            for _ in range(count):
                n = struct.unpack("<Q", fh.read(8))[0]
                fh.seek(n, 1)
            return f"<str_array[{count}]>"
        raise ValueError(f"Unsupported GGUF array element type: {elem_type}")
    fmt = _GGUF_TYPE_FMT.get(vtype)
    if fmt is None:
        raise ValueError(f"Unsupported GGUF value type: {vtype}")
    return struct.unpack(fmt, fh.read(struct.calcsize(fmt)))[0]


def inspect_gguf_header(source: Path | str | BinaryIO, *, max_tensors: int = 2048) -> dict[str, Any]:
    """Read GGUF v2/v3 metadata & tensor quant distribution without external libraries.

    Detects mixed-quantization (GSQ-RCO / CHiPS UD-IQ4_XS), architecture family,
    and required oracle modules directly from a GGUF file or stream.
    """
    close = False
    if isinstance(source, (str, Path)):
        fh: BinaryIO = Path(source).open("rb")
        close = True
    else:
        fh = source
    try:
        magic = fh.read(4)
        if magic != _GGUF_MAGIC:
            raise ValueError(f"Not a GGUF file (magic={magic!r})")
        version, n_tensors, n_kv = struct.unpack("<IQQ", fh.read(20))
        kv: dict[str, Any] = {}
        for _ in range(n_kv):
            key = _read_gguf_str(fh)
            vtype = struct.unpack("<I", fh.read(4))[0]
            kv[key] = _read_gguf_val(fh, vtype)

        qtype_counts: dict[str, int] = {}
        tensor_sample: list[dict[str, Any]] = []
        for idx in range(min(n_tensors, max_tensors)):
            tname = _read_gguf_str(fh)
            ndims = struct.unpack("<I", fh.read(4))[0]
            dims = list(struct.unpack(f"<{ndims}Q", fh.read(8 * ndims)))
            qtype_id, offset = struct.unpack("<IQ", fh.read(12))
            qname = GGUF_QTYPE_NAMES.get(qtype_id, f"QTYPE_{qtype_id}")
            qtype_counts[qname] = qtype_counts.get(qname, 0) + 1
            if idx < 32:
                tensor_sample.append({"name": tname, "dims": dims, "qtype": qname, "offset": offset})

        arch = str(kv.get("general.architecture", "unknown"))
        name = str(kv.get("general.name", ""))
        mixed_quant = len([k for k in qtype_counts if k not in ("F32", "F16", "BF16")]) > 1
        matched = None
        for entry in CATALOG:
            if arch.lower() in entry.gguf_architectures:
                matched = entry.id
                break
        if matched is None:
            matched = "universal-gguf"

        is_engram_q8 = any(
            t.get("name") == "per_layer_token_embd.weight" and t.get("qtype") == "Q8_0"
            for t in tensor_sample
        )
        has_fp4 = ("MXFP4" in qtype_counts) or ("NVFP4" in qtype_counts)
        engram_bridge_eligible = arch.lower() in (
            "glm-loop", "glm54", "glm4_moe", "muse-glimmer", "glimmer",
            "qwen4exp_q4_lite", "qwen4", "deepseek41", "deepseek2", "hy_v4_flash", "hy4-flash",
        )
        return {
            "gguf_version": version,
            "architecture": arch,
            "name": name,
            "n_tensors": n_tensors,
            "n_kv": n_kv,
            "mixed_quant": mixed_quant,
            "qtype_counts": dict(sorted(qtype_counts.items())),
            "matched_catalog_id": matched,
            "sm86_fp4_compat_needed": has_fp4,
            "engram_bridge_eligible": engram_bridge_eligible,
            "is_engram_q8_standalone": is_engram_q8,
            "engram_q8_offsets": (
                {"l1_byte_offset": 192, "l14_byte_offset": 104449677888, "row_bytes": 272}
                if is_engram_q8
                else None
            ),
            "o1_prefill_engram_plan": (
                {"cache_ways": 4, "row_bytes": 272, "overlap_stage": "layer0_prefill", "h2d_stream": "non_blocking"}
                if (is_engram_q8 or engram_bridge_eligible)
                else None
            ),
            "tensor_sample": tensor_sample,
        }
    finally:
        if close:
            fh.close()
