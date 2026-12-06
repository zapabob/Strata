"""Drive the ShinkaEvolve campaign for the three engine-phase kernel tasks.

One phase = one independent evolution run with its own results directory, task system
message and initial program (initial-<phase>.py copied to <results>/<phase>/initial.py).

    py -3 research/engine-phases/campaign.py --phase all \
        --results-dir H:/Strata/shinka/engine-phases-run-20261206 \
        --num-generations 8 --islands 1

Note vs the rope-mixed template: this ShinkaEvolve copy's `EvolutionRunner.run()` takes no
arguments (the template passed kwargs that would TypeError), and the local scheduler
launches evals with bare `python`, which on this PC resolves to a broken WindowsApps
store stub - so the real Python 3.12 directory is prepended to PATH for the child jobs.
"""
from __future__ import annotations

import argparse
import os
import shutil
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parent.parent
SHINKA = Path(r"C:\Users\downl\Desktop\ShinkaEvolve-OSINT-main\ShinkaEvolve-OSINT-main")
REAL_PYTHON_DIR = r"C:\Users\downl\AppData\Local\Programs\Python\Python312"

PHASES = ("prefill", "decode", "output")

COMMON_GATE = """GATE (fixed; enforced by the harness on BOTH cards - RTX 5060 Ti sm_120 and
RTX 3080 sm_86 - over every shape, over the whole output buffer):
"""

TASK_SYS_MSGS = {
    "prefill": COMMON_GATE + """  the shipped S-family GEMV accumulates serially inside one thread; any candidate that
  parallelises the row reduction reorders float additions, which rounds differently, so the
  gate is a TIGHT TOLERANCE, not bit-exact: every element must satisfy
      |cand - ref| <= 1e-4 + 1e-5 * |ref|      (atol 1e-4, rtol 1e-5)
  A candidate that misses the gate on any shape on either card scores 0. Never weaken the
  arithmetic: no fast-math, no fp16/bf16 accumulation, no changed decode values - change
  the WORK (vectorised nibble loads, warps cooperating per row, shared-memory staging,
  launch geometry), not the math.""",
    "decode": COMMON_GATE + """  the shipped warp kernel accumulates lane-strided with a shuffle tree; a candidate may
  reorder the accumulation, which rounds differently, so the gate is a TIGHT TOLERANCE,
  not bit-exact: every element must satisfy
      |cand - ref| <= 1e-4 + 1e-5 * |ref|      (atol 1e-4, rtol 1e-5)
  A candidate that misses the gate on any shape on either card scores 0. Never weaken the
  arithmetic: no fast-math, no fp16/bf16 accumulation (bf16->f32 decode stays an exact
  shift) - change the WORK (vectorised 32-bit loads of two bf16, several rows per warp,
  more warps per row, shared staging of x, launch geometry), not the math.""",
    "output": COMMON_GATE + """  the sampler's output is an integer TOKEN ID, so the gate is BIT-EXACT: every row of
  every scenario must produce the exact same token id as the shipped kernel, on both
  cards. The total order is fixed: strictly larger value wins, on equality the LOWEST
  index wins, NaN never wins, -inf never wins, no candidate at all answers 0; repeat
  penalty multiplies non-positive logits and divides positive ones, presence is a boolean,
  frequency is linear in the count. A candidate that returns any wrong id scores 0. Change
  the WORK (grid restructure, several blocks per token with an exact merge, float4 loads,
  fewer barriers), never the picked token.""",
}


def run_phase(phase: str, results_root: Path, num_generations: int, islands: int, models: str) -> None:
    results = results_root / phase
    results.mkdir(parents=True, exist_ok=True)
    # the framework reads the task's initial program and evaluator from the results directory
    shutil.copyfile(HERE / f"initial-{phase}.py", results / "initial.py")
    shutil.copyfile(HERE / "evaluate.py", results / "evaluate.py")

    from shinka.core import EvolutionConfig, EvolutionRunner
    from shinka.database.dbase import DatabaseConfig
    from shinka.launch.scheduler import LocalJobConfig

    os.environ.setdefault("ENGINE_PHASES_WORK", str(results_root.parent / "engine-phases-work"))

    evo = EvolutionConfig(
        num_generations=num_generations,
        max_parallel_jobs=1,                      # serial GPU: one card pair, one compile at a time
        language="python",
        llm_models=models.split(","),
        init_program_path=str(results / "initial.py"),
        results_dir=str(results),
        task_sys_msg=TASK_SYS_MSGS[phase],
        use_text_feedback=True,
    )
    # evaluate.py next to the copied initial program: the scheduler runs `python <eval>
    # --program_path <candidate> --results_dir <gen dir>` from the results directory
    job = LocalJobConfig(eval_program_path=str(results / "evaluate.py"), time="01:00:00")
    db = DatabaseConfig(db_path="evolution_db.sqlite", num_islands=islands, archive_size=40)
    runner = EvolutionRunner(evo_config=evo, job_config=job, db_config=db, verbose=True)
    runner.run()
    print(f"campaign finished: phase={phase} results={results}")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--phase", required=True, choices=(*PHASES, "all"))
    ap.add_argument("--results-dir", required=True)
    ap.add_argument("--num-generations", type=int, default=8)
    ap.add_argument("--islands", type=int, default=1)
    ap.add_argument("--models", default="gpt-5.4-mini,gpt-5.5")
    args = ap.parse_args()

    if not (SHINKA / "shinka" / "core" / "runner.py").exists():
        raise SystemExit(f"ShinkaEvolve not found at {SHINKA}")

    sys.path.insert(0, str(SHINKA))
    # The scheduler launches eval jobs with bare `python`, which on this PC resolves to the
    # broken WindowsApps store stub: put the real Python 3.12 first so child jobs work.
    os.environ["PATH"] = REAL_PYTHON_DIR + os.pathsep + os.environ.get("PATH", "")
    os.environ["PYTHONPATH"] = str(SHINKA) + os.pathsep + str(REPO) + os.pathsep + os.environ.get("PYTHONPATH", "")

    results_root = Path(args.results_dir)
    phases = PHASES if args.phase == "all" else (args.phase,)
    for phase in phases:
        run_phase(phase, results_root, args.num_generations, args.islands, args.models)
    print(f"campaign finished: phases={','.join(phases)} results={results_root}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
