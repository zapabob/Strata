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

from strata_control.hf_files import HF_ORIGIN

ENGRAM_DTYPES = ("off", "bf16", "q8", "hf-q8")
UNSLOTH_ENGRAM_Q8_FILENAME = "DeepSeek-V4.1-Flash-1214-engram-Q8_0.gguf_file"
# Public metadata only. The engine receives the fixed source selector and
# never an arbitrary URL supplied by a profile or the environment.
UNSLOTH_ENGRAM_Q8_URL = (
    f"{HF_ORIGIN}/unsloth/DeepSeek-V4.1-Flash-1214-GGUF/resolve/d84dcdef7b153330554f89c54070152486b12b8f/"
    "engram/DeepSeek-V4.1-Flash-1214-engram-Q8_0.gguf_file"
)
# Exact verified GGUF v3 offsets inside DeepSeek-V4.1-Flash-1214-engram-Q8_0.gguf_file
# (per_layer_token_embd.weight, dims=(256, 768022850), Q8_0 272B/row, total 208,902,215,392B):
UNSLOTH_ENGRAM_Q8_L1_OFFSET = 192
UNSLOTH_ENGRAM_Q8_L14_OFFSET = 104_449_677_888
SUPPORTED_FAMILIES = frozenset({
    "deepseek41", "deepseek4", "deepseek-v4.1-flash", "dsv41",
    "glimmer", "muse-glimmer", "muse_glimmer", "meta-glimmer", "meta_glimmer",
    "glm54", "glm-loop", "glm_loop",
    "qwen4", "q4_lite", "qwen4exp", "qwen4exp_q4_lite",
})


def normalize_engram_dtype(value: Any) -> str:
    raw = str(value or "off").strip().lower()
    if raw == "hf-q8":
        return raw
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
    # The final pass strips stale per-engine arguments and honors explicit Off.
    if cfg.get("dsv41_engram_dtype") == "off" or str(fam).lower() in DS_FAMILIES:
        return []
    if dtype == "hf-q8" and not cfg.get("dsv41_engram_dtype"):
        return []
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
    mapping = str(cfg.get("q4d4_map") or "").strip()
    if mapping and "--q4d4-map" not in existing:
        out.extend(["--q4d4-map", mapping])
    if dtype == "hf-q8":
        return out
    if shard3 and "--dsv41-shard3" not in existing:
        out.extend(["--dsv41-shard3", shard3])
    # GLM-5.4 & Qwen4 also accept --ngram-table when a converted table or .gguf_file path is supplied
    low_fam = str(fam).strip().lower()
    if low_fam in ("glm54", "glm-loop", "glm_loop", "qwen4", "q4_lite", "qwen4exp", "qwen4exp_q4_lite"):
        ngram_src = corr or shard3
        if ngram_src and "--ngram-table" not in existing and Path(ngram_src).suffix.lower() in (".gguf", ".gguf_file", ".bin", ".ngram", ".safetensors"):
            out.extend(["--ngram-table", ngram_src])
    return out


# Online traffic requires a dedicated selection, never a path inferred from a
# model name, a legacy local path or an environment default.
HF_Q8_SOURCE = "hf:dsv41-1214-q8"
DS_FAMILIES = frozenset({"deepseek41", "deepseek4", "deepseek-v4.1-flash", "dsv41"})
MUSE_FAMILIES = frozenset({"glimmer", "muse-glimmer", "muse_glimmer", "meta-glimmer", "meta_glimmer"})
BRIDGE_OPTIONS = ("--engram-dtype", "--engram-corr", "--dsv41-shard3", "--q4d4-map")


def _bridge_values(argv, names):
    """Return all unrelated flags intact and reject empty or ambiguous fields."""
    saved, result = {}, []
    i = 0
    while i < len(argv):
        arg = argv[i]
        key, eq, value = str(arg).partition("=")
        if key not in names:
            result.append(arg)
            i += 1
            continue
        if not eq:
            i += 1
            value = str(argv[i]) if i < len(argv) else ""
        if not value or value.startswith("--") or "\x00" in value or key in saved and saved[key] != value:
            raise ValueError(f"Missing or conflicting value for {key}")
        saved[key] = value
        i += 1
    return result, saved


def launch_args(cfg: dict[str, Any], argv: list[str], *, family: str = "") -> list[str]:
    """One final pass for desktop and CLI, after each engine builds its own flags."""
    if cfg.get("_qwen4_split"):
        if cfg.get("dsv41_engram_dtype") == "hf-q8" or cfg.get("q4d4_map"):
            raise ValueError("Q4D4 HF Q8 is unavailable in split mode")
        return argv
    fam = next((str(v).lower() for v in (family, cfg.get("arch"), cfg.get("family"))
                if supports_engram_bridge(v)), "")
    configured = str(cfg.get("dsv41_engram_dtype") or "").strip().lower()
    if not fam:
        if configured not in ("", "off") or cfg.get("q4d4_map"):
            raise ValueError("DSV4.1 Engram is unavailable for this engine")
        return argv
    ds = fam in DS_FAMILIES
    muse = fam in MUSE_FAMILIES
    flags = (*BRIDGE_OPTIONS, "--engram" if ds else "--ngram-table")
    if not configured and not cfg.get("q4d4_map") and not any(
            str(a).split("=", 1)[0] in BRIDGE_OPTIONS or str(a).split("=", 1)[-1] == HF_Q8_SOURCE for a in argv):
        return argv
    base, old = _bridge_values(argv, flags)
    decision = configured or old.get("--engram-dtype", "")
    mode = normalize_engram_dtype(decision)
    if decision and mode == "off" and decision != "off":
        raise ValueError("Invalid DSV4.1 Engram source")
    if not decision:
        mode = "q8"
    if mode == "off":
        if ds and old.get("--engram") not in (None, HF_Q8_SOURCE):
            base += ["--engram", old["--engram"]]
        return base + (["--engram-dtype", "off"] if muse or fam.startswith(("q4", "qwen4")) else [])
    online = mode == "hf-q8"
    if not ds and not muse and (online or cfg.get("q4d4_map") or old.get("--q4d4-map")):
        raise ValueError("This engine needs a local converted PLE table. HF Q8 is available on Muse and DSV4.1.")
    if ds:
        source = HF_Q8_SOURCE if online else (
            cfg.get("dsv41_shard3") or old.get("--dsv41-shard3") or old.get("--engram"))
        if not source or (source == HF_Q8_SOURCE and not online):
            raise ValueError("Select a local DSV4.1 table or opt into hf-q8")
        if online and "--model" not in base:
            raise ValueError("hf-q8 requires a direct DSV4.1 1214 GGUF with Engram metadata")
        return [*base, "--engram", str(source)]
    corr = str(cfg.get("dsv41_engram_corr") or cfg.get("glimmer_engram_corr")
               or old.get("--engram-corr") or "").strip()
    mapping = str(cfg.get("q4d4_map") or old.get("--q4d4-map") or "").strip()
    local = str(cfg.get("dsv41_shard3") or cfg.get("glimmer_dsv41_shard3")
                or old.get("--dsv41-shard3") or old.get("--ngram-table") or "").strip()
    if not online and local == HF_Q8_SOURCE:
        raise ValueError("hf-q8 requires explicit opt-in")
    if online or mapping:
        if not corr or not Path(corr).is_file():
            raise ValueError("Specify an existing model-specific mHC adapter with --engram-corr")
        if mapping and not Path(mapping).is_file():
            raise ValueError("The --q4d4-map file does not exist")
    if muse and mode == "bf16":
        raise ValueError("Muse requires a Q8_0 table and a matching mHC adapter")
    if not muse:
        # A Qwen launcher may not have added its native local-table flags.
        return [*argv, *engram_bridge_args({**cfg, "args": argv}, family=fam)]
    if not online and not local:
        raise ValueError("Select --dsv41-shard3 or choose hf-q8")
    if not corr:
        raise ValueError("Muse requires --engram-corr")
    from strata_control.glimmer_family import check_batch
    check_batch(base, engram=True)
    base.extend(["--engram-dtype", mode, "--engram-corr", corr])
    if not online:
        base.extend(["--dsv41-shard3", local])
    if mapping:
        base.extend(["--q4d4-map", mapping])
    return base


def confirm_loaded(argv, info):
    if "--engram-dtype" in argv:
        pos = argv.index("--engram-dtype")
        dtype = argv[pos+1] if pos+1<len(argv) else ""
        if dtype == "hf-q8" and any(str(info.get(key)) != "1" for key in
                                  ("engram_hf", "engram_corr", "q4d4_ranked")):
            raise ValueError("The selected engine did not confirm HF Q8 and ranked Q4D4. Update the engine.")
        if dtype == "off" and str(info.get("engram_corr")) == "1":
            raise ValueError("Engram stayed active after explicit disable")
        if "--q4d4-map" in argv and str(info.get("engram_corr")) != "1":
            raise ValueError("The engine did not confirm the Q4D4 adapter")
    if HF_Q8_SOURCE in argv and str(info.get("engram_hf")) != "1":
        raise ValueError("The DSV4.1 engine did not confirm the selected HF Q8 source")
