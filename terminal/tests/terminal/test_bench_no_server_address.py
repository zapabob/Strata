"""#5369 (port part): `strata bench run` that finds no server names the address it asked, and for a profile the way to the one that serves: a model
started with strata launch has its own profile (launch-<preset>, with the launch's port), or the profile's port can be set. (The profile made from
setup's installed run config keeps setup's port 8080 on purpose: a launch's --port lives in its own launch config.)"""

from __future__ import annotations

import tempfile
import unittest
from contextlib import nullcontext
from pathlib import Path
from unittest import mock

from strata_cli import bench_standard as B, cli
from strata_control.profiles import ProfileError


class Silent:
    root = "http://127.0.0.1:8080"

    def get(self, path, timeout=10):
        return None


class NoServer(unittest.TestCase):
    def test_the_words(self):
        self.assertEqual(B.no_server_text("http://127.0.0.1:8080"), "No Strata server answers at http://127.0.0.1:8080.")
        self.assertEqual(B.no_server_text("http://127.0.0.1:8080", "bench1"),
                         "No Strata server answers at http://127.0.0.1:8080 (this profile's address). If you started the model with strata launch, "
                         "use its profile launch-<preset> (see strata profile list), or set the port: strata profile set bench1 port=N.")

    def test_the_run_refuses_with_the_address(self):
        with tempfile.TemporaryDirectory() as tmp:
            with self.assertRaises(ProfileError) as cm:
                B.run(Silent(), Path(tmp) / "out", profile="bench1")
        self.assertEqual(cm.exception.exit_code, 5)
        self.assertIn("http://127.0.0.1:8080 (this profile's address)", str(cm.exception))
        self.assertIn("strata profile set bench1 port=N", str(cm.exception))

    def test_the_command_passes_the_profile(self):
        for options, mode, hash_model in (([], "strata", True), (["--engine", "other", "--skip-model-hash"], "other", False)):
            with self.subTest(mode=mode):
                raw = ["bench", "run", "--profile", "bench1", *options]
                args = cli.parser().parse_args(raw)
                args.raw_argv = raw
                plan = {"effective": {"host": "127.0.0.1", "port": 8080}}
                with (
                    mock.patch.dict("os.environ", {"STRATA_API_KEY": ""}),
                    mock.patch.object(cli, "_source", return_value=(None, {"id": "bench1"}, None, {})),
                    mock.patch.object(cli, "_launch_plan", return_value=(plan, None)),
                    mock.patch("strata_control.benchmarking.benchmark_lease", return_value=nullcontext()),
                    mock.patch.object(B.Target, "get", return_value={"ok": True}),
                    mock.patch.object(B, "run", side_effect=ProfileError("stopped at run", 5)) as run,
                    self.assertRaisesRegex(ProfileError, "stopped at run"),
                ):
                    cli._bench_standard(args, machine=True)
                run.assert_called_once()
                self.assertEqual(run.call_args.kwargs["profile"], "bench1")
                self.assertIs(run.call_args.kwargs["hash_model"], hash_model)
                self.assertEqual(run.call_args.kwargs["engine_mode"], mode)


if __name__ == "__main__":
    unittest.main()
