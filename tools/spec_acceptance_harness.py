#!/usr/bin/env python3
"""Acceptance test harness for unified speculative decoding control (C99 GPUCC core + C++20).

Runs synthetic fixtures only. The C99 core uses the GPU compiler, the C++20
drivers use its host backend. VRAM is a point sample, not a peak measurement.
"""
from __future__ import annotations

import argparse
import json
import os
import re
import subprocess
import sys
import tempfile
import time
from pathlib import Path


def query_vram_mib() -> int | None:
    try:
        out = subprocess.check_output(
            ["nvidia-smi", "--query-gpu=memory.used", "--format=csv,noheader,nounits"],
            stderr=subprocess.DEVNULL,
            text=True,
            timeout=5,
        )
        vals = [int(line.strip()) for line in out.splitlines() if line.strip().isdigit()]
        return max(vals) if vals else None
    except Exception:
        return None


def find_vcvars64() -> Path | None:
    candidates = [
        Path(r"C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"),
        Path(r"C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"),
        Path(r"C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat"),
        Path(r"C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat"),
    ]
    for p in candidates:
        if p.exists():
            return p
    return None


def run_gpucc_suite(repo_root: Path, gpucc_exe: Path, out_dir: Path) -> dict:
    vcvars = find_vcvars64()
    if vcvars is None:
        raise RuntimeError("vcvars64.bat not found for MSVC x64 toolchain")
    if not gpucc_exe.exists():
        raise RuntimeError(f"gpucc executable not found: {gpucc_exe}")

    out_dir.mkdir(parents=True, exist_ok=True)
    inc = repo_root / "engine" / "include"
    core_c = repo_root / "engine" / "src" / "spec" / "unified_spec_core.c"
    unit_cpp = repo_root / "engine" / "src" / "spec" / "unified_spec_test.cpp"
    acc_cpp = repo_root / "engine" / "src" / "spec" / "unified_spec_acceptance_test.cpp"

    core_obj = out_dir / "unified_spec_core.obj"
    unit_exe = out_dir / "unified_spec_test.exe"
    acc_exe = out_dir / "unified_spec_acceptance_test.exe"

    bat_path = out_dir / "gpucc_build.bat"
    bat_lines = [
        "@echo off",
        f'call "{vcvars}" >nul || exit /b 1',
        f'"{gpucc_exe}" --profile -c -I "{inc}" "{core_c}" -o "{core_obj}" || exit /b 1',
        f'"{gpucc_exe}" --cxx-backend=host -std=c++20 -I "{inc}" "{unit_cpp}" "{core_obj}" -o "{unit_exe}" || exit /b 1',
        f'"{gpucc_exe}" --cxx-backend=host -std=c++20 -I "{inc}" "{acc_cpp}" "{core_obj}" -o "{acc_exe}" || exit /b 1',
    ]
    bat_path.write_text("\r\n".join(bat_lines) + "\r\n", encoding="utf-8")
    t0 = time.perf_counter()
    build_proc = subprocess.run(["cmd.exe", "/c", str(bat_path)], capture_output=True, text=True, check=False)
    build_s = time.perf_counter() - t0
    if build_proc.returncode != 0:
        raise RuntimeError(f"GPUCC build failed:\n{build_proc.stdout}\n{build_proc.stderr}")

    unit_proc = subprocess.run([str(unit_exe)], capture_output=True, text=True, check=False)
    acc_proc = subprocess.run([str(acc_exe)], capture_output=True, text=True, check=False)

    acc_json = {}
    for line in acc_proc.stdout.splitlines():
        line = line.strip()
        if line.startswith("{") and line.endswith("}"):
            acc_json = json.loads(line)

    gpu_ms_match = re.search(r"GPU_Total=([0-9.]+)ms", build_proc.stdout)
    return {
        "gpucc_exe": str(gpucc_exe),
        "build_seconds": round(build_s, 3),
        "gpucc_c99_gpu_total_ms": float(gpu_ms_match.group(1)) if gpu_ms_match else None,
        "unit_test_passed": unit_proc.returncode == 0,
        "unit_test_stdout": unit_proc.stdout.strip(),
        "acceptance_test_passed": acc_proc.returncode == 0,
        "acceptance_metrics": acc_json,
        "vram_mib_snapshot": query_vram_mib(),
    }


def main() -> int:
    parser = argparse.ArgumentParser(description="Unified Speculative Decoding Acceptance Harness")
    parser.add_argument("--repo-root", type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument("--gpucc", type=Path, default=Path(os.environ.get("GPUCC_EXECUTABLE", str(Path(__file__).resolve().parents[2] / "gpucc/build-win/verify-v025/bin/gpucc.exe"))))
    parser.add_argument("--out-json", type=Path, default=None)
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix="strata_unified_spec_") as tmp:
        result = run_gpucc_suite(args.repo_root, args.gpucc, Path(tmp))

    report = json.dumps(result, indent=2, ensure_ascii=False)
    if args.out_json is not None:
        args.out_json.parent.mkdir(parents=True, exist_ok=True)
        args.out_json.write_text(report + "\n", encoding="utf-8")
    print(report)
    ok = result["unit_test_passed"] and result["acceptance_test_passed"] and result["acceptance_metrics"].get("failures") == 0
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
