#!/usr/bin/env python3
"""GGUF v3 PHOTON Retrofit Sidecar Packer for zapabob/Strata (Qwen4-35B-A3B 131K).
Packs frozen-base low-rank Chunker + Context Converter weights into a 32-byte-aligned GGUF v3 sidecar
with SHA-256 base-model pinning and exact identity-passthrough initialization (S-CE-5, S-CE-8).
"""
import argparse, hashlib, math, os, struct
from typing import Dict, List, Tuple

GGUF_MAGIC = b"GGUF"
GGUF_VERSION = 3
GGUF_TYPE_UINT32 = 4
GGUF_TYPE_BOOL = 7
GGUF_TYPE_STRING = 8
GGML_TYPE_F32 = 0
GGML_TYPE_F16 = 1

def _w_str(s: str) -> bytes:
    b = s.encode("utf-8")
    return struct.pack("<Q", len(b)) + b

def _f32_to_f16_bytes(vals: List[float]) -> bytes:
    out = bytearray(len(vals) * 2)
    for i, x in enumerate(vals):
        if not math.isfinite(x):
            raise ValueError(f"Non-finite weight at index {i}: {x}")
        struct.pack_into("<e", out, 2 * i, max(-65504.0, min(65504.0, float(x))))
    return bytes(out)

def write_photon_sidecar_gguf(
    out_path: str,
    base_sha256: str,
    width: int = 2048,
    chunk: int = 4,
    prefix: int = 2,
    rank: int = 32,
    pool_heads: int = 4,
    split_pooling: bool = True,
    n_layers: int = 10,
    n_levels: int = 2,
    dtype: str = "f16",
    tensors: Dict[str, Tuple[Tuple[int, ...], bytes]] | None = None,
) -> Tuple[int, str]:
    alignment = 32
    ggml_type = GGML_TYPE_F16 if dtype == "f16" else GGML_TYPE_F32
    bpe = 2 if dtype == "f16" else 4

    if tensors is None:
        # Identity-safe initialization (S-CE-8): chunk_up=0, converter_up=0, converter_gate=1, bias=0
        tensors = {}
        z_cd = bytes(rank * chunk * width * bpe)
        z_cu = bytes(width * rank * bpe)
        z_vd = bytes(rank * width * bpe)
        z_vu = bytes(prefix * width * rank * bpe)
        one_val = struct.pack("<e", 1.0) if dtype == "f16" else struct.pack("<f", 1.0)
        o_vg = one_val * (prefix * width)
        z_vb = bytes(prefix * width * bpe)
        z_pq = bytes(pool_heads * width * bpe)
        z_sa = bytes(width * bpe)
        for l in range(n_layers):
            for v in range(n_levels):
                pfx = f"photon.blk.{l}.lvl.{v}"
                tensors[f"{pfx}.chunk_down"]     = ((chunk * width, rank), z_cd)
                tensors[f"{pfx}.chunk_up"]       = ((rank, width), z_cu)
                tensors[f"{pfx}.converter_down"] = ((width, rank), z_vd)
                tensors[f"{pfx}.converter_up"]   = ((rank, prefix * width), z_vu)
                tensors[f"{pfx}.converter_gate"] = ((prefix * width,), o_vg)
                tensors[f"{pfx}.converter_bias"] = ((prefix * width,), z_vb)
                tensors[f"{pfx}.pool_query"]     = ((pool_heads * width,), z_pq)
                tensors[f"{pfx}.salience"]       = ((width,), z_sa)

    kvs = [
        ("general.type", GGUF_TYPE_STRING, _w_str("photon_sidecar")),
        ("general.alignment", GGUF_TYPE_UINT32, struct.pack("<I", alignment)),
        ("photon.version", GGUF_TYPE_UINT32, struct.pack("<I", 1)),
        ("photon.base_sha256", GGUF_TYPE_STRING, _w_str(base_sha256)),
        ("photon.width", GGUF_TYPE_UINT32, struct.pack("<I", width)),
        ("photon.chunk", GGUF_TYPE_UINT32, struct.pack("<I", chunk)),
        ("photon.prefix", GGUF_TYPE_UINT32, struct.pack("<I", prefix)),
        ("photon.rank", GGUF_TYPE_UINT32, struct.pack("<I", rank)),
        ("photon.pool_heads", GGUF_TYPE_UINT32, struct.pack("<I", pool_heads)),
        ("photon.split_pooling", GGUF_TYPE_BOOL, struct.pack("<B", 1 if split_pooling else 0)),
        ("photon.n_layers", GGUF_TYPE_UINT32, struct.pack("<I", n_layers)),
        ("photon.n_levels", GGUF_TYPE_UINT32, struct.pack("<I", n_levels)),
    ]

    header = bytearray()
    header += GGUF_MAGIC
    header += struct.pack("<IQQ", GGUF_VERSION, len(tensors), len(kvs))
    for k, vt, vb in kvs:
        header += _w_str(k) + struct.pack("<I", vt) + vb

    cur_off = 0
    ordered = list(tensors.items())
    for name, (dims, raw) in ordered:
        header += _w_str(name) + struct.pack("<I", len(dims))
        for d in dims:
            header += struct.pack("<Q", d)
        header += struct.pack("<IQ", ggml_type, cur_off)
        cur_off = (cur_off + len(raw) + alignment - 1) & ~(alignment - 1)

    pad_hdr = ((len(header) + alignment - 1) & ~(alignment - 1)) - len(header)
    header += bytes(pad_hdr)

    h = hashlib.sha256()
    with open(out_path, "wb") as f:
        f.write(header); h.update(header)
        for _, (_, raw) in ordered:
            f.write(raw); h.update(raw)
            pad = ((len(raw) + alignment - 1) & ~(alignment - 1)) - len(raw)
            if pad:
                z = bytes(pad)
                f.write(z); h.update(z)
    return os.path.getsize(out_path), h.hexdigest()

if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", required=True)
    ap.add_argument("--base-sha256", default="0" * 64)
    ap.add_argument("--width", type=int, default=2048)
    ap.add_argument("--n-layers", type=int, default=10)
    ap.add_argument("--n-levels", type=int, default=2)
    ap.add_argument("--dtype", choices=("f16", "f32"), default="f16")
    a = ap.parse_args()
    sz, dig = write_photon_sidecar_gguf(a.out, a.base_sha256, width=a.width, n_layers=a.n_layers, n_levels=a.n_levels, dtype=a.dtype)
    print(f"Wrote {a.out}: {sz} bytes ({sz/1048576:.2f} MiB), sha256={dig}")
