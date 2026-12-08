"""tools/qwen4_split_gguf.py - a trunk-view GGUF for Qwen4-35B-A3B, from the published Unsloth file.

The published file is llama.cpp's layout: `block_count` 41 (40 trunk layers + the in-file MTP block `blk.40`) and
merged tensors (`attn_qkv_gate`, `ssm_beta_alpha`, `hc_*_down_inject`).  Strata's qwen4exp layout wants the trunk
alone, with those tensors apart.  This tool writes one GGUF that is exactly that:

  * `qwen4exp.block_count` = trunk (block_count - nextn_predict_layers), and `nextn_predict_layers` is dropped;
    `attention.compress_ratios` and `attention.recurrent_layers` are cut to the trunk, so the engine's geometry
    guard reads 40 and every layer keeps its GDN/QSA kind.
  * the merged tensors are split along the output dimension (GGUF ne1) in llama.cpp's order
    (src/models/qwen4exp.cpp `create_merged`): qkv then gate, beta then alpha, down then inject.  A quantized row
    is self-contained - Q8_0/Q5_K/Q4_K/IQ4_XS all block along ne0 - so the parts are byte-exact slices of the
    source rows, not a re-quantization.
  * `blk.<trunk>.*` (the MTP block) and `per_layer_token_embd.weight` (the 20B n-gram table) are left out: the
    former is a separate drafter, the latter is read from the original file with `--ple-gguf`.

    python tools/qwen4_split_gguf.py --gguf model-00001-of-00002.gguf --out model-trunk40.gguf

The default path streams the tensor payloads in 32 MiB chunks straight from the source file (no full-file
memory map, so a 36 GB shard never gets touched page by page), and clears NTFS transparent compression on the
output before the bytes land.  `--mmap` keeps the legacy whole-file memory-map path (a numpy view per tensor).

The output is a normal single-shard GGUF.  Use it as `--native` (and `--native-dense-gguf` where that is wanted);
`--ple-gguf` keeps pointing at the original shard 1 so the PLE table is still found in shard 2.
"""
from __future__ import annotations
import sys
if sys.platform == "win32":
    # CPython 3.12's WMI helper (_wmi, behind platform.system() / uname()) takes an access violation in a worker thread when WMI refuses the
    # account (0x80041003) and the caller has already gone (DIAG-WINHOST-0216). Without _wmi, platform uses the registry and the environment.
    sys.modules["_wmi"] = None

import argparse
import ctypes
from ctypes import wintypes
import struct
import sys
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from _paths import gguf_lib  # noqa: E402
gguf = gguf_lib()

CHUNK_BYTES = 32 * 1024 * 1024
FSCTL_SET_COMPRESSION = 0x0009C040


def disable_ntfs_compression(path: Path) -> bool:
    """Clear NTFS transparent compression on an empty/new output file (no admin needed)."""
    if sys.platform != "win32":
        return False
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    GENERIC_READ, GENERIC_WRITE = 0x80000000, 0x40000000
    FILE_SHARE_READ, FILE_SHARE_WRITE = 1, 2
    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL = 3, 0x80
    INVALID_HANDLE_VALUE = ctypes.c_void_p(-1).value
    handle = kernel32.CreateFileW(str(path), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                  None, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, None)
    if handle == INVALID_HANDLE_VALUE:
        return False
    try:
        fmt = ctypes.c_ushort(0)  # COMPRESSION_FORMAT_NONE
        returned = wintypes.DWORD(0)
        return bool(kernel32.DeviceIoControl(handle, FSCTL_SET_COMPRESSION, ctypes.byref(fmt),
                                             ctypes.sizeof(fmt), None, 0, ctypes.byref(returned), None))
    finally:
        kernel32.CloseHandle(handle)


def merged_splits(meta: dict) -> dict:
    """source name -> [(target name, first row, end row)], the output-dimension ranges llama.cpp fuses."""
    p = "qwen4exp."
    block_count = int(meta[p + "block_count"])
    n_mtp = int(meta.get(p + "nextn_predict_layers", 0) or 0)
    trunk = block_count - n_mtp
    state = int(meta[p + "ssm.state_size"])
    group = int(meta[p + "ssm.group_count"])
    inner = int(meta[p + "ssm.inner_size"])
    hc = int(meta[p + "hyper_connection.count"])
    lr = int(meta[p + "hyper_connection.low_rank"])
    qkv_w = 2 * state * group + inner
    gate_w = inner
    beta_w = inner // state
    out = {}
    for l in range(trunk):
        b = "blk.%d." % l
        out[b + "attn_qkv_gate.weight"] = [
            (b + "attn_qkv.weight", 0, qkv_w),
            (b + "attn_gate.weight", qkv_w, qkv_w + gate_w),
        ]
        out[b + "ssm_beta_alpha.weight"] = [
            (b + "ssm_beta.weight", 0, beta_w),
            (b + "ssm_alpha.weight", beta_w, 2 * beta_w),
        ]
        out[b + "hc_attn_down_inject.weight"] = [
            (b + "hc_attn_down.weight", 0, lr),
            (b + "hc_attn_inject.weight", lr, lr + hc),
        ]
        out[b + "hc_ffn_down_inject.weight"] = [
            (b + "hc_ffn_down.weight", 0, lr),
            (b + "hc_ffn_inject.weight", lr, lr + hc),
        ]
    return out


def pad_to(offset: int, align: int) -> int:
    rem = offset % align
    return offset if rem == 0 else offset + (align - rem)


def split_streaming(src: Path, out_path: Path) -> int:
    """Stream-copy src into a trunk-view GGUF at out_path: chunked payloads, no full-file memmap."""
    r = gguf.GGUFReader(str(src))
    meta = {k: f.contents() for k, f in r.fields.items() if not k.startswith("GGUF.")}
    arch = meta.get("general.architecture")
    if arch != "qwen4exp":
        print("this is %r, not a qwen4exp file" % (arch,))
        return 1
    p = "qwen4exp."
    block_count = int(meta[p + "block_count"])
    n_mtp = int(meta.get(p + "nextn_predict_layers", 0) or 0)
    trunk = block_count - n_mtp
    if n_mtp <= 0:
        print("the file has no in-file MTP block (block_count %d); nothing to cut" % block_count)
    splits = merged_splits(meta)
    drop_prefix = "blk.%d." % trunk
    align = int(r.alignment)

    # Plan the output tensors: (name, dims, dtype, source offset, bytes).  The merged tensors become byte-exact
    # row slices; everything else copies whole.  The MTP block and the PLE table stay out.
    plan = []
    total = 0
    for t in r.tensors:
        if t.name.startswith(drop_prefix) or t.name == "per_layer_token_embd.weight":
            continue
        src_off, nbytes = int(t.data_offset), int(t.n_bytes)
        dims = [int(d) for d in t.shape]
        if t.name in splits:
            rows = dims[1] if len(dims) > 1 else 1
            row_bytes = nbytes // rows if rows and nbytes % rows == 0 else 0
            if row_bytes <= 0:
                print("%s: no output rows" % t.name)
                return 1
            for name, r0, r1 in splits[t.name]:
                plan.append((name, [dims[0], r1 - r0] + dims[2:], int(t.tensor_type), src_off + r0 * row_bytes, (r1 - r0) * row_bytes))
                total += (r1 - r0) * row_bytes
        else:
            plan.append((t.name, dims, int(t.tensor_type), src_off, nbytes))
            total += nbytes

    out_path.parent.mkdir(parents=True, exist_ok=True)
    if out_path.exists():
        out_path.unlink()
    out_path.touch()
    disable_ntfs_compression(out_path)

    w = gguf.GGUFWriter(str(out_path), arch="qwen4exp")
    w.data_alignment = align
    # The trunk metadata policy: block_count cut to the trunk, nextn dropped, the per-layer arrays cut, no split.*
    for key, f in r.fields.items():
        if key.startswith("GGUF.") or key == "general.architecture" or key.startswith("split."):
            continue
        vtype = gguf.GGUFValueType(f.types[0])
        subtype = gguf.GGUFValueType(f.types[1]) if len(f.types) > 1 else None
        val = f.contents()
        if key == p + "block_count":
            val = trunk
        elif key == p + "nextn_predict_layers":
            continue
        elif key in (p + "attention.compress_ratios", p + "attention.recurrent_layers"):
            val = list(val)[:trunk]
        w.add_key_value(key, val, vtype, subtype)

    # Header + KV section via the writer, then the tensor-info table and the payloads streamed by hand.
    w.fout = open(out_path, "wb", buffering=CHUNK_BYTES)
    w.fout.write(struct.pack("<4sIQQ", b"GGUF", 3, len(plan), len(w.kv_data)))
    w.state = "header"
    w.write_kv_data_to_file()
    ti = bytearray()
    rel = 0
    for name, dims, dtype, _off, nbytes in plan:
        ti += w._pack_val(name, gguf.GGUFValueType.STRING, add_vtype=False)
        ti += struct.pack("<I", len(dims))
        for d in dims:
            ti += struct.pack("<Q", d)
        ti += struct.pack("<I", dtype)
        ti += struct.pack("<Q", rel)
        rel = pad_to(rel + nbytes, align)
    w.fout.write(ti)
    pad = pad_to(w.fout.tell(), align) - w.fout.tell()
    if pad:
        w.fout.write(bytes(pad))
    r.close() if hasattr(r, "close") else None
    del r

    written = 0
    with open(src, "rb", buffering=CHUNK_BYTES) as fin:
        for name, _dims, _dtype, src_off, nbytes in plan:
            fin.seek(src_off)
            rem = nbytes
            while rem > 0:
                chunk = fin.read(min(rem, CHUNK_BYTES))
                if not chunk:
                    raise IOError("unexpected EOF at offset %d" % src_off)
                w.fout.write(chunk)
                rem -= len(chunk)
            tpad = pad_to(nbytes, align) - nbytes
            if tpad:
                w.fout.write(bytes(tpad))
            written += 1
    w.close()
    print("wrote %s: %d tensors, trunk %d (+%d MTP left out), %d splits, streamed"
          % (out_path, written, trunk, n_mtp, sum(len(v) for v in splits.values())))
    return 0


def split_mmap(src: Path, out_path: str) -> int:
    """The legacy whole-file memory-map path (numpy views per tensor)."""
    r = gguf.GGUFReader(str(src))
    meta = {k: f.contents() for k, f in r.fields.items() if not k.startswith("GGUF.")}
    arch = meta.get("general.architecture")
    if arch != "qwen4exp":
        print("this is %r, not a qwen4exp file" % (arch,))
        return 1
    p = "qwen4exp."
    block_count = int(meta[p + "block_count"])
    n_mtp = int(meta.get(p + "nextn_predict_layers", 0) or 0)
    trunk = block_count - n_mtp
    if n_mtp <= 0:
        print("the file has no in-file MTP block (block_count %d); nothing to cut" % block_count)
    splits = merged_splits(meta)
    drop_prefix = "blk.%d." % trunk

    w = gguf.GGUFWriter(out_path, arch="qwen4exp")
    w.data_alignment = r.alignment
    written = 0
    for key, f in r.fields.items():
        if key.startswith("GGUF.") or key == "general.architecture" or key.startswith("split."):
            continue
        vtype = gguf.GGUFValueType(f.types[0])
        subtype = gguf.GGUFValueType(f.types[1]) if len(f.types) > 1 else None
        val = f.contents()
        if key == p + "block_count":
            val = trunk
        elif key == p + "nextn_predict_layers":
            continue
        elif key in (p + "attention.compress_ratios", p + "attention.recurrent_layers"):
            val = list(val)[:trunk]
        w.add_key_value(key, val, vtype, subtype)

    for t in r.tensors:
        if t.name.startswith(drop_prefix) or t.name == "per_layer_token_embd.weight":
            continue
        data = t.data
        if t.name in splits:
            rows = int(t.shape[1]) if len(t.shape) > 1 else 1
            if rows <= 0:
                print("%s: no output rows" % t.name)
                return 1
            row_bytes = data.nbytes // rows
            flat = data.reshape(-1).view(np.uint8)
            for name, r0, r1 in splits[t.name]:
                part = np.ascontiguousarray(flat[r0 * row_bytes:r1 * row_bytes]).reshape(r1 - r0, row_bytes)
                w.add_tensor(name, part, raw_dtype=t.tensor_type)
                written += 1
        else:
            w.add_tensor(t.name, data, raw_dtype=t.tensor_type)
            written += 1
        if written % 64 == 0:
            print("%d tensors" % written, flush=True)

    w.write_header_to_file()
    w.write_kv_data_to_file()
    w.write_tensors_to_file()
    w.close()
    print("wrote %s: %d tensors, trunk %d (+%d MTP left out), %d splits"
          % (out_path, written, trunk, n_mtp, sum(len(v) for v in splits.values())))
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--gguf", required=True, help="the model's shard 1")
    ap.add_argument("--out", required=True)
    ap.add_argument("--mmap", action="store_true",
                    help="the legacy whole-file memory-map path (the default streams in chunks)")
    a = ap.parse_args()
    if a.mmap:
        return split_mmap(Path(a.gguf), a.out)
    return split_streaming(Path(a.gguf), Path(a.out))


if __name__ == "__main__":
    raise SystemExit(main())
