"""tools/test_qwen4_split_fast.py - the fast splitter's SHA-256 pins (tools/evolution/qwen4_split_fast.py).

    python tools/test_qwen4_split_fast.py [-v]

The same tiny synthetic qwen4exp file as terminal/tools/test_qwen4_split_gguf.py goes through the fast
streaming splitter.  The test checks the printed result JSON - the ple_source pin equals a plain one-shot
hash of the input file, the native_trunk40 pin equals a plain one-shot hash of the written output file,
and the written output still carries the exact source rows (the in-flight hashing wrapper must not disturb
the stream).  A second test walks sha256_file across several 1 MiB chunks and a partial tail.
"""
from __future__ import annotations

import contextlib
import gc
import hashlib
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(ROOT / "terminal" / "tools"))
sys.path.insert(0, str(HERE / "evolution"))

import strata_gguf as gguf  # noqa: E402
import qwen4_split_fast as FAST  # noqa: E402

# The synthetic geometry: state 2 x group 2 -> 4 qk values, value 8 -> qkv 16, gate 8; hc 2, low rank 4.
N, STATE, GROUP, INNER, HC, LR = 16, 2, 2, 8, 2, 4
QKV, GATE, BETA = 2 * STATE * GROUP + INNER, INNER, INNER // STATE
META = {
    "qwen4exp.block_count": 3,              # 2 trunk + the MTP block
    "qwen4exp.nextn_predict_layers": 1,
    "qwen4exp.embedding_length": N,
    "qwen4exp.ssm.state_size": STATE,
    "qwen4exp.ssm.group_count": GROUP,
    "qwen4exp.ssm.inner_size": INNER,
    "qwen4exp.hyper_connection.count": HC,
    "qwen4exp.hyper_connection.low_rank": LR,
}


def write_fixture(path: Path) -> dict[str, np.ndarray]:
    w = gguf.GGUFWriter(str(path), arch="qwen4exp")
    for key, val in META.items():
        w.add_key_value(key, val, gguf.GGUFValueType.UINT32)
    w.add_key_value("qwen4exp.attention.compress_ratios", [0, 4, 4], gguf.GGUFValueType.ARRAY,
                    gguf.GGUFValueType.UINT32)
    w.add_key_value("qwen4exp.attention.recurrent_layers", [1, 0, 1], gguf.GGUFValueType.ARRAY,
                    gguf.GGUFValueType.UINT32)
    w.add_key_value("split.count", 2, gguf.GGUFValueType.UINT32)
    w.add_key_value("split.no", 0, gguf.GGUFValueType.UINT32)
    w.add_key_value("split.tensors.count", 5, gguf.GGUFValueType.UINT32)
    vals = {
        "blk.0.attn_qkv_gate.weight": np.arange(N * (QKV + GATE), dtype=np.float32).reshape(QKV + GATE, N),
        "blk.0.ssm_beta_alpha.weight": np.arange(N * 2 * BETA, dtype=np.float32).reshape(2 * BETA, N),
        "blk.0.hc_attn_down_inject.weight": np.arange(N * (LR + HC), dtype=np.float32).reshape(LR + HC, N),
        "blk.0.plain.weight": np.arange(N * 3, dtype=np.float32).reshape(3, N),
        "blk.2.mtp.weight": np.arange(N * 2, dtype=np.float32).reshape(2, N),
        "per_layer_token_embd.weight": np.arange(4 * 2, dtype=np.float32).reshape(2, 4),
    }
    for name, arr in vals.items():
        w.add_tensor(name, arr)
    w.write_header_to_file()
    w.write_kv_data_to_file()
    w.write_tensors_to_file()
    w.close()
    return vals


def run_split(src: Path, out: Path) -> tuple[int, str]:
    argv = sys.argv
    sys.argv = ["qwen4_split_fast.py", "--gguf", str(src), "--out", str(out)]
    buf = io.StringIO()
    try:
        with contextlib.redirect_stdout(buf):
            rc = FAST.main()
    finally:
        sys.argv = argv
    return rc, buf.getvalue()


class Pins(unittest.TestCase):
    def test_pins_equal_a_plain_hash_of_both_files(self):
        # ignore_cleanup_errors: Windows cannot delete a file while a memory map of it is open (WinError 32);
        # the maps are dropped below, this is the safety net
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as td:
            src, out = Path(td) / "model-00001-of-00002.gguf", Path(td) / "trunk.gguf"
            vals = write_fixture(src)

            rc, stdout = run_split(src, out)
            self.assertEqual(rc, 0)

            pins = json.loads(stdout)["sha256_pins"]
            self.assertEqual(set(pins), {"native_trunk40", "ple_source"})
            for pin in pins.values():
                self.assertRegex(pin, r"^[0-9a-f]{64}$")
            self.assertEqual(pins["ple_source"], hashlib.sha256(src.read_bytes()).hexdigest())
            self.assertEqual(pins["native_trunk40"], hashlib.sha256(out.read_bytes()).hexdigest())

            # the wrapper must not have disturbed the write: the rows are still the source rows
            r = gguf.GGUFReader(str(out))
            t = {x.name: x for x in r.tensors}
            self.assertNotIn("blk.2.mtp.weight", t)
            self.assertNotIn("per_layer_token_embd.weight", t)
            self.assertEqual(list(t["blk.0.attn_qkv.weight"].shape), [N, QKV])
            self.assertEqual(list(t["blk.0.attn_gate.weight"].shape), [N, GATE])
            self.assertEqual(list(t["blk.0.plain.weight"].shape), [N, 3])
            qkv = vals["blk.0.attn_qkv_gate.weight"]
            np.testing.assert_array_equal(np.asarray(t["blk.0.attn_qkv.weight"].data), qkv[:QKV])
            np.testing.assert_array_equal(np.asarray(t["blk.0.attn_gate.weight"].data), qkv[QKV:])
            np.testing.assert_array_equal(
                np.asarray(t["blk.0.plain.weight"].data), vals["blk.0.plain.weight"])
            # drop every reader and view of the files before the temp folder is removed (Windows keeps a mapped file open)
            del t, r
            gc.collect()

    def test_sha256_file_agrees_across_chunks(self):
        # ~3 MiB + a tail that is not a chunk multiple: the loop must agree with a one-shot hash
        data = bytes(range(256)) * (3 * 1024 * 1024 // 256 + 7)
        self.assertGreater(len(data) % FAST.HASH_CHUNK_BYTES, 0)
        with tempfile.TemporaryDirectory() as td:
            p = Path(td) / "blob.bin"
            p.write_bytes(data)
            self.assertEqual(FAST.sha256_file(p), hashlib.sha256(data).hexdigest())
            self.assertEqual(FAST.sha256_file(p, chunk_bytes=65536), hashlib.sha256(data).hexdigest())


if __name__ == "__main__":
    unittest.main()
