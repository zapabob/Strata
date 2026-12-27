"""DSV4.1 BF16 / Q8_0 n-gram (Engram) conversion bridge for Glimmer, GLM-5.4, and Qwen4.

Connects the existing ``tools/ds4_to_qwen4_engram/`` conversion circuit
(BF16 ridge / Q8_0 VRAM gather-dequant / GGUF-Safetensors adapter) to the
CLI (``strata launch``) and Desktop GUI (``app/host``) for:
  - Muse-Glimmer 1.5 30B (``glimmer`` / ``muse-glimmer``)
  - GLM-5.4 (``glm54`` / ``glm-loop``)
  - Qwen4-35B-A3B (``qwen4`` / ``q4_lite`` / ``qwen4exp_q4_lite``)
"""
from __future__ import annotations

import os
from pathlib import Path
from typing import Any

ENGRAM_DTYPES = ("off", "bf16", "q8")
UNSLOTH_ENGRAM_Q8_FILENAME = "DeepSeek-V4.1-Flash-1214-engram-Q8_0.gguf_file"
UNSLOTH_ENGRAM_Q8_URL = (
    "https://huggingface.co/unsloth/DeepSeek-V4.1-Flash-1214-GGUF/resolve/main/"
    "engram/DeepSeek-V4.1-Flash-1214-engram-Q8_0.gguf_file"
)
# Exact verified GGUF v3 offsets inside DeepSeek-V4.1-Flash-1214-engram-Q8_0.gguf_file
# (per_layer_token_embd.weight, dims=(256, 768022850), Q8_0 272B/row, total 208,902,215,392B):
UNSLOTH_ENGRAM_Q8_L1_OFFSET = 192
UNSLOTH_ENGRAM_Q8_L14_OFFSET = 104_449_677_888
SUPPORTED_FAMILIES = frozenset({
    "glimmer", "muse-glimmer", "muse_glimmer", "meta-glimmer", "meta_glimmer",
    "glm54", "glm-loop", "glm_loop",
    "qwen4", "q4_lite", "qwen4exp", "qwen4exp_q4_lite",
})


def normalize_engram_dtype(value: Any) -> str:
    raw = str(value or "off").strip().lower()
    if raw in ("bf16", "bf16 (dsv4.1)", "bfloat16"):
        return "bf16"
    if raw in ("q8", "q8_0", "q8_0 (dsv4.1)", "int8"):
        return "q8"
    return "off"


def supports_engram_bridge(family_or_arch: str | None) -> bool:
    if not family_or_arch:
        return False
    return str(family_or_arch).strip().lower() in SUPPORTED_FAMILIES


def discover_unsloth_engram_q8(search_dirs: list[str | Path] | None = None) -> str:
    """Locate DeepSeek-V4.1-Flash-1214-engram-Q8_0.gguf_file on disk if present."""
    candidates: list[Path] = []
    if search_dirs:
        candidates.extend(Path(d) for d in search_dirs if d)
    for env_key in ("STRATA_MODELS_DIR", "STRATA_HOME"):
        val = os.environ.get(env_key)
        if val:
            candidates.append(Path(val))
    for d in candidates:
        if not d.is_dir():
            continue
        for rel in (
            UNSLOTH_ENGRAM_Q8_FILENAME,
            f"engram/{UNSLOTH_ENGRAM_Q8_FILENAME}",
            "DeepSeek-V4.1-Flash-1214-Engram-Q8_0.gguf",
        ):
            hit = d / rel
            if hit.is_file():
                return str(hit)
    return ""


def engram_bridge_args(cfg: dict[str, Any], *, family: str | None = None) -> list[str]:
    """Build CLI arguments wiring the DSV4.1 BF16/Q8 n-gram bridge for Glimmer, GLM-5.4, or Qwen4."""
    fam = family or cfg.get("family") or cfg.get("arch") or ""
    if fam and not supports_engram_bridge(fam):
        return []

    dtype = normalize_engram_dtype(
        cfg.get("dsv41_engram_dtype") or os.environ.get("STRATA_DSV41_ENGRAM_DTYPE")
    )
    corr = (
        cfg.get("dsv41_engram_corr")
        or cfg.get("glimmer_engram_corr")
        or os.environ.get("STRATA_MUSE_ENGRAM_CORR_FILE")
        or ""
    )
    shard3 = (
        cfg.get("dsv41_shard3")
        or cfg.get("glimmer_dsv41_shard3")
        or cfg.get("dsv41_engram")
        or os.environ.get("STRATA_MUSE_DSV41_SHARD3")
        or os.environ.get("STRATA_DSV41_ENGRAM_Q8")
        or ""
    )
    corr = str(corr).strip()
    shard3 = str(shard3).strip()
    if not shard3 and dtype == "q8":
        search_dirs: list[str | Path] = []
        model_path = cfg.get("model") or cfg.get("own_gguf_dir")
        if model_path:
            mp = Path(str(model_path))
            search_dirs.append(mp if mp.is_dir() else mp.parent)
        shard3 = discover_unsloth_engram_q8(search_dirs)

    existing = [str(a) for a in (cfg.get("args") or [])]
    out: list[str] = []

    if dtype != "off" and "--engram-dtype" not in existing:
        out.extend(["--engram-dtype", dtype])
    if corr and "--engram-corr" not in existing:
        out.extend(["--engram-corr", corr])
    if shard3 and "--dsv41-shard3" not in existing:
        out.extend(["--dsv41-shard3", shard3])
    # GLM-5.4 & Qwen4 also accept --ngram-table when a converted table or .gguf_file path is supplied
    low_fam = str(fam).strip().lower()
    if low_fam in ("glm54", "glm-loop", "glm_loop", "qwen4", "q4_lite", "qwen4exp", "qwen4exp_q4_lite"):
        ngram_src = corr or shard3
        if ngram_src and "--ngram-table" not in existing and Path(ngram_src).suffix.lower() in (".gguf", ".gguf_file", ".bin", ".ngram", ".safetensors"):
            out.extend(["--ngram-table", ngram_src])
    return out
