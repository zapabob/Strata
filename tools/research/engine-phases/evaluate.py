"""ShinkaEvolve evaluator for the engine-phases kernel tasks (prefill / decode / output).

The framework runs:  python evaluate.py --program_path <candidate.py> --results_dir <dir>

Contract: write metrics.json / correct.json into the results dir; `combined_score` is the
score to maximise and correctness is the phase's gate against the shipped kernel:
  * prefill / decode: tight tolerance (atol 1e-4, rtol 1e-5) on both cards - accumulation
    order may change, the arithmetic must not
  * output: exact token ids on both cards (the sampler's output is an integer)
Every initial-<phase>.py reports `gate_pass` (all shapes, both cards) plus per-tag speedups.
"""
from __future__ import annotations

import argparse
import sys


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--program_path", required=True, help="the candidate program to evaluate")
    ap.add_argument("--results_dir", required=True, help="where metrics.json / correct.json go")
    args = ap.parse_args()

    from shinka.core.wrap_eval import run_shinka_eval

    def validate(result):
        if not isinstance(result, dict):
            return False, "no result dict"
        if not result.get("gate_pass"):
            bad = [k for k, v in result.get("gate", {}).items() if not v]
            return False, "gate failed (vs shipped kernel) on: " + (", ".join(bad) or "unknown")
        if not result.get("speedups"):
            return False, "no speedups measured"
        return True, None

    def aggregate(runs):
        geos = [r["geomean_speedup"] for r in runs if isinstance(r, dict) and "geomean_speedup" in r]
        score = sum(geos) / len(geos) if geos else 0.0
        # keep the first run's per-tag detail (per-GPU speedups, gate flags, ms) in metrics
        first = runs[0] if runs and isinstance(runs[0], dict) else {}
        detail = {k: first[k] for k in ("speedups", "gate", "ms", "geomean_speedup", "gate_pass") if k in first}
        return {
            "combined_score": round(score, 6),
            "best_geomean_speedup": round(max(geos), 6) if geos else 0.0,
            "num_runs": len(runs),
            "public": {"per_tag": detail.get("speedups", {}), "gate": detail.get("gate", {})},
            "private": {},
            "extra_data": detail,
        }

    metrics, correct, error = run_shinka_eval(
        program_path=args.program_path,
        results_dir=args.results_dir,
        experiment_fn_name="run_experiment",
        num_runs=1,
        validate_fn=validate,
        aggregate_metrics_fn=aggregate,
    )
    print(f"evaluate: score={metrics.get('combined_score')} correct={correct} error={error}")
    return 0 if correct else 1


if __name__ == "__main__":
    raise SystemExit(main())
