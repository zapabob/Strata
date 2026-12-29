"""Offline Muse dispatch checks at the package, CLI and final child argv boundaries."""
import hashlib
import io
import json
import os
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest.mock import Mock, patch

from serve import server
from strata_cli.launch import runner, settings
from strata_control import engine_component as ec, shape_engine as shapes

PREFIX = ["--family", "muse-glimmer", "--glimmer-image"]


class GlimmerDispatch(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.main = self.package("strata-engine", "0.20.0", "strata.exe", self.root)
        self.old = self.package("strata-glimmer", "0.19.0", "strata-glimmer.exe", shapes.root("glimmer", self.root))
        self.saved = {"arch": "muse-glimmer", "exe": "component:strata-glimmer", "backend": "cuda",
                      "args": ["--model", "Muse-Glimmer.gguf", "--ctx", "4096"]}
        self.receipt = "strata-glimmer 0.20.0 (muse-glimmer)\n"
        self.available = "qwen4exp muse-glimmer"
        self.secondary = self.available
        self.mock(ec, "components_dir", return_value=self.root)
        self.real_resolve = ec.resolve
        self.resolve = self.mock(ec, "resolve", side_effect=self.choose)
        self.run = self.mock(subprocess, "run", side_effect=self.probe)
        self.mock(server, "end_leftover_engines")
        self.mock(server, "engine_nice", return_value=0)

    def mock(self, obj, name, **kwargs):
        p = patch.object(obj, name, **kwargs)
        self.addCleanup(p.stop)
        return p.start()

    @staticmethod
    def package(component, version, name, root):
        folder = root / "engine" / (version + "-windows-x86_64-cuda-cuda13")
        folder.mkdir(parents=True)
        exe = folder / name
        exe.write_bytes(b"test")
        exe.chmod(0o755)
        item = Mock(id=component, version=version, platform="windows-x86_64", backend="cuda", root=folder, exe=exe)
        item.files = ()
        item.to_dict.return_value = dict(id=component, version=version, entrypoint=name)
        return item

    def choose(self, root, **opts):
        if opts.get("component_id", ec.COMPONENT_ID) == ec.COMPONENT_ID:
            if self.main is None:
                raise ec.EngineMissing("no common engine")
            return self.main
        if self.old is None:
            raise ec.EngineMissing("no standalone engine")
        return self.old

    def probe(self, cmd, **kwargs):
        self.assertEqual(cmd[0], str(self.main.exe))
        replies = {("--families",): self.available, ("--family", "muse-glimmer", "--families"): self.secondary,
                   (*PREFIX, "--version"): self.receipt}
        return subprocess.CompletedProcess(cmd, 0, replies[tuple(cmd[1:])])

    def argv(self, cfg):
        loaded = server.with_component_engine(cfg)
        proc = Mock(pid=12345, stdin=io.StringIO(), stdout=io.StringIO("INFO arch=muse-glimmer batch_slots=1\nREADY 4096 stop\n"))
        proc.poll.return_value = None
        with patch.object(server, "popen", return_value=proc) as spawn:
            engine = server.start_engine_or_fallback(loaded, loaded["exe"], None, {}, False, None)
            engine.close()
        spawn.assert_called_once()
        return spawn.call_args.args[1]

    def test_saved_profile_and_cli_select_image_protocol_even_without_a_projector(self):
        for picture in ([], ["--mmproj", "vision.gguf", "--vision-mode", "cpu"]):
            base = dict(self.saved, args=self.saved["args"] + picture)
            cli = runner.derive_config(base, settings.LaunchSettings(family="glimmer"), bool_flags=frozenset(), gpus=[0])
            for cfg in (base, cli):
                with self.subTest(image=bool(picture), cli=cfg is cli):
                    args = self.argv(cfg)
                    self.assertEqual(args[:5], [str(self.main.exe), *PREFIX, "--serve"])
                    self.assertEqual(args.count("--mmproj"), int(bool(picture)))
                    self.assertIn("Muse-Glimmer.gguf", args)
            self.assertEqual(base["exe"], "component:strata-glimmer")
        self.assertEqual(self.run.call_count, 3)
        self.assertTrue(all(call.kwargs["full"] for call in self.resolve.call_args_list))

    def test_shape_only_and_generic_references_keep_glimmer(self):
        for ref in ("component:strata-glimmer", "component:strata-engine"):
            cfg = {"exe": ref, "backend": "cuda", "args": self.saved["args"]}
            server._autocorrect_shape_config(cfg)
            self.assertEqual(self.argv(cfg)[:5], [str(self.main.exe), *PREFIX, "--serve"])
        self.assertEqual(ec.reference_arch("component:strata-glimmer"), "muse-glimmer")

    def test_legacy_and_explicit_programs_do_not_use_the_shared_image_selector(self):
        research = str(self.root / "strata-muse-glimmer.exe")
        self.assertEqual(self.argv(dict(self.saved, exe=research))[:2], [research, "--serve"])
        self.assertEqual(self.argv(dict(self.saved, exe=str(self.old.exe)))[:2], [str(self.old.exe), "--serve"])
        self.run.assert_not_called()
        self.main = None
        self.assertEqual(self.argv(self.saved)[:2], [str(self.old.exe), "--serve"])

    def test_research_only_device_syntax_keeps_the_original_family_protocol(self):
        for selection in (["--device", "0"], ["--gpu", "1"], ["--gpus", "0,1"], ["--gpus", "0000:04:00.0"],
                          ["--ram-budget-mib", "512"], ["--julietta-draft", "fixture.jtd1"], ["--muse-log-pages", "2"]):
            cfg = dict(self.saved, exe="component:strata-engine", args=self.saved["args"] + selection)
            self.assertEqual(self.argv(cfg), [str(self.main.exe), *PREFIX[:2], "--serve", *cfg["args"]])

    def test_shared_options_and_numeric_counts_do_not_switch_the_reader(self):
        for value in ("0", "1", "2"):
            self.assertFalse(ec.muse_research_args(["--ctx", "4096", "--gpus", value, "--qsa-index", "off"]))
        self.assertTrue(ec.muse_research_args(["--gpus=0000:04:00.0"]))
        self.assertTrue(ec.muse_research_args([], r"C:\models\STRATA-MUSE-GLIMMER.EXE"))
        self.assertFalse(ec.muse_research_args([], "strata-muse"))

    def test_cli_neutral_defaults_keep_research_ordinals_and_never_add_image_flags(self):
        raw = [*self.saved["args"], "--gpus", "0,1", "--ram-budget-mib", "1024"]
        source = dict(self.saved, args=raw)
        choices = settings.LaunchSettings(family="glimmer", parallel=1, kv="auto", drafting="off")
        cfg = runner.derive_config(source, choices, bool_flags=frozenset(), gpus=[0, 1])
        self.assertEqual(self.argv(cfg), [str(self.main.exe), *PREFIX[:2], "--serve", *raw])
        self.assertEqual(source["args"], raw)
        for opts in (dict(parallel=2), dict(kv="fp16"), dict(vision="cpu"), dict(drafting="dflash2"),
                     dict(glimmer_lookahead="muse"), dict(glimmer_resident_kv="all")):
            with self.subTest(opts=opts), self.assertRaises(ValueError):
                runner.apply_choices(source, settings.LaunchSettings(family="glimmer", **opts))

    def test_saved_lookahead_off_is_inert_only_for_research(self):
        raw = [*self.saved["args"], "--gpu", "0"]
        source = dict(self.saved, args=raw, glimmer_lookahead="off")
        self.assertEqual(self.argv(source), [str(self.main.exe), *PREFIX[:2], "--serve", *raw])
        choices = settings.LaunchSettings(family="glimmer")
        cfg = runner.derive_config(source, choices, bool_flags=frozenset())
        self.assertEqual(self.argv(cfg), self.argv(source))
        image = server.engine_args(dict(self.saved, glimmer_lookahead="off"), str(self.main.exe))
        self.assertEqual(image[-2:], ["--glimmer-lookahead", "off"])
        with self.assertRaisesRegex(ValueError, "selector"):
            self.argv(dict(source, args=[*raw, "--glimmer-lookahead", "off"]))

    def test_mixed_readers_rejected_before_an_engine_starts(self):
        for flag in sorted(ec.GLIMMER_IMAGE_FLAGS):
            with self.subTest(flag=flag), self.assertRaisesRegex(ValueError, "selector"):
                ec.check_muse_reader(["--device", "0", flag])
        for flag in sorted(ec.MUSE_RESEARCH_FLAGS):
            with self.subTest(flag=flag), self.assertRaisesRegex(ValueError, "selector"):
                ec.check_muse_reader([flag, "--glimmer-image"])
        with self.assertRaisesRegex(ValueError, "selector"):
            self.argv(dict(self.saved, args=["--device", "0", "--parallel", "1"]))
        with self.assertRaisesRegex(ValueError, "selector"):
            self.argv(dict(self.saved, exe="strata-muse-glimmer.exe", args=["--kv", "auto"]))
        with self.assertRaisesRegex(ValueError, "selector"):
            self.argv(dict(self.saved, user_args=["--gpu", "2"]))
        with self.assertRaisesRegex(ValueError, "slot-cache"):
            self.argv(dict(self.saved, args=["--device", "0"], slot_cache_mib=64))

    def test_image_gpu_count_tracks_reselection_without_layer_split(self):
        cfg = dict(self.saved, args=self.saved["args"] + ["--gpus", "2", "--tp", "auto"])
        runner.apply_cards(cfg, [1])
        self.assertNotIn("--gpus", cfg["args"])
        self.assertEqual(cfg["gpu"], 1)
        self.assertEqual(self.argv(cfg)[:5], [str(self.main.exe), *PREFIX, "--serve"])
        for cards in ([1, 0], {"gpu": [0, 1], "gpu_roles": {"1": "main", "0": "helper"}}):
            runner.apply_cards(cfg, cards)
            self.assertNotIn("layer_split", cfg)
            self.assertEqual(cfg["gpu"], [1, 0])
            self.assertEqual(cfg["args"].count("--gpus"), 1)
            self.assertEqual(cfg["args"][cfg["args"].index("--gpus")+1], "2")
            self.assertEqual(cfg["args"][cfg["args"].index("--tp")+1], "auto")
        with self.assertRaisesRegex(ValueError, "two GPUs"):
            runner.apply_cards(cfg, [0, 1, 2])

    def test_old_or_research_only_build_preserves_installed_standalone(self):
        self.receipt = "strata-muse-glimmer 0.20.0\n"
        self.assertEqual(self.argv(self.saved)[:2], [str(self.old.exe), "--serve"])

    def test_mismatched_family_advertisement_never_probes_the_image_handler(self):
        self.secondary = "qwen4exp"
        self.assertEqual(self.argv(self.saved)[:2], [str(self.old.exe), "--serve"])
        self.assertEqual(self.run.call_count, 2)

    def test_duplicate_and_conflicting_selectors(self):
        cfg = dict(self.saved, args=PREFIX + self.saved["args"] + ["--family=muse-glimmer", "--glimmer-image"])
        self.assertEqual(self.argv(cfg), [str(self.main.exe), *PREFIX, "--serve", *self.saved["args"]])
        for bad in (["--family"], ["--family", "glm54"], ["--family=hy4"], ["--glimmer-image=0"]):
            with self.subTest(bad=bad), self.assertRaisesRegex(ValueError, "selector"):
                self.argv(dict(self.saved, args=self.saved["args"] + bad))

    def test_shape_report_and_offline_automatic_launch_prefer_the_same_package(self):
        from strata_control import updater
        with patch.object(shapes, "installed_shapes", return_value=["glimmer"]), \
                patch.object(shapes, "installed", return_value=[self.old]), \
                patch.object(updater, "open_feed", side_effect=AssertionError("unexpected download")):
            row = shapes.status(self.root)[0]
            self.assertTrue(row["usable"] and row["glimmer_image"])
            self.assertEqual(row["engine"]["version"], "0.20.0")
            self.assertEqual(row["installed"][0]["version"], "0.19.0")
            for automatic in (False, True):
                self.assertEqual(shapes.ensure("glimmer", "offline", components=self.root,
                                               hardware={"backend": "cuda"}, automatic=automatic), self.main.exe)

    def test_verified_component_tree_and_common_only_status(self):
        # Real manifest parsing, file integrity, logical GPU compatibility and resolution.
        # The driver and the child processes remain fixtures.
        self.resolve.side_effect = self.real_resolve
        self.mock(ec, "detect_backend", return_value=("cuda", "fixture"))
        self.mock(ec, "host_platform", return_value="windows-x86_64")
        self.mock(ec, "cuda_archs_present", return_value=["sm_86", "sm_120"])
        self.mock(ec, "nvidia_driver_version", return_value="999.0")
        self.mock(ec, "cached_notice", return_value=None)
        self.mock(ec, "app_offers", return_value=None)

        def place(item):
            entry = {"path": item.exe.name, "bytes": item.exe.stat().st_size,
                     "sha256": hashlib.sha256(item.exe.read_bytes()).hexdigest()}
            dll = item.root / "helper.dll"
            dll.write_bytes(b"fake-library")
            library = {"path": dll.name, "bytes": dll.stat().st_size, "sha256": hashlib.sha256(dll.read_bytes()).hexdigest()}
            body = dict(item.to_dict(), schema_version=1, platform=item.platform, backend=item.backend,
                        files=[entry, library], cuda_archs=["sm_86", "sm_120"])
            if item.id == "strata-glimmer":
                body["shape"] = "glimmer"
            (item.root / ec.MANIFEST).write_text(json.dumps(body), encoding="utf-8")

        place(self.main)
        status = ec.status(self.root, backend="cuda")
        row = next(r for r in status["shapes"] if r["shape"] == "glimmer")
        self.assertTrue(row["glimmer_image"])
        self.assertEqual(row["installed"], [])
        self.assertEqual(row["engine"]["id"], "strata-engine")
        with patch.object(ec, "_hash_settled", wraps=ec._hash_settled) as hashed:
            self.assertTrue(ec.status(self.root, backend="cuda")["shapes"][0]["glimmer_image"])
            hashed.assert_not_called()
            self.assertEqual(self.run.call_count, 3)
            library = self.main.root / "helper.dll"
            stamp = library.stat().st_mtime_ns + 2_000_000_000
            os.utime(library, ns=(stamp, stamp))
            self.assertTrue(ec.status(self.root, backend="cuda")["shapes"][0]["glimmer_image"])
            self.assertEqual(hashed.call_count, 2)
            self.assertEqual(self.run.call_count, 6)
            place(self.old)
            self.assertEqual(self.argv(self.saved)[:5], [str(self.main.exe), *PREFIX, "--serve"])
            self.assertEqual(hashed.call_count, 4)
        self.assertEqual(shapes.find("glimmer", self.root, backend="cuda", allow_unified=False).exe, self.old.exe)
        state = shapes.root("glimmer", self.root) / ec.UPDATE_STATE
        state.parent.mkdir(exist_ok=True)
        state.write_text(json.dumps({"engine": {"pinned": self.old.root.name}}), encoding="utf-8")
        self.assertEqual(self.argv(self.saved)[:2], [str(self.old.exe), "--serve"])
        self.assertTrue(self.main.exe.is_file())
        state.write_text("{}", encoding="utf-8")
        library.write_bytes(b"same-size!!!")
        with self.assertRaises(ec.EngineIntegrityError):
            shapes.find("glimmer", self.root, backend="cuda")
        self.assertEqual(self.run.call_count, 6)

    def test_lazy_restart_and_user_selectors(self):
        cfg = dict(self.saved, user_args=["--family", "muse-glimmer", "--glimmer-image", "--serve"])
        loaded = server.with_component_engine(cfg)
        engine = server.start_engine_or_fallback(loaded, loaded["exe"], None, {}, True, None)

        def child(*a, **kw):
            proc = Mock(pid=12345, stdin=io.StringIO(), stdout=io.StringIO("INFO arch=muse-glimmer batch_slots=1\nREADY 4096 stop\n"))
            proc.poll.return_value = None
            return proc

        with patch.object(server, "popen", side_effect=child) as spawn:
            try:
                engine.restart(tries=1)
                engine.restart(tries=1)
                self.assertEqual(spawn.call_count, 2)
                for call in spawn.call_args_list:
                    self.assertEqual(call.args[1], [str(self.main.exe), *PREFIX, "--serve", *self.saved["args"]])
            finally:
                engine.close()
        with self.assertRaisesRegex(ValueError, "selector"):
            self.argv(dict(self.saved, user_args=["--family", "hy4"]))
        with self.assertRaisesRegex(ValueError, "selector"):
            self.argv(dict(self.saved, user_args=["--device", "1"]))

    def test_research_ordinal_list_in_saved_shape_routes_to_the_research_handler(self):
        cfg = dict(self.saved, args=self.saved["args"] + ["--gpus", "0,1"])
        self.assertEqual(self.argv(cfg), [str(self.main.exe), *PREFIX[:2], "--serve", *cfg["args"]])

    def test_image_probe_failure_and_file_replacement(self):
        expected = [str(self.old.exe), "--serve"]
        self.receipt = "unrelated 0.20.0"
        self.assertEqual(self.argv(self.saved)[:2], expected)
        self.main.exe.write_bytes(b"replacement")
        self.receipt = "strata-glimmer 0.20.0 (muse-glimmer)"
        self.assertEqual(self.argv(self.saved)[:5], [str(self.main.exe), *PREFIX, "--serve"])
        self.assertEqual(self.run.call_count, 6)
        self.main.exe.write_bytes(b"another replacement")
        self.run.side_effect = subprocess.TimeoutExpired("probe", 10)
        self.assertEqual(self.argv(self.saved)[:2], expected)

    def test_version_boundary_and_integrity_failure(self):
        self.main.version = "0.19.0"
        self.assertEqual(self.argv(self.saved)[:2], [str(self.old.exe), "--serve"])
        self.run.assert_not_called()
        self.resolve.side_effect = ec.EngineIntegrityError("failed integrity check")
        with self.assertRaises(ec.EngineIntegrityError):
            shapes.find("glimmer", self.root)
        self.run.assert_not_called()

    def test_tokenizer_export_goes_to_the_image_handler(self):
        model = self.root / "Muse-Glimmer.gguf"
        model.write_bytes(b"fixture only")
        target = self.root / "tokenizer"
        target.mkdir()

        def exported(cmd, **kwargs):
            if "--export-tokenizer" in cmd:
                self.assertEqual(cmd, [str(self.main.exe), *PREFIX, "--export-tokenizer", str(model), str(target)])
                (target / "vocab.json").write_text("{}", encoding="utf-8")
                return subprocess.CompletedProcess(cmd, 0, "")
            return self.probe(cmd, **kwargs)

        self.run.side_effect = exported
        self.assertTrue(server._ensure_shape_tokenizer(dict(self.saved, args=["--model", str(model)]), target))
        self.assertTrue((target / "vocab.json").is_file())
