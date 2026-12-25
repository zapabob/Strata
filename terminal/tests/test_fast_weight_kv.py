"""Unit tests for cleanroom O(1) Fast-Weight KV-Cache + Fail-Closed SPILL helper & CLI wiring."""
from __future__ import annotations

import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), ".."))

from strata_control.fast_weight_kv import (
    fast_weight_kv_args,
    fast_weight_kv_env,
    normalize_fast_weight_mode,
)


class FastWeightKvTests(unittest.TestCase):
    def test_mode_normalization(self) -> None:
        self.assertEqual(normalize_fast_weight_mode(None), "off")
        self.assertEqual(normalize_fast_weight_mode("off"), "off")
        self.assertEqual(normalize_fast_weight_mode("Auto"), "auto")
        self.assertEqual(normalize_fast_weight_mode("1"), "auto")
        self.assertEqual(normalize_fast_weight_mode("STRICT"), "strict")
        self.assertEqual(normalize_fast_weight_mode("2"), "strict")

    def test_args_and_env_off(self) -> None:
        self.assertEqual(fast_weight_kv_args("off"), [])
        self.assertEqual(fast_weight_kv_env("off"), {})

    def test_args_and_env_auto(self) -> None:
        args = fast_weight_kv_args("auto", budget_mib=48, anchors=1024, fail_closed_spill=True)
        self.assertEqual(
            args,
            ["--fast-weight-kv", "auto", "--fast-weight-kv-mib", "48", "--fast-weight-anchors", "1024"],
        )
        env = fast_weight_kv_env("strict", budget_mib=24, anchors=256, fail_closed_spill=False)
        self.assertEqual(env["STRATA_FAST_WEIGHT_KV"], "strict")
        self.assertEqual(env["STRATA_FAST_WEIGHT_KV_MIB"], "24")
        self.assertEqual(env["STRATA_FAST_WEIGHT_ANCHORS"], "256")
        self.assertEqual(env["STRATA_FAST_WEIGHT_SPILL"], "0")
        args_no_spill = fast_weight_kv_args("strict", fail_closed_spill=False)
        self.assertIn("--no-fast-weight-spill", args_no_spill)


if __name__ == "__main__":
    unittest.main()
