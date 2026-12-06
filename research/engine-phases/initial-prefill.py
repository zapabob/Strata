"""PREFILL-phase kernel optimisation: the S-family quantized GEMV of Hakua's prompt path.

Target: `engine/src/kernels/cuda/s_gemv.cu`'s `s_gemv_kernel<CODE_BITS>`, the prompt-side
GEMV the shipped `s_gemv()` entry launches (128-thread blocks, ONE THREAD per output row,
dequantize-on-the-fly, FP32 accumulation inside the row, no vector loads - the file's own
header calls it "naive per the phase rule").  This task instantiates the dominant real
form: CODE_BITS=4, the non-linear IQ4_NL codebook, 32-element groups, no offset.

Real contract, taken from that kernel:
    y[o] = sum_i  tbl_iq4nl[code(o,i)] * scale[o * (n_in/32) + i/32] * fp16_to_f32(x[i])
  * `codes` hold two 4-bit codes per byte, low nibble first: code(o,i) is nibble i of row o
  * `tbl_iq4nl` = {-127,-104,-83,-65,-49,-35,-22,-10, 1,13,25,38,53,69,89,113} (signed char)
  * `scales` hold n_in/32 floats per row; x is IEEE FP16 (uint16)
  * n_in is a multiple of 32 and of 2 (nibble packing) in every shape measured here

The task: make this faster on BOTH GPUs of this PC - RTX 5060 Ti (sm_120) and
RTX 3080 (sm_86) - while staying within a tight tolerance of the shipped kernel.  The
shipped kernel accumulates serially inside one thread; any candidate that parallelises
the row reduction reorders float additions, which rounds differently, so the gate is a
tight allclose rather than bit-exact:

    every element:  |cand - ref| <= 1e-4 + 1e-5 * |ref|     (atol 1e-4, rtol 1e-5)

on BOTH cards, over the whole output buffer.  The harness additionally reports the raw
max absolute and max relative deviations.  A candidate that misses the gate scores 0.

The shipped kernel is compiled into the harness as the reference, and the initial program
below IS the shipped kernel, so the starting score is ~1.0 by construction; the campaign
beats it by changing the work: warps cooperating per row with a shuffle reduction,
vectorised 4-byte code loads (eight nibbles at once), shared-memory staging of scales/x,
several rows per block, wider blocks.

What the harness measures: the best-of-5 median kernel time over 200 launches on each
card, per shape, against the reference implementation (kept outside the candidate so a
candidate cannot move the goalposts).

    combined_score = geomean(speedup over shapes x both cards)
"""
from __future__ import annotations

# ---------------------------------------------------------------------------
# The candidate region: the shipped kernel plus its host launcher.  This is the only
# region the evolution may change.  The contract is the HOST LAUNCHER SIGNATURE and its
# semantics (y[o] as above for every o < n_out, all work on the given stream, no other
# visible side effects); kernel names, grid geometry and internal layout are the search
# space.  The form (code_bits=4, IQ4_NL, group 32, no offset) is FIXED.
# ---------------------------------------------------------------------------
KERNEL = r"""
// EVOLVE-BLOCK-START
#include <cuda_fp16.h>
// The shipped kernel, verbatim from s_gemv.cu (instantiated at CODE_BITS=4, Iq4Nl,
// group_elems=32, has_offset=0 - the launcher never passes an offset and the form is fixed).
__constant__ signed char kIq4Nl[16] = {-127, -104, -83, -65, -49, -35, -22, -10,
                                       1,   13,   25,  38,  53,  69,  89,  113};

__device__ __forceinline__ float decode_tbl(int code, const signed char* tbl) {
    return (float) tbl[code & 0x0F];
}

__global__ void s_gemv_kernel(const uint16_t* __restrict__ x, const uint8_t* __restrict__ codes,
                              const float* __restrict__ scales, float* __restrict__ y,
                              long long n_in, long long n_out) {
    // THE CODEBOOK, IN SHARED MEMORY - 16 bytes, loaded once per block.  THE LOAD AND THE
    // BARRIER COME BEFORE THE EARLY RETURN, as in the shipped kernel.
    __shared__ signed char s_iq4nl[16];
    if (threadIdx.x < 16) s_iq4nl[threadIdx.x] = kIq4Nl[threadIdx.x];
    __syncthreads();
    const long long o = (long long) blockIdx.x * blockDim.x + threadIdx.x;
    if (o >= n_out) return;

    constexpr int PER_BYTE = 2;                    // 8 / CODE_BITS for CODE_BITS=4
    const long long n_groups = n_in / 32;          // group_elems = 32
    const long long codes_per_row = n_in / PER_BYTE;
    const uint8_t* c = codes + o * codes_per_row;
    const float* s = scales + o * n_groups;

    float acc = 0.0f;
    for (long long g = 0; g < n_groups; ++g) {
        const float d = s[g];
        const long long base = g * 32;
        for (int j = 0; j < 32; ++j) {
            const long long i = base + j;
            const int code = (c[i / PER_BYTE] >> ((int) (i % PER_BYTE) * 4)) & 0xF;
            acc += decode_tbl(code, s_iq4nl) * d * __half2float(__ushort_as_half(x[i]));
        }
    }
    y[o] = acc;
}

// The shipped launch: 128-thread blocks, one thread per output row (the body of s_gemv()).
void s_gemv_run(const uint16_t* x, const uint8_t* codes, const float* scales, float* y,
                long long n_in, long long n_out, cudaStream_t stream) {
    const int threads = 128;
    const long long blocks = (n_out + threads - 1) / threads;
    s_gemv_kernel<<<(unsigned) blocks, threads, 0, stream>>>(x, codes, scales, y, n_in, n_out);
}
// EVOLVE-BLOCK-END
"""

# The fixed benchmark driver: appended to the candidate source, so `s_gemv_run` is the
# contract a candidate must keep and `s_gemv_reference` is the goalpost.
# Precompiled before the candidate region: the candidate uses device intrinsics and
# stdint types, so the fixed headers must precede it in the concatenated source.
PREAMBLE = "#include <cuda_runtime.h>\n#include <cuda_fp16.h>\n#include <cstdint>\n#include <cstring>\n#include <cstdlib>\n"

HARNESS = r"""
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <cuda_runtime.h>
#include <cuda_fp16.h>

#define CHECK(x) do { cudaError_t e=(x); if(e!=cudaSuccess){ fprintf(stderr,"cuda: %s\n", cudaGetErrorString(e)); exit(2);} } while(0)

// The shipped kernel, verbatim: the reference every candidate is scored against.
__constant__ signed char kIq4NlRef[16] = {-127, -104, -83, -65, -49, -35, -22, -10,
                                          1,   13,   25,  38,  53,  69,  89,  113};

__global__ void s_gemv_reference(const uint16_t* __restrict__ x, const uint8_t* __restrict__ codes,
                                 const float* __restrict__ scales, float* __restrict__ y,
                                 long long n_in, long long n_out) {
    __shared__ signed char s_iq4nl[16];
    if (threadIdx.x < 16) s_iq4nl[threadIdx.x] = kIq4NlRef[threadIdx.x];
    __syncthreads();
    const long long o = (long long) blockIdx.x * blockDim.x + threadIdx.x;
    if (o >= n_out) return;

    constexpr int PER_BYTE = 2;
    const long long n_groups = n_in / 32;
    const long long codes_per_row = n_in / PER_BYTE;
    const uint8_t* c = codes + o * codes_per_row;
    const float* s = scales + o * n_groups;

    float acc = 0.0f;
    for (long long g = 0; g < n_groups; ++g) {
        const float d = s[g];
        const long long base = g * 32;
        for (int j = 0; j < 32; ++j) {
            const long long i = base + j;
            const int code = (c[i / PER_BYTE] >> ((int) (i % PER_BYTE) * 4)) & 0xF;
            acc += (float) s_iq4nl[code & 0x0F] * d * __half2float(__ushort_as_half(x[i]));
        }
    }
    y[o] = acc;
}

struct Ctx { const uint16_t* x; const uint8_t* codes; const float* scales; float* y;
             long long n_in; long long n_out; };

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
    s_gemv_run(c->x, c->codes, c->scales, c->y, c->n_in, c->n_out, (cudaStream_t) 0);
}
static void launch_reference(void* p) {
    Ctx* c = (Ctx*)p;
    const int threads = 128;
    const long long blocks = (c->n_out + threads - 1) / threads;
    s_gemv_reference<<<(unsigned) blocks, threads, 0, (cudaStream_t) 0>>>(
        c->x, c->codes, c->scales, c->y, c->n_in, c->n_out);
}

// deterministic host fp16 (RNE) for data generation only
static uint16_t to_f16(float f) {
    uint32_t i; memcpy(&i, &f, 4);
    const uint32_t sign = (i >> 16) & 0x8000u;
    int32_t exp = (int32_t) ((i >> 23) & 0xFFu) - 127 + 15;
    uint32_t man = i & 0x7FFFFFu;
    if (((i >> 23) & 0xFFu) == 0xFF) return (uint16_t) (sign | 0x7C00u | (man ? 0x200u : 0u));
    if (exp >= 0x1F) return (uint16_t) (sign | 0x7C00u);
    if (exp <= 0) {                                       // subnormal or zero
        if (exp < -10) return (uint16_t) sign;
        man |= 0x800000u;
        const int shift = 14 - exp;
        const uint32_t half = man >> shift;
        const uint32_t rem = man & ((1u << shift) - 1u);
        const uint32_t mid = 1u << (shift - 1);
        return (uint16_t) (sign | (half + (rem > mid || (rem == mid && (half & 1u)) ? 1u : 0u)));
    }
    const uint32_t half = (uint32_t) exp << 10 | (man >> 13);
    const uint32_t rem = man & 0x1FFFu;
    return (uint16_t) (sign | half + (rem > 0x1000u || (rem == 0x1000u && (half & 1u)) ? 1u : 0u));
}

int main(int argc, char** argv) {
    const long long n_in   = argc > 1 ? atoll(argv[1]) : 10240;
    const long long n_out  = argc > 2 ? atoll(argv[2]) : 2560;
    const int iters        = argc > 3 ? atoi(argv[3]) : 200;

    const long long n_groups = n_in / 32;
    const long long codes_per_row = n_in / 2;
    std::vector<uint16_t> hx(n_in);
    std::vector<uint8_t> hc((size_t) n_out * codes_per_row);
    std::vector<float> hs((size_t) n_out * n_groups);
    srand(1234);
    for (long long i = 0; i < n_in; ++i)
        hx[i] = to_f16(((rand() / (float) RAND_MAX) * 2.f - 1.f) * 2.f);
    for (size_t i = 0; i < hc.size(); ++i) {
        const uint8_t lo = (uint8_t) (rand() & 0xF);
        const uint8_t hi = (uint8_t) (rand() & 0xF);
        hc[i] = (uint8_t) (lo | (hi << 4));
    }
    for (size_t i = 0; i < hs.size(); ++i)
        hs[i] = 0.001f + (rand() / (float) RAND_MAX) * 0.05f;

    uint16_t* dx; uint8_t* dc; float *ds, *dy, *dr;
    CHECK(cudaMalloc(&dx, hx.size() * sizeof(uint16_t)));
    CHECK(cudaMalloc(&dc, hc.size()));
    CHECK(cudaMalloc(&ds, hs.size() * sizeof(float)));
    CHECK(cudaMalloc(&dy, (size_t) n_out * sizeof(float)));
    CHECK(cudaMalloc(&dr, (size_t) n_out * sizeof(float)));
    CHECK(cudaMemcpy(dx, hx.data(), hx.size() * sizeof(uint16_t), cudaMemcpyHostToDevice));
    CHECK(cudaMemcpy(dc, hc.data(), hc.size(), cudaMemcpyHostToDevice));
    CHECK(cudaMemcpy(ds, hs.data(), hs.size() * sizeof(float), cudaMemcpyHostToDevice));

    Ctx c{dx, dc, ds, dy, n_in, n_out};
    Ctx cref{dx, dc, ds, dr, n_in, n_out};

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
    cudaFree(dx); cudaFree(dc); cudaFree(ds); cudaFree(dy); cudaFree(dr);
    return ok ? 0 : 1;
}
"""

REFERENCE_NOTE = "reference = shipped s_gemv_kernel<4, Iq4Nl, group 32, no offset> + shipped launch (128 threads, thread/row)"

import json
import math
import os
import shutil
import subprocess
from pathlib import Path

CUDA = os.environ.get("CUDA_BIN", r"C:\Program Files\NVIDIA GPU Computing Toolkit\CUDA\v13.5\bin\nvcc.exe")
WORK = Path(os.environ.get("ENGINE_PHASES_WORK", "H:/Strata/shinka/engine-phases-work"))
ARCHES = ["--generate-code=arch=compute_86,code=sm_86",
          "--generate-code=arch=compute_120,code=sm_120"]
# prompt-realistic GEMV shapes (n_in, n_out): attn_qkv, gate/up, a wide ffn
SHAPES = [(10240, 2560), (2560, 640), (20480, 5120)]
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
    work = WORK / f"prefill-cand-{abs(hash(KERNEL)) % 10**12}"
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
