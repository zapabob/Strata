"""DECODE-phase kernel optimisation: the BF16 GEMV of Hakua's token-generation path.

Target: `engine/src/kernels/cuda/bf16_gemv.cu`'s `bf16_gemv_warp_kernel`, the kernel the
shipped `bf16_gemv()` entry launches whenever `n_out >= 64` (one warp per output row,
lanes striding the reduction axis, `f32_from_bf16` = bit-shift decode of every weight and
activation).  It runs at every decode step for every projection of every layer.

Real contract, taken from that kernel:
    y[o] = sum_i  f32_from_bf16(x[i]) * f32_from_bf16(w[o * n_in + i])
  * x, w are bf16 (uint16) buffers; bf16 -> f32 is an EXACT shift (low 16 bits zero), so
    every product is exact in fp32 and the only rounding is in the additions
  * n_out >= 64 (the shipped threshold; below it the engine ships the naive kernel),
    n_in is a multiple of 32 in every shape measured here

The task: make this faster on BOTH GPUs of this PC - RTX 5060 Ti (sm_120) and
RTX 3080 (sm_86) - while staying within a tight tolerance of the shipped kernel.  The
shipped kernel's accumulation order (lane-strided, warp-shuffle tree) may be reordered by
a candidate, which rounds differently, so the gate is a tight allclose rather than
bit-exact:

    every element:  |cand - ref| <= 1e-4 + 1e-5 * |ref|     (atol 1e-4, rtol 1e-5)

on BOTH cards, over the whole output buffer.  The harness additionally reports the raw
max absolute and max relative deviations.  A candidate that misses the gate scores 0.

The shipped kernel is compiled into the harness as the reference, and the initial program
below IS the shipped kernel, so the starting score is ~1.0 by construction; the campaign
beats it by changing the work, not the arithmetic: vectorised 2/4-wide bf16 loads (two
bf16 share one 32-bit read), several rows per warp, more warps per row, shared-memory
staging of x, launch geometry.

What the harness measures: the best-of-5 median kernel time over 200 launches on each
card, per shape, against the reference implementation (kept outside the candidate so a
candidate cannot move the goalposts).

    combined_score = geomean(speedup over shapes x both cards)
"""
from __future__ import annotations

# ---------------------------------------------------------------------------
# The candidate region: the shipped warp-per-row kernel plus its host launcher.
# This is the only region the evolution may change.  The contract is the HOST
# LAUNCHER SIGNATURE and its semantics (y[o] as above, for every o < n_out, all
# work on the given stream, no other visible side effects); kernel names, grid
# geometry and internal layout are the search space.
# ---------------------------------------------------------------------------
KERNEL = r"""
// EVOLVE-BLOCK-START
#include <cuda_fp16.h>
// The shipped kernel, verbatim from bf16_gemv.cu (f32_from_bf16 inlined: bf16 is the top
// half of an f32, so the decode is an exact shift; memcpy-of-bits == bit reinterpret).
__global__ void bf16_gemv_warp_kernel(const uint16_t* __restrict__ x, const uint16_t* __restrict__ w,
                                      float* __restrict__ y, long long n_in, long long n_out) {
    const int warps_per_block = (int) (blockDim.x >> 5);
    const long long o = (long long) blockIdx.x * warps_per_block + (threadIdx.x >> 5);
    if (o >= n_out) return;
    const int lane = threadIdx.x & 31;
    const uint16_t* row = w + o * n_in;
    float acc = 0.0f;
    for (long long i = lane; i < n_in; i += 32)
        acc += __uint_as_float(((uint32_t) x[i]) << 16) * __uint_as_float(((uint32_t) row[i]) << 16);
    for (int off = 16; off > 0; off >>= 1) acc += __shfl_down_sync(0xFFFFFFFFu, acc, off);
    if (lane == 0) y[o] = acc;
}

// The shipped launch: 256-thread blocks, 8 warps per block, one warp per row
// (the n_out >= 64 branch of bf16_gemv()).
void bf16_gemv_run(const uint16_t* x, const uint16_t* w, float* y, long long n_in, long long n_out,
                   cudaStream_t stream) {
    const int warps = 256 / 32;
    const unsigned grid = (unsigned) ((n_out + warps - 1) / warps);
    bf16_gemv_warp_kernel<<<grid, 256, 0, stream>>>(x, w, y, n_in, n_out);
}
// EVOLVE-BLOCK-END
"""

# The fixed benchmark driver: appended to the candidate source, so `bf16_gemv_run` is the
# contract a candidate must keep and `bf16_gemv_reference` is the goalpost.
# Precompiled before the candidate region: the candidate uses device intrinsics and
# stdint types, so the fixed headers must precede it in the concatenated source.
PREAMBLE = "#include <cuda_runtime.h>\n#include <cuda_fp16.h>\n#include <cstdint>\n#include <cstring>\n#include <cstdlib>\n"

HARNESS = r"""
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <cuda_runtime.h>

#define CHECK(x) do { cudaError_t e=(x); if(e!=cudaSuccess){ fprintf(stderr,"cuda: %s\n", cudaGetErrorString(e)); exit(2);} } while(0)

// The shipped warp kernel, verbatim: the reference every candidate is scored against.
__global__ void bf16_gemv_reference(const uint16_t* __restrict__ x, const uint16_t* __restrict__ w,
                                    float* __restrict__ y, long long n_in, long long n_out) {
    const int warps_per_block = (int) (blockDim.x >> 5);
    const long long o = (long long) blockIdx.x * warps_per_block + (threadIdx.x >> 5);
    if (o >= n_out) return;
    const int lane = threadIdx.x & 31;
    const uint16_t* row = w + o * n_in;
    float acc = 0.0f;
    for (long long i = lane; i < n_in; i += 32)
        acc += __uint_as_float(((uint32_t) x[i]) << 16) * __uint_as_float(((uint32_t) row[i]) << 16);
    for (int off = 16; off > 0; off >>= 1) acc += __shfl_down_sync(0xFFFFFFFFu, acc, off);
    if (lane == 0) y[o] = acc;
}

static void launch_reference(void* p);

struct Ctx { const uint16_t* x; const uint16_t* w; float* y; long long n_in; long long n_out; cudaStream_t s; };

static float timeit(void (*launch)(void*), void* arg, int iters) {
    cudaEvent_t a, b; CHECK(cudaEventCreate(&a)); CHECK(cudaEventCreate(&b));
    for (int i = 0; i < 20; ++i) launch(arg);                 // warm up
    CHECK(cudaDeviceSynchronize());
    float best = 1e30f;
    for (int rep = 0; rep < 5; ++rep) {
        CHECK(cudaEventRecord(a));
        for (int i = 0; i < iters; ++i) launch(arg);
        CHECK(cudaEventRecord(b));
        CHECK(cudaEventSynchronize(b));
        float ms = 0.f; CHECK(cudaEventElapsedTime(&ms, a, b));
        if (ms < best) best = ms;
    }
    cudaEventDestroy(a); cudaEventDestroy(b);
    return best;                                             // milliseconds for iters launches
}

static void launch_candidate(void* p) {
    Ctx* c = (Ctx*)p;
    bf16_gemv_run(c->x, c->w, c->y, c->n_in, c->n_out, (cudaStream_t) 0);
}
static void launch_reference(void* p) {
    Ctx* c = (Ctx*)p;
    const int warps = 256 / 32;
    const unsigned grid = (unsigned) ((c->n_out + warps - 1) / warps);
    bf16_gemv_reference<<<grid, 256, 0, (cudaStream_t) 0>>>(c->x, c->w, c->y, c->n_in, c->n_out);
}

// deterministic host bf16 (RNE) for data generation only
static uint16_t to_bf16(float f) {
    uint32_t i; memcpy(&i, &f, 4);
    if ((i & 0x7FFFFFFFu) > 0x7F800000u) return (uint16_t) ((i >> 16) | 64u);
    i = (i + ((i >> 16) & 1u) + 0x7FFFu) & 0xFFFF0000u;
    return (uint16_t) (i >> 16);
}

int main(int argc, char** argv) {
    const long long n_in   = argc > 1 ? atoll(argv[1]) : 2560;
    const long long n_out  = argc > 2 ? atoll(argv[2]) : 10240;
    const int iters        = argc > 3 ? atoi(argv[3]) : 200;

    std::vector<uint16_t> hx(n_in), hw((size_t) n_out * n_in);
    srand(1234);
    for (long long i = 0; i < n_in; ++i)
        hx[i] = to_bf16(((rand() / (float) RAND_MAX) * 2.f - 1.f) * 2.f);
    for (size_t i = 0; i < hw.size(); ++i)
        hw[i] = to_bf16(((rand() / (float) RAND_MAX) * 2.f - 1.f) * 0.25f);

    uint16_t *dx, *dw; float *dy, *dr;
    CHECK(cudaMalloc(&dx, hx.size() * sizeof(uint16_t)));
    CHECK(cudaMalloc(&dw, hw.size() * sizeof(uint16_t)));
    CHECK(cudaMalloc(&dy, (size_t) n_out * sizeof(float)));
    CHECK(cudaMalloc(&dr, (size_t) n_out * sizeof(float)));
    CHECK(cudaMemcpy(dx, hx.data(), hx.size() * sizeof(uint16_t), cudaMemcpyHostToDevice));
    CHECK(cudaMemcpy(dw, hw.data(), hw.size() * sizeof(uint16_t), cudaMemcpyHostToDevice));

    Ctx c{dx, dw, dy, n_in, n_out, 0};
    Ctx cref{dx, dw, dr, n_in, n_out, 0};

    // reference first, into dr
    launch_reference(&cref); CHECK(cudaDeviceSynchronize());
    std::vector<float> reference(n_out);
    CHECK(cudaMemcpy(reference.data(), dr, reference.size() * sizeof(float), cudaMemcpyDeviceToHost));

    const float t_cand = timeit(launch_candidate, &c, iters);
    const float t_ref  = timeit(launch_reference,  &cref, iters);

    CHECK(cudaDeviceSynchronize());
    std::vector<float> got(n_out);
    CHECK(cudaMemcpy(got.data(), dy, got.size() * sizeof(float), cudaMemcpyDeviceToHost));

    // tight gate: atol 1e-4, rtol 1e-5 (accumulation order may differ; raw maxima reported)
    size_t fails = 0; double max_abs = 0.0, max_rel = 0.0;
    for (long long o = 0; o < n_out; ++o) {
        const double r = reference[o], g = got[o];
        const double d = g > r ? g - r : r - g;
        if (d > max_abs) max_abs = d;
        const double rel = d / (r > 0 ? r : -r > 0 ? -r : 1e-300);
        if (rel > max_rel) max_rel = rel;
        if (d > 1e-4 + 1e-5 * (r > 0 ? r : -r)) ++fails;
    }
    const bool ok = (fails == 0);
    printf("{\"gate\": %s, \"fails\": %llu, \"max_abs\": %.9g, \"max_rel\": %.9g, "
           "\"cand_ms_per_%d\": %.6f, \"ref_ms_per_%d\": %.6f, \"speedup\": %.6f, "
           "\"n_in\": %lld, \"n_out\": %lld}\n",
           ok ? "true" : "false", (unsigned long long) fails, max_abs, max_rel,
           iters, t_cand, iters, t_ref, t_ref / t_cand, n_in, n_out);
    cudaFree(dx); cudaFree(dw); cudaFree(dy); cudaFree(dr);
    return ok ? 0 : 1;
}
"""

REFERENCE_NOTE = "reference = shipped bf16_gemv_warp_kernel + shipped launch (256 threads, warp/row)"

import json
import math
import os
import shutil
import subprocess
from pathlib import Path

CUDA = os.environ.get("CUDA_BIN", r"C:\Program Files\NVIDIA GPU Computing Toolkit\CUDA\v13.5\bin\nvcc.exe")
WORK = Path(os.environ.get("ENGINE_PHASES_WORK", "H:/Strata/shinka/engine-phases-work"))
# one fat binary, exactly the mixed build this PC ships: sm_86 (Ampere) + sm_120 (Blackwell)
ARCHES = ["--generate-code=arch=compute_86,code=sm_86",
          "--generate-code=arch=compute_120,code=sm_120"]
# decode-realistic GEMV shapes (n_in, n_out): hidden->QKV, ffn_down, small expert output
SHAPES = [(2560, 10240), (10240, 2560), (2560, 64)]
ITERATIONS = 200

VCVARS = os.environ.get(
    "VCVARS",
    r"C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat",
)


def _nvcc(args: list[str], work: Path) -> subprocess.CompletedProcess:
    """Run nvcc with the MSVC host compiler available (a plain shell has no cl.exe)."""
    if shutil.which("cl"):
        return subprocess.run([CUDA, *args], capture_output=True, text=True, timeout=1800)
    script = work / "_nvcc.cmd"
    quoted = " ".join(f'"{a}"' if (" " in a or a.startswith("--")) else a for a in args)
    script.write_text(
        "@echo off\r\n"
        f'call "{VCVARS}" >nul 2>&1\r\n'
        f'if errorlevel 1 exit /b 1\r\n'
        f'"{CUDA}" {quoted}\r\n'
        "exit /b %ERRORLEVEL%\r\n",
        encoding="utf-8",
    )
    return subprocess.run(["cmd", "/c", str(script)], capture_output=True, text=True, timeout=2400)


def _compile(source: str, work: Path) -> Path:
    work.mkdir(parents=True, exist_ok=True)
    cu = work / "bench.cu"
    cu.write_text(source, encoding="utf-8")
    exe = work / ("bench_" + __import__("hashlib").sha256(source.encode()).hexdigest()[:12] + ".exe")
    if not exe.exists():
        done = _nvcc(["-o", str(exe), "-std=c++20", "-O3", *ARCHES, str(cu)], work)
        if done.returncode != 0:
            raise RuntimeError("nvcc failed (rc=%s): %s" % (done.returncode, (done.stderr or done.stdout)[-2000:]))
    return exe


def _run(exe: Path, device: int, n_in: int, n_out: int) -> dict:
    env = dict(os.environ, CUDA_VISIBLE_DEVICES=str(device))
    out = subprocess.run([str(exe), str(n_in), str(n_out), str(ITERATIONS)],
                         capture_output=True, text=True, timeout=900, env=env)
    if out.returncode != 0:
        raise RuntimeError("benchmark failed: " + (out.stderr or out.stdout)[-2000:])
    return json.loads(out.stdout.strip().splitlines()[-1])


def run_experiment(seed: int = 42, **_):
    """Compile the candidate for both architectures, run it on both cards, check the gate."""
    work = WORK / f"decode-cand-{abs(hash(KERNEL)) % 10**12}"
    exe = _compile(PREAMBLE + KERNEL + HARNESS, work)
    result = {"speedups": {}, "gate": {}, "max_abs": {}, "max_rel": {}, "ms": {}}
    for n_in, n_out in SHAPES:
        # device 0 is the RTX 5060 Ti (sm_120), device 1 the RTX 3080 (sm_86)
        for name, device in (("rtx5060ti", 0), ("rtx3080", 1)):
            r = _run(exe, device, n_in, n_out)
            tag = f"{name}_in{n_in}_out{n_out}"
            result["speedups"][tag] = round(float(r["speedup"]), 6)
            result["gate"][tag] = bool(r["gate"])
            result["max_abs"][tag] = float(r["max_abs"])
            result["max_rel"][tag] = float(r["max_rel"])
            result["ms"][tag] = round(float(r[f"cand_ms_per_{ITERATIONS}"]), 5)
    geo = math.exp(sum(math.log(max(v, 1e-9)) for v in result["speedups"].values()) / len(result["speedups"]))
    result["geomean_speedup"] = round(geo, 6)
    result["gate_pass"] = all(result["gate"].values())
    result["reference"] = REFERENCE_NOTE
    return result


if __name__ == "__main__":
    print(json.dumps(run_experiment(), indent=1))
