"""Unit tests for DSV4.1 BF16/Q8 n-gram (Engram) bridge and Grammar MoE routing."""
from __future__ import annotations

import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from strata_control.engram_bridge import engram_bridge_args, normalize_engram_dtype, supports_engram_bridge
from serve.grammar_moe import grammar_moe_args, parse_grammar_moe_experts, route_grammar_expert


class EngramBridgeAndGrammarMoeTests(unittest.TestCase):
    def test_engram_bridge_glimmer_glm54_qwen4(self) -> None:
        for fam in ("glimmer", "glm54", "qwen4", "q4_lite"):
            self.assertTrue(supports_engram_bridge(fam))
        self.assertEqual(normalize_engram_dtype("BF16 (DSV4.1)"), "bf16")
        self.assertEqual(normalize_engram_dtype("Q8_0 (DSV4.1)"), "q8")

        cfg = {
            "dsv41_engram_dtype": "q8",
            "dsv41_engram_corr": "C:/models/d4q4_q8_engram.gguf",
            "dsv41_shard3": "C:/models/dsv41_shard3_q8.gguf",
            "args": [],
        }
        a_glim = engram_bridge_args(cfg, family="glimmer")
        self.assertIn("--engram-dtype", a_glim)
        self.assertIn("q8", a_glim)
        self.assertIn("--engram-corr", a_glim)
        self.assertIn("--dsv41-shard3", a_glim)

        a_glm = engram_bridge_args({**cfg, "dsv41_engram_dtype": "bf16"}, family="glm54")
        self.assertIn("--engram-dtype", a_glm)
        self.assertIn("bf16", a_glm)
        self.assertIn("--ngram-table", a_glm)

        a_q4 = engram_bridge_args(cfg, family="qwen4")
        self.assertIn("--ngram-table", a_q4)
        self.assertIn("--engram-corr", a_q4)

    def test_unsloth_engram_q8_gguf_file_for_muse_and_qwen4(self) -> None:
        import tempfile
        with tempfile.TemporaryDirectory() as td:
            engram_dir = Path(td) / "engram"
            engram_dir.mkdir()
            gguf_file = engram_dir / "DeepSeek-V4.1-Flash-1214-engram-Q8_0.gguf_file"
            gguf_file.write_bytes(b"GGUF")

            cfg_muse = {"dsv41_engram_dtype": "q8", "model": str(Path(td) / "muse.gguf"), "args": []}
            a_muse = engram_bridge_args(cfg_muse, family="muse-glimmer")
            self.assertIn("--engram-dtype", a_muse)
            self.assertIn("--dsv41-shard3", a_muse)
            self.assertIn(str(gguf_file), a_muse)

            cfg_q4 = {"dsv41_engram_dtype": "q8", "model": str(Path(td) / "qwen4.strata"), "args": []}
            a_q4 = engram_bridge_args(cfg_q4, family="q4_lite")
            self.assertIn("--dsv41-shard3", a_q4)
            self.assertIn("--ngram-table", a_q4)
            self.assertIn(str(gguf_file), a_q4)

    def test_grammar_moe_routing_and_args(self) -> None:
        experts = parse_grammar_moe_experts("json,code,sql=custom_sql.gbnf")
        self.assertIn("json", experts)
        self.assertEqual(experts["sql"], "custom_sql.gbnf")

        d_off = route_grammar_expert("return a json object", mode="off")
        self.assertIsNone(d_off.selected_expert)

        d_json = route_grammar_expert("return a structured output json", mode="auto")
        self.assertEqual(d_json.selected_expert, "json")
        self.assertIsNotNone(d_json.grammar)

        d_strict = route_grammar_expert("hello world", mode="strict", experts_spec="json,code")
        self.assertEqual(d_strict.selected_expert, "json")

        flags = grammar_moe_args({"grammar_moe": "auto", "grammar_moe_experts": "json,code", "args": []})
        self.assertEqual(flags, ["--grammar-moe", "auto", "--grammar-moe-experts", "json,code"])


if __name__ == "__main__":
    unittest.main()
