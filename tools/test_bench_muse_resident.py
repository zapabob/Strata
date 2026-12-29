"""CPU-only assertions for Muse sparse versus dense measurement files."""
from __future__ import annotations

import contextlib
import io
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import unittest
from unittest.mock import patch

# Match the command-line import path even under tools/check from terminal/.
with patch.object(sys, "path", [str(Path(__file__).resolve().parent), *sys.path]):
    import bench_muse_resident as bench


def result(name, ids, speed=10):
    return dict(id=name, gen_ids=ids, nan=False, drafts_offered=0, drafts_accepted=0,
                muse_offered=0, muse_accepted=0, muse_rounds=0, suffix_prewarmed=False,
                pp_tok_s=speed*10, decode_tok_s=speed)


class ResidentBench(unittest.TestCase):
    def setUp(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dest, self.ref = Path(tmp.name)/"rotate256", Path(tmp.name)/"off"
        self.dest.mkdir()
        self.ref.mkdir()
        self.jobs = [dict(id="warm", prompt_ids=[4, 5], gen=3)]
        self.jobs.extend(dict(id=f"ja-{i}", prompt_ids=[1, 2], gen=3) for i in range(1, 4))
        for job, ids, speed in zip(self.jobs, ([9], [1, 2, 3], [1, 4, 3], [1, 2]), (999, 12, 9, 10)):
            name = job["id"]
            bench.write_json(self.dest / (name+".gen.json"), result(name, ids, speed))
            bench.write_json(self.ref / (name+".gen.json"), result(name, [1, 2, 3]))

    def summary(self, compare=True):
        with contextlib.redirect_stdout(io.StringIO()):
            return bench.summarize(["ja"], self.jobs, self.dest, self.ref if compare else None)["ja"]

    def test_differences_include_shorter_sequence_and_exclude_warmup(self):
        row = self.summary()
        self.assertEqual(row["first_diff"], [None, 1, 2])
        self.assertEqual(row["repeat_diff"], [None, 1, 2])
        self.assertEqual(row["tokens"], [3, 3, 2])
        self.assertEqual(row["reference_tokens"], [3, 3, 3])
        self.assertEqual(row["decode_tok_s"], [9, 10, 12])
        self.assertEqual(row["pp_tok_s"], [90, 100, 120])
        self.assertEqual(row["compared_ids"], [3, 3, 3])
        self.assertEqual(row["matching_ids"], [3, 2, 2])
        self.assertEqual(row["matches"], [True, False, False])

    def test_single_policy_does_not_claim_comparison(self):
        row = self.summary(False)
        self.assertIsNone(row["matches"])
        self.assertIsNone(row["first_diff"])
        self.assertIsNone(row["reference_tokens"])
        self.assertEqual(row["repeat_diff"], [None, 1, 2])

    def test_unusable_files_never_pass_as_dense_or_sparse(self):
        for folder in (self.ref, self.dest):
            path = folder / "ja-2.gen.json"
            valid = result("ja-2", [1, 2, 3])
            for bad in (dict(id="other"), dict(nan=True), dict(gen_ids=[True]), dict(gen_ids=[]),
                        dict(gen_ids=[1, 2, 3, 4]), dict(gen_ids=[202048]), dict(gen_ids=[-1]),
                        dict(gen_ids="123"), dict(decode_tok_s=float("nan")), dict(pp_tok_s=True),
                        dict(pp_tok_s=0), dict(drafts_offered=1), dict(muse_accepted=2),
                        dict(suffix_prewarmed=True)):
                with self.subTest(folder=folder.name, bad=bad):
                    bench.write_json(path, {**valid, **bad})
                    with self.assertRaises(RuntimeError):
                        self.summary()
            bench.write_json(path, valid)

    def test_jobs_reverse_trials_and_check_whole_prompt_including_warmup(self):
        args = SimpleNamespace(cases="wrap,rotation", trials=2, ctx=8192)
        def sample(ja=(1, 2), cap=96):
            with patch.object(bench, "load_inputs", return_value={"ja": (list(ja), 64),
                              "cold": ([2]*3139, cap)}):
                return bench.samples(args)
        names, jobs = sample()
        self.assertEqual(names, ["wrap", "rotation"])
        self.assertEqual([j["id"] for j in jobs], ["warm", "wrap-1", "rotation-1", "rotation-2", "wrap-2"])
        self.assertEqual([len(job["prompt_ids"]) for job in jobs], [2, 2040, 6259, 6259, 2040])
        with self.assertRaises(RuntimeError):
            sample(ja=(False,))
        args.cases = "cold"
        with self.assertRaises(RuntimeError):
            sample(cap=-1)
        for bad in ("cold,cold", "unknown", "rotation"):
            with self.subTest(bad=bad), self.assertRaises(RuntimeError):
                args.cases, args.ctx = bad, 4096
                sample()


if __name__ == "__main__":
    unittest.main()
