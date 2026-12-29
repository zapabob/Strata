"""Source, adapter and tokenizer-map selection at the common engine boundary."""
import argparse
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from serve import server
from strata_cli.launch import cmd, runner, settings
from strata_control import engram_bridge as bridge


class BridgeLaunch(unittest.TestCase):
    def setUp(self):
        env = patch.dict(os.environ, {key: "" for key in (
            "STRATA_DSV41_ENGRAM_DTYPE", "STRATA_MUSE_ENGRAM_CORR_FILE",
            "STRATA_MUSE_DSV41_SHARD3", "STRATA_MUSE_Q4D4_MAP")})
        env.start()
        self.addCleanup(env.stop)
        td = tempfile.TemporaryDirectory()
        self.addCleanup(td.cleanup)
        self.map = str(Path(td.name) / "表 A.q4d4")
        self.corr = str(Path(td.name) / "adapter B.gguf")
        self.q8 = str(Path(td.name) / "local.gguf_file")
        for p in (self.map, self.corr, self.q8):
            Path(p).touch()
        self.base = {"arch": "muse-glimmer", "family": "glimmer", "exe": "component:strata-glimmer",
                     "args": ["--model", "local.gguf", "--mmproj", "vision.gguf",
                              "--vision-mode", "cpu", "--parallel", "1", "--kv", "auto"]}
        self.parser = argparse.ArgumentParser()
        cmd.add_parsers(self.parser.add_subparsers())

    def choices(self, *args):
        parsed = self.parser.parse_args(["launch", "--family", "glimmer", "--plan", *args])
        choices, _ = cmd.settings_from_args(parsed)
        return settings.LaunchSettings.from_dict(choices.to_dict())

    def render(self, cfg):
        return server.engine_args(cfg, announce=False)

    def test_cli_desktop_and_preview(self):
        for dtype in ("hf-q8", "q8"):
            with self.subTest(dtype=dtype):
                options = ["--engram-dtype", dtype, "--engram-corr", self.corr, "--q4d4-map", self.map]
                if dtype == "q8":
                    options.extend(["--dsv41-shard3", self.q8])
                choices = self.choices(*options)
                shown = settings.flags_text(choices)
                self.assertIn('--q4d4-map "' + self.map + '"', shown)
                self.assertIn("--engram-dtype "+dtype, shown)
                # Saved local path is inert while HF is explicitly selected.
                gui = dict(self.base, dsv41_engram_dtype=dtype, dsv41_shard3=self.q8,
                           dsv41_engram_corr=self.corr, q4d4_map=self.map)
                engine = self.render(gui)
                self.assertEqual(engine, self.render(runner.apply_choices(self.base, choices)))
                self.assertEqual(engine, self.render(runner.derive_config(self.base, choices, bool_flags=frozenset())))
                self.assertEqual(engine[:len(self.base["args"])], self.base["args"])
                for flag, value in zip(options[::2], options[1::2]):
                    self.assertEqual(engine.count(flag), 1)
                    self.assertEqual(engine[engine.index(flag)+1], value)
                if dtype == "hf-q8":
                    self.assertNotIn(self.q8, engine)

    def test_reference_url_stays_pinned_and_the_engine_only_gets_a_selector(self):
        self.assertEqual(bridge.UNSLOTH_ENGRAM_Q8_URL,
                         "https://huggingface.co/unsloth/DeepSeek-V4.1-Flash-1214-GGUF/resolve/"
                         "d84dcdef7b153330554f89c54070152486b12b8f/engram/" + bridge.UNSLOTH_ENGRAM_Q8_FILENAME)
        model = ["--model", "fixture-1214.gguf"]
        args = bridge.launch_args({"arch": "deepseek41", "dsv41_engram_dtype": "hf-q8"}, model)
        self.assertEqual(args, [*model, "--engram", bridge.HF_Q8_SOURCE])

    def test_off_removes_stale_values_and_does_not_enable_network_from_env(self):
        with patch.dict(os.environ, {"STRATA_DSV41_ENGRAM_DTYPE": "hf-q8"}):
            self.assertEqual(self.render(self.base), self.base["args"])
        args = [*self.base["args"], "--engram-dtype", "hf-q8", "--engram-corr", self.corr,
                "--q4d4-map", self.map, "--dsv41-shard3", self.q8]
        self.assertEqual(self.render(dict(self.base, args=args, dsv41_engram_dtype="off")),
                         self.base["args"] + ["--engram-dtype", "off"])

    def test_required_files_and_conflicts(self):
        with self.assertRaises(ValueError):
            self.choices("--engram-dtype", "hf-q8", "--dsv41-shard3", self.q8)
        for change in (dict(dsv41_engram_dtype="hf-q8"), dict(dsv41_engram_dtype="zz"),
                       dict(dsv41_engram_dtype="hf-q8", dsv41_engram_corr=self.corr, q4d4_map=self.map+".missing"),
                       dict(dsv41_engram_dtype="q8", dsv41_engram_corr=self.corr, dsv41_shard3=bridge.HF_Q8_SOURCE),
                       dict(dsv41_engram_dtype="bf16", dsv41_engram_corr=self.corr, dsv41_shard3=self.q8)):
            with self.subTest(change=change), self.assertRaises(ValueError):
                self.render(dict(self.base, **change))
        for argv in (["--q4d4-map"], ["--engram-corr", "A", "--engram-corr", "B"]):
            with self.assertRaises(ValueError):
                bridge.launch_args(self.base, argv)

    def test_local_ple_compatibility(self):
        for family in ("glm54", "qwen4", "q4_lite"):
            cfg = dict(arch=family, dsv41_engram_dtype="q8", dsv41_shard3=self.q8)
            local = bridge.launch_args(cfg, ["--model", "m.gguf"])
            self.assertEqual(local.count("--ngram-table"), 1)
            self.assertEqual(bridge.launch_args(cfg, local), local)
            with self.assertRaisesRegex(ValueError, "local"):
                bridge.launch_args(dict(cfg, dsv41_engram_dtype="hf-q8"), [])

    def test_muse_engram_rejects_unsafe_shared_histories(self):
        for dtype in ("hf-q8", "q8"):
            cfg = dict(self.base, dsv41_engram_dtype=dtype, dsv41_shard3=self.q8, dsv41_engram_corr=self.corr)
            for flags in (["--batch", "2"], ["--parallel", "2"], ["--parallel=2"], ["--slot-cache-mib", "32"]):
                with self.subTest(dtype=dtype, flags=flags), self.assertRaises(ValueError):
                    self.render(dict(cfg, args=self.base["args"] + flags))
            self.assertIn("--engram-dtype", self.render(dict(cfg, args=self.base["args"] + ["--gpus", "2"])))
        with self.assertRaisesRegex(ValueError, "--parallel 1"):
            self.render(dict(self.base, args=["--gpus", "2", "--parallel", "2"]))
        self.assertIn("--parallel", self.render(dict(self.base, dsv41_engram_dtype="off", args=["--parallel", "2"])))

    def test_startup_must_be_acknowledged(self):
        args = ["--engram-dtype", "hf-q8", "--q4d4-map", self.map]
        ack = dict(engram_hf=1, engram_corr="1", q4d4_ranked=1)
        bridge.confirm_loaded(args, ack)
        for key in ack:
            with self.assertRaises(ValueError):
                bridge.confirm_loaded(args, dict(ack, **{key: 0}))
        with self.assertRaises(ValueError):
            bridge.confirm_loaded(["--engram-dtype", "off"], ack)

    def test_deepseek41_native_and_unsupported(self):
        args = ["--model", "x.gguf", "--engram", "old.gguf_file"]
        cfg = dict(arch="deepseek41", dsv41_engram_dtype="hf-q8")
        result = bridge.launch_args(cfg, args)
        self.assertEqual(result, args[:-1] + [bridge.HF_Q8_SOURCE])
        bridge.confirm_loaded(result, {"engram_hf": "1"})
        with self.assertRaises(ValueError):
            bridge.confirm_loaded(result, {})
        for argv in (result, ["--engram="+bridge.HF_Q8_SOURCE]):
            with self.assertRaises(ValueError):
                bridge.launch_args({"arch": "deepseek41"}, argv)
        with self.assertRaises(ValueError):
            bridge.launch_args(cfg, ["--pack", "x"])
        with self.assertRaises(ValueError):
            bridge.launch_args(dict(cfg, arch="other"), args)
        with self.assertRaises(ValueError):
            bridge.launch_args(dict(cfg, _qwen4_split=True), args)


if __name__ == "__main__":
    unittest.main()
