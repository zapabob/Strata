"""Keep the two DeepSeek layouts and per-family context estimates distinct."""
from pathlib import Path
from types import SimpleNamespace
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

import setup
from strata_cli.launch.screens import ContextScreen
from strata_cli.launch.settings import LaunchSettings


class SetupLayouts(unittest.TestCase):
    def test_direct_folder_and_pack_folder_are_distinct(self):
        with tempfile.TemporaryDirectory() as base:
            a = SimpleNamespace(models_dir=base, gguf_dir=None)
            fam = setup.MULTI_FILE_FAMILIES["deepseek41"]
            self.assertEqual(setup.dsv41_folder(a), Path(base) / "deepseek41")
            self.assertEqual(setup.dsv41_folder(a, fam, "pack", "UD-Q8_K_XL"), Path(base) / "pack")
            a.gguf_dir = str(Path(base) / "direct.gguf")
            Path(a.gguf_dir).touch()
            self.assertEqual(setup.dsv41_folder(a), Path(base))

    def test_match_the_pinned_build_not_just_the_family(self):
        for model in setup.MULTI_FILE_MODELS:
            self.assertTrue(setup.dsv41_pack_requested("deepseek41", model), model)
            self.assertFalse(setup.dsv41_pack_requested("glimmer", model), model)
        for model in (None, *setup.dsv41_family.BUILDS):
            self.assertFalse(setup.dsv41_pack_requested("deepseek41", model), model)

    def test_1214_skips_pack_specific_card_arguments(self):
        a = SimpleNamespace(model=setup.dsv41_family.DEFAULT_BUILD)
        args = (a, "deepseek41", {}, False, [], 13, False, 8080, 64, None)
        with patch.object(setup, "install_dsv41_1214", return_value=37) as run:
            self.assertEqual(setup.install_dsv41(*args, all_cards=[{}]), 37)
            run.assert_called_once_with(*args)

    def test_direct_model_refuses_incompatible_pack_override(self):
        argv = ["setup.py", "--family", "deepseek41", "--model", setup.dsv41_family.DEFAULT_BUILD,
                "--dsv41-package", "unrelated.zip", "--yes"]
        with patch.object(sys, "argv", argv), patch.object(setup, "say") as say:
            self.assertEqual(setup.main(), 2)
            self.assertIn("--dsv41-package", say.call_args.args[0])

    def test_custom_file_selection(self):
        with tempfile.TemporaryDirectory() as base:
            path = Path(base) / "chosen.gguf"
            path.touch()
            for family in ("glimmer", "inkling-2-mini", "universal"):
                self.assertFalse(setup.custom_shard_file(family, path), family)
            self.assertTrue(setup.custom_shard_file("qwen", path))
            self.assertFalse(setup.custom_shard_file("qwen", path.parent))


class ContextEstimates(unittest.TestCase):
    def test_custom_size_and_presets_use_the_same_family_rule(self):
        for family, expected in (("glimmer", "+1.5 GB"), ("deepseek41", "")):
            with self.subTest(family=family):
                s = LaunchSettings(family=family, context=12345)
                menu, cat = Mock(), Mock()
                cat.contexts_for.return_value = [4096, 8192]
                cat.kv_gb.return_value = 1.5
                cat.strata.multi_family.return_value = family == "deepseek41"
                page = SimpleNamespace(ctx=SimpleNamespace(settings=s, catalog=cat), rec=8192,
                                       kv=lambda: "int8", query_one=lambda _: menu)
                ContextScreen.build(page)
                rows, selected = menu.set_items.call_args.args
                self.assertEqual(rows[selected].key, s.context)
                self.assertEqual([r.cells[2] for r in rows[:-1]], [expected] * 3)
                self.assertEqual(cat.kv_gb.call_count, 0 if family == "deepseek41" else 3)
