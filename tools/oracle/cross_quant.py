"""Cross-Quantization & Mixed-Quantization Tokenizer-Matched Oracle.

Enables any two models or engine runs that share the **same tokenizer** to be
compared as oracle vs candidate — even when their quantization schemes,
bit-widths (e.g. BF16/Q8_0 vs Q4_K_M / CHiPS UD-IQ4_XS / GSQ-RCO IQ1_M / IQ1_S),
or per-tensor mixed-quantization plans differ:

1. ``tokenizer_fingerprint_from_gguf`` / ``tokenizer_fingerprint_from_hf``:
   Computes a canonical SHA-256 fingerprint of the tokenizer vocabulary, order,
   and special token IDs (BOS/EOS/PAD) with zero external dependencies.
2. ``assert_same_tokenizer``:
   Verifies exact tokenizer compatibility before allowing cross-quant comparison.
3. ``estimate_effective_bpw`` & ``select_quant_tolerance``:
   Computes effective bits-per-weight from GGUF tensor metadata (or quant tags)
   and selects quantization-tier-aware parity thresholds (KLD, Top-1, Top-5/100
   Jaccard, perplexity ratio).
4. ``diff_gguf_quant_maps``:
   Reports exact per-tensor quantization differences between two GGUFs sharing
   the same architecture/tokenizer (essential for GSQ-RCO & CHiPS mixed-quant).
5. ``compare_cross_quant_logits``:
   Full cross-quant parity report (KLD, reverse KLD, Top-1, Top-5, Top-100
   Jaccard, perplexity ratio, worst-token KLD, cosine similarity).
"""
from __future__ import annotations

from dataclasses import asdict, dataclass
import hashlib
import json
from pathlib import Path
import struct
from typing import Any, BinaryIO

import numpy as np

from .catalog import GGUF_QTYPE_NAMES, _GGUF_MAGIC, _GGUF_TYPE_FMT, _read_gguf_str
from .parity import hidden_stage_error, kl_divergence, stable_softmax, top1_agreement, topk_jaccard


# Nominal bits-per-weight for standard GGUF quantization types (cleanroom reference table)
QTYPE_NOMINAL_BPW: dict[str, float] = {
    "F32": 32.0, "F64": 64.0, "F16": 16.0, "BF16": 16.0,
    "Q8_0": 8.50, "Q8_1": 9.00, "Q8_K": 8.50,
    "Q6_K": 6.56, "Q5_K": 5.54, "Q5_1": 6.00, "Q5_0": 5.50,
    "Q4_K": 4.50, "Q4_1": 5.00, "Q4_0": 4.50, "IQ4_NL": 4.50, "IQ4_XS": 4.25, "MXFP4": 4.25,
    "Q3_K": 3.44, "IQ3_S": 3.44, "IQ3_XXS": 3.06,
    "Q2_K": 2.63, "IQ2_S": 2.50, "IQ2_XS": 2.31, "IQ2_XXS": 2.06, "TQ2_0": 2.06, "PQ2": 2.15,
    "IQ1_M": 1.75, "IQ1_S": 1.56, "TQ1_0": 1.69,
}


@dataclass(frozen=True)
class TokenizerFingerprint:
    source_kind: str        # "gguf" | "hf_tokenizer_json" | "dict"
    model_type: str         # e.g. "gpt2", "llama", "bpe", "spm"
    vocab_size: int
    bos_token_id: int | None
    eos_token_id: int | None
    vocab_sha256: str       # SHA-256 over ordered token strings (id 0..V-1)

    def to_dict(self) -> dict[str, Any]:
        return asdict(self)


def _hash_vocab(tokens: list[str]) -> str:
    h = hashlib.sha256()
    for idx, tok in enumerate(tokens):
        b = tok.encode("utf-8", errors="surrogatepass")
        h.update(struct.pack("<II", idx, len(b)))
        h.update(b)
    return h.hexdigest()


def tokenizer_fingerprint_from_vocab(
    tokens: list[str],
    *,
    model_type: str = "unknown",
    bos_token_id: int | None = None,
    eos_token_id: int | None = None,
    source_kind: str = "dict",
) -> TokenizerFingerprint:
    """Create a canonical TokenizerFingerprint from an ordered token list."""
    return TokenizerFingerprint(
        source_kind=source_kind,
        model_type=model_type,
        vocab_size=len(tokens),
        bos_token_id=bos_token_id,
        eos_token_id=eos_token_id,
        vocab_sha256=_hash_vocab(tokens),
    )


def tokenizer_fingerprint_from_hf(path: Path | str) -> TokenizerFingerprint:
    """Extract a canonical TokenizerFingerprint from a Hugging Face ``tokenizer.json``."""
    data = json.loads(Path(path).read_text(encoding="utf-8"))
    model = data.get("model") or {}
    vocab_map: dict[str, int] = dict(model.get("vocab") or {})
    for added in data.get("added_tokens") or []:
        if "id" in added and "content" in added:
            vocab_map[str(added["content"])] = int(added["id"])
    if not vocab_map:
        raise ValueError(f"No vocabulary found in {path}")
    max_id = max(vocab_map.values())
    ordered = [""] * (max_id + 1)
    for tok, tid in vocab_map.items():
        if 0 <= tid <= max_id:
            ordered[tid] = tok
    return tokenizer_fingerprint_from_vocab(
        ordered,
        model_type=str(model.get("type", "unknown")).lower(),
        source_kind="hf_tokenizer_json",
    )


def _read_gguf_kv_full(fh: BinaryIO) -> tuple[dict[str, Any], list[dict[str, Any]]]:
    """Read GGUF header including full ``tokenizer.ggml.tokens`` and all tensor descriptors."""
    magic = fh.read(4)
    if magic != _GGUF_MAGIC:
        raise ValueError(f"Not a GGUF file (magic={magic!r})")
    _version, n_tensors, n_kv = struct.unpack("<IQQ", fh.read(20))
    kv: dict[str, Any] = {}
    for _ in range(n_kv):
        key = _read_gguf_str(fh)
        vtype = struct.unpack("<I", fh.read(4))[0]
        if vtype == 8:
            kv[key] = _read_gguf_str(fh)
        elif vtype == 9:
            elem_type, count = struct.unpack("<IQ", fh.read(12))
            if elem_type == 8:
                if key == "tokenizer.ggml.tokens":
                    kv[key] = [_read_gguf_str(fh) for _ in range(count)]
                else:
                    for _ in range(count):
                        n = struct.unpack("<Q", fh.read(8))[0]
                        fh.seek(n, 1)
                    kv[key] = f"<str_array[{count}]>"
            elif elem_type in _GGUF_TYPE_FMT:
                sz = struct.calcsize(_GGUF_TYPE_FMT[elem_type])
                fh.seek(sz * count, 1)
                kv[key] = f"<array[{count}]>"
            else:
                raise ValueError(f"Unsupported GGUF array type: {elem_type}")
        else:
            fmt = _GGUF_TYPE_FMT.get(vtype)
            if fmt is None:
                raise ValueError(f"Unsupported GGUF value type: {vtype}")
            kv[key] = struct.unpack(fmt, fh.read(struct.calcsize(fmt)))[0]

    tensors: list[dict[str, Any]] = []
    for _ in range(n_tensors):
        tname = _read_gguf_str(fh)
        ndims = struct.unpack("<I", fh.read(4))[0]
        dims = list(struct.unpack(f"<{ndims}Q", fh.read(8 * ndims)))
        qtype_id, _offset = struct.unpack("<IQ", fh.read(12))
        n_elem = 1
        for d in dims:
            n_elem *= int(d)
        tensors.append({
            "name": tname,
            "dims": dims,
            "n_elem": n_elem,
            "qtype": GGUF_QTYPE_NAMES.get(qtype_id, f"QTYPE_{qtype_id}"),
        })
    return kv, tensors


def inspect_gguf_for_cross_quant(source: Path | str | BinaryIO) -> tuple[TokenizerFingerprint, list[dict[str, Any]], float]:
    """Read tokenizer fingerprint, full tensor quant map, and effective BPW from a GGUF."""
    close = False
    if isinstance(source, (str, Path)):
        fh: BinaryIO = Path(source).open("rb")
        close = True
    else:
        fh = source
    try:
        kv, tensors = _read_gguf_kv_full(fh)
    finally:
        if close:
            fh.close()
    tokens = kv.get("tokenizer.ggml.tokens")
    if not isinstance(tokens, list):
        raise ValueError("GGUF does not contain tokenizer.ggml.tokens")
    fp = tokenizer_fingerprint_from_vocab(
        tokens,
        model_type=str(kv.get("tokenizer.ggml.model", "unknown")).lower(),
        bos_token_id=kv.get("tokenizer.ggml.bos_token_id"),
        eos_token_id=kv.get("tokenizer.ggml.eos_token_id"),
        source_kind="gguf",
    )
    bpw = estimate_effective_bpw(tensors)
    return fp, tensors, bpw


def assert_same_tokenizer(ref: TokenizerFingerprint, cand: TokenizerFingerprint) -> None:
    """Verify two models share the exact same tokenizer vocabulary and IDs."""
    if ref.vocab_size != cand.vocab_size:
        raise ValueError(f"Tokenizer vocab size mismatch: ref={ref.vocab_size} vs cand={cand.vocab_size}")
    if ref.vocab_sha256 != cand.vocab_sha256:
        raise ValueError(
            f"Tokenizer vocabulary mismatch: ref={ref.vocab_sha256[:16]} vs cand={cand.vocab_sha256[:16]}"
        )
    if (
        ref.bos_token_id is not None and cand.bos_token_id is not None
        and ref.bos_token_id != cand.bos_token_id
    ):
        raise ValueError(f"Tokenizer BOS mismatch: ref={ref.bos_token_id} vs cand={cand.bos_token_id}")
    if (
        ref.eos_token_id is not None and cand.eos_token_id is not None
        and ref.eos_token_id != cand.eos_token_id
    ):
        raise ValueError(f"Tokenizer EOS mismatch: ref={ref.eos_token_id} vs cand={cand.eos_token_id}")


def estimate_effective_bpw(tensors: list[dict[str, Any]]) -> float:
    """Element-weighted effective bits-per-weight across all tensors (supports mixed quant)."""
    total_bits = 0.0
    total_elems = 0
    for t in tensors:
        n = int(t.get("n_elem", 0))
        bpw = QTYPE_NOMINAL_BPW.get(str(t.get("qtype", "F16")), 4.5)
        total_bits += n * bpw
        total_elems += n
    return (total_bits / total_elems) if total_elems > 0 else 0.0


def diff_gguf_quant_maps(
    ref_tensors: list[dict[str, Any]],
    cand_tensors: list[dict[str, Any]],
) -> dict[str, Any]:
    """Compare per-tensor quantization assignments between two models (mixed-quant diff)."""
    rmap = {t["name"]: t["qtype"] for t in ref_tensors}
    cmap = {t["name"]: t["qtype"] for t in cand_tensors}
    shared = sorted(set(rmap) & set(cmap))
    changed = {name: {"ref": rmap[name], "cand": cmap[name]} for name in shared if rmap[name] != cmap[name]}
    same = sum(1 for name in shared if rmap[name] == cmap[name])
    return {
        "shared_tensors": len(shared),
        "identical_qtype_tensors": same,
        "changed_qtype_tensors": len(changed),
        "only_in_ref": sorted(set(rmap) - set(cmap)),
        "only_in_cand": sorted(set(cmap) - set(rmap)),
        "changes_sample": dict(list(changed.items())[:32]),
    }


@dataclass(frozen=True)
class QuantToleranceProfile:
    tier: str
    effective_bpw: float
    max_kld: float
    min_top1: float
    min_top5_jaccard: float
    max_ppl_ratio: float

    def to_dict(self) -> dict[str, Any]:
        return asdict(self)


def select_quant_tolerance(effective_bpw: float, *, same_quant: bool = False) -> QuantToleranceProfile:
    """Choose quantization-size-aware parity gates from effective BPW."""
    if same_quant:
        return QuantToleranceProfile("same-quant", effective_bpw, max_kld=1e-3, min_top1=0.99, min_top5_jaccard=0.95, max_ppl_ratio=1.002)
    if effective_bpw >= 6.0:
        return QuantToleranceProfile("high-bit (>=6 bpw)", effective_bpw, max_kld=0.02, min_top1=0.95, min_top5_jaccard=0.85, max_ppl_ratio=1.02)
    if effective_bpw >= 3.5:
        return QuantToleranceProfile("mid-bit (3.5-6 bpw)", effective_bpw, max_kld=0.08, min_top1=0.85, min_top5_jaccard=0.70, max_ppl_ratio=1.08)
    if effective_bpw >= 2.0:
        return QuantToleranceProfile("low-bit (2-3.5 bpw)", effective_bpw, max_kld=0.25, min_top1=0.70, min_top5_jaccard=0.55, max_ppl_ratio=1.28)
    return QuantToleranceProfile("ultra-low-bit (<2 bpw)", effective_bpw, max_kld=0.60, min_top1=0.55, min_top5_jaccard=0.40, max_ppl_ratio=1.80)


def compare_cross_quant_logits(
    logits_ref: np.ndarray,
    logits_cand: np.ndarray,
    *,
    ref_tokenizer: TokenizerFingerprint,
    cand_tokenizer: TokenizerFingerprint,
    cand_effective_bpw: float,
    same_quant: bool = False,
    quant_diff: dict[str, Any] | None = None,
) -> dict[str, Any]:
    """Compare logits across different quant sizes / mixed quantizations with same tokenizer."""
    assert_same_tokenizer(ref_tokenizer, cand_tokenizer)
    r = np.asarray(logits_ref, dtype=np.float64)
    c = np.asarray(logits_cand, dtype=np.float64)
    if r.shape != c.shape:
        raise ValueError(f"Logits shape mismatch: ref={r.shape} vs cand={c.shape}")
    if r.shape[-1] != ref_tokenizer.vocab_size:
        raise ValueError(f"Logits vocab dim {r.shape[-1]} != tokenizer vocab_size {ref_tokenizer.vocab_size}")

    profile = select_quant_tolerance(cand_effective_bpw, same_quant=same_quant)
    fwd_kld = kl_divergence(r, c)
    rev_kld = kl_divergence(c, r)
    t1 = top1_agreement(r, c)
    j5 = topk_jaccard(r, c, k=5)
    j100 = topk_jaccard(r, c, k=min(100, r.shape[-1]))
    err = hidden_stage_error(r, c)

    # Cross-entropy perplexity ratio: exp(H(P_ref, P_cand) - H(P_ref)) = exp(D_KL(P_ref || P_cand))
    ppl_ratio = float(np.exp(min(fwd_kld, 50.0)))

    # Worst single-position KLD
    p_ref = np.clip(stable_softmax(r, axis=-1), 1e-12, 1.0)
    p_cand = np.clip(stable_softmax(c, axis=-1), 1e-12, 1.0)
    per_tok_kld = np.sum(p_ref * (np.log(p_ref) - np.log(p_cand)), axis=-1)
    max_tok_kld = float(np.max(per_tok_kld))

    passed = (
        fwd_kld <= profile.max_kld
        and t1 >= profile.min_top1
        and j5 >= profile.min_top5_jaccard
        and ppl_ratio <= profile.max_ppl_ratio
    )
    return {
        "passed": passed,
        "tokenizer_match": True,
        "vocab_size": ref_tokenizer.vocab_size,
        "vocab_sha256": ref_tokenizer.vocab_sha256,
        "tolerance_profile": profile.to_dict(),
        "metrics": {
            "forward_kld": fwd_kld,
            "reverse_kld": rev_kld,
            "max_token_kld": max_tok_kld,
            "top1_agreement": t1,
            "top5_jaccard": j5,
            "top100_jaccard": j100,
            "ppl_ratio": ppl_ratio,
            "max_abs_err": err["max_abs"],
            "cosine_sim": err["cosine_sim"],
        },
        "quant_diff": quant_diff,
    }
