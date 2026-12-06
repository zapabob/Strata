"""OUTPUT-phase kernel optimisation: the greedy argmax sampler of Hakua's sampling path.

Target: `engine/src/kernels/cuda/sampler.cu`'s `sampler_greedy_kernel` - the plain argmax
the shipped `sample_tokens()` launches as one block per token with 1,024 threads over the
vocabulary, with the repeat/frequency/presence penalties applied through a shared-memory
membership bitmap over the recent-token history.  It runs at every decode step and every
draft/verify pick.

Real contract, taken from that kernel (n_vocab ~ 248,320 for the engine's model packs):
    out[t] = the index v maximising  apply_penalties(l[v], count_in_history(v))
  * repeat penalty MULTIPLIES non-positive logits and DIVIDES positive ones; presence is a
    boolean, frequency linear in the count; logit_bias (when present) is added BEFORE penalties
  * the total order is FIXED: a candidate wins only with a strictly larger value; on
    equality the LOWEST index wins; NaN never wins a `>`; -inf never wins; if no candidate
    exists at all the answer is 0
  * the history is a per-row tail window of the most recent ids (here 64); ids outside
    [0, n_vocab) are never candidates

The task: make this faster on BOTH GPUs of this PC - RTX 5060 Ti (sm_120) and
RTX 3080 (sm_86) - while producing the EXACT same token ids as the shipped kernel.  The
output is an integer token id, so this gate is BIT-EXACT by nature: every row of every
scenario must match the reference id exactly, on both cards.  The harness additionally
cross-checks the reference against a host-side oracle that replays the total order
definition above serially; the reference itself must agree with it.

The shipped kernel is compiled into the harness as the reference, and the initial program
below IS the shipped kernel (kernel + shipped launch), so the starting score is ~1.0 by
construction.  Unlike the GEMV phases, the launch configuration IS part of the search
space here (the engine itself built a multi-CTA variant of this kernel for sm_90+): a
candidate may restructure the grid, use several blocks per token with a merge step,
vectorise the logits into float4 loads, or specialise the reduction - as long as every
token id matches exactly.

What the harness measures: the best-of-5 median kernel time over 200 launches on each
card, per scenario (n_tokens 1 = the decode call, 8 = a verify window), against the
reference implementation (kept outside the candidate so a candidate cannot move the
goalposts).

    combined_score = geomean(speedup over scenarios x both cards)
"""
from __future__ import annotations

# ---------------------------------------------------------------------------
# The candidate region: the shipped kernel plus its host launcher.  This is the only
# region the evolution may change.  The contract is the HOST LAUNCHER SIGNATURE and its
# semantics: fill out[0..n_tokens) with the argmax token ids under the total order above,
# all work on the given stream, no other visible side effects.  `SamplerParams` (defined
# in the fixed harness below) and the scenario are fixed; kernels, grid geometry, merges
# and internal layout are the search space.
# ---------------------------------------------------------------------------
KERNEL = r"""
// EVOLVE-BLOCK-START
__device__ __forceinline__ int history_count(const int* __restrict__ h, int n, int v) {
    int c = 0;
    for (int i = 0; i < n; ++i) if (h[i] == v) ++c;
    return c;
}

__device__ __forceinline__ float apply_penalties(float logit, int count, const SamplerParams& p) {
    if (count <= 0) return logit;
    if (logit <= 0.0f) logit *= p.penalty_repeat;
    else               logit /= p.penalty_repeat;
    logit -= (float) count * p.penalty_freq + (count > 0 ? 1.0f : 0.0f) * p.penalty_present;
    return logit;
}

// The shipped kernel, verbatim from sampler.cu (SamplerParams is the minimal fixed struct).
__global__ void sampler_greedy_kernel(const float* __restrict__ logits, int n_vocab,
                                      const int* __restrict__ history, int history_len, const SamplerParams p,
                                      int pmin, int plen, int* __restrict__ out) {
    const int t = blockIdx.x;
    const float* l = logits + (size_t) t * n_vocab;
    (void) pmin;
    const int* hrow = history ? history + (size_t) t * history_len : nullptr;
    int hlen = 0;
    if (hrow) {
        hlen = plen < history_len ? plen : history_len;
        if (hlen < 0) hlen = 0;
        hrow += history_len - hlen;          // the window is the TAIL
    }

    // PENALTY MEMBERSHIP AS A BITMAP: O(1) membership test; only the hits pay the count scan.
    extern __shared__ unsigned int penal_bits[];
    const int bits_words = (int) ((n_vocab + 31) / 32);
    const bool use_bits = hrow != nullptr && hlen > 0 && bits_words > 0;
    if (use_bits) {
        for (int w = threadIdx.x; w < bits_words; w += blockDim.x) penal_bits[w] = 0u;
        __syncthreads();
        for (int i = threadIdx.x; i < hlen; i += blockDim.x)
            if (hrow[i] >= 0 && hrow[i] < n_vocab)
                atomicOr(&penal_bits[hrow[i] >> 5], 1u << (hrow[i] & 31));
        __syncthreads();
    }
    auto hit_count = [&](int v) -> int {
        if (!use_bits || !(penal_bits[v >> 5] & (1u << (v & 31)))) return 0;
        return history_count(hrow, hlen, v);
    };

    // `n_vocab` is the "no candidate" index: it loses every comparison to a real one.
    float bv = __int_as_float(0xff800000);   // -inf
    int best = n_vocab;
    for (int v = threadIdx.x; v < n_vocab; v += blockDim.x) {
        const float s = apply_penalties(p.logit_bias ? l[v] + p.logit_bias[v] : l[v], hit_count(v), p);
        if (s > bv) { bv = s; best = v; }
    }
    for (int off = 16; off > 0; off >>= 1) {
        const float ov = __shfl_down_sync(0xFFFFFFFFu, bv, off);
        const int oi = __shfl_down_sync(0xFFFFFFFFu, best, off);
        if (ov > bv || (ov == bv && oi < best)) { bv = ov; best = oi; }
    }
    __shared__ float sv[32];
    __shared__ int si[32];
    const int warp = (int) (threadIdx.x >> 5), lane = (int) (threadIdx.x & 31);
    if (lane == 0) { sv[warp] = bv; si[warp] = best; }
    __syncthreads();
    if (warp == 0) {
        const int nw = (int) ((blockDim.x + 31) >> 5);
        float wv = lane < nw ? sv[lane] : __int_as_float(0xff800000);
        int wi = lane < nw ? si[lane] : n_vocab;
        for (int off = 16; off > 0; off >>= 1) {
            const float ov = __shfl_down_sync(0xFFFFFFFFu, wv, off);
            const int oi = __shfl_down_sync(0xFFFFFFFFu, wi, off);
            if (ov > wv || (ov == wv && oi < wi)) { wv = ov; wi = oi; }
        }
        // A tie between two `-inf` candidates leaves `wi == n_vocab`, and the serial version answered 0.
        if (lane == 0) out[t] = (wi < n_vocab) ? wi : 0;
    }
}

// The shipped launch: one block per token, 1,024 threads, the penalty bitmap in dynamic
// shared memory (the body of sample_tokens() for the greedy-with-penalties path).
void sample_pick(const float* logits, int n_vocab, int n_tokens, const int* history, int history_len,
                 SamplerParams p, int pmin, int plen, int* out, cudaStream_t stream) {
    const int gthreads = 1024;
    const unsigned shmem = (history != nullptr && history_len > 0 && plen > 0)
                               ? (unsigned) ((n_vocab + 31) / 32) * sizeof(unsigned)
                               : 0;
    sampler_greedy_kernel<<<(unsigned) n_tokens, gthreads, shmem, stream>>>(
        logits, n_vocab, history, history_len, p, pmin, plen, out);
}
// EVOLVE-BLOCK-END
"""

# The fixed benchmark driver: appended to the candidate source, so `sample_pick` is the
# contract a candidate must keep and `sampler_greedy_reference` is the goalpost.  The host
# oracle replays the total order definition; the reference must agree with it.
# Precompiled before the candidate region: the candidate uses device intrinsics and the
# fixed params struct, so they must precede it in the concatenated source.
PREAMBLE = r"""
#include <cuda_runtime.h>
#include <cstdint>
#include <cstdlib>

// The fixed scenario parameters (the fields the shipped kernel reads; logit_bias is the
// optional pre-penalty addend; the scenario here leaves it null).
struct SamplerParams {
    float penalty_repeat = 1.0f;
    float penalty_freq = 0.0f;
    float penalty_present = 0.0f;
    const float* logit_bias = nullptr;
};
"""

HARNESS = r"""
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <vector>
#include <cuda_runtime.h>

#define CHECK(x) do { cudaError_t e=(x); if(e!=cudaSuccess){ fprintf(stderr,"cuda: %s\n", cudaGetErrorString(e)); exit(2);} } while(0)

// The shipped kernel, verbatim: the reference every candidate is scored against.
__device__ __forceinline__ int ref_history_count(const int* __restrict__ h, int n, int v) {
    int c = 0;
    for (int i = 0; i < n; ++i) if (h[i] == v) ++c;
    return c;
}
__device__ __forceinline__ float ref_apply_penalties(float logit, int count, const SamplerParams& p) {
    if (count <= 0) return logit;
    if (logit <= 0.0f) logit *= p.penalty_repeat;
    else               logit /= p.penalty_repeat;
    logit -= (float) count * p.penalty_freq + (count > 0 ? 1.0f : 0.0f) * p.penalty_present;
    return logit;
}
__global__ void sampler_greedy_reference(const float* __restrict__ logits, int n_vocab,
                                         const int* __restrict__ history, int history_len, const SamplerParams p,
                                         int pmin, int plen, int* __restrict__ out) {
    const int t = blockIdx.x;
    const float* l = logits + (size_t) t * n_vocab;
    (void) pmin;
    const int* hrow = history ? history + (size_t) t * history_len : nullptr;
    int hlen = 0;
    if (hrow) {
        hlen = plen < history_len ? plen : history_len;
        if (hlen < 0) hlen = 0;
        hrow += history_len - hlen;
    }
    extern __shared__ unsigned int penal_bits[];
    const int bits_words = (int) ((n_vocab + 31) / 32);
    const bool use_bits = hrow != nullptr && hlen > 0 && bits_words > 0;
    if (use_bits) {
        for (int w = threadIdx.x; w < bits_words; w += blockDim.x) penal_bits[w] = 0u;
        __syncthreads();
        for (int i = threadIdx.x; i < hlen; i += blockDim.x)
            if (hrow[i] >= 0 && hrow[i] < n_vocab)
                atomicOr(&penal_bits[hrow[i] >> 5], 1u << (hrow[i] & 31));
        __syncthreads();
    }
    auto hit_count = [&](int v) -> int {
        if (!use_bits || !(penal_bits[v >> 5] & (1u << (v & 31)))) return 0;
        return ref_history_count(hrow, hlen, v);
    };
    float bv = __int_as_float(0xff800000);
    int best = n_vocab;
    for (int v = threadIdx.x; v < n_vocab; v += blockDim.x) {
        const float s = ref_apply_penalties(p.logit_bias ? l[v] + p.logit_bias[v] : l[v], hit_count(v), p);
        if (s > bv) { bv = s; best = v; }
    }
    for (int off = 16; off > 0; off >>= 1) {
        const float ov = __shfl_down_sync(0xFFFFFFFFu, bv, off);
        const int oi = __shfl_down_sync(0xFFFFFFFFu, best, off);
        if (ov > bv || (ov == bv && oi < best)) { bv = ov; best = oi; }
    }
    __shared__ float sv[32];
    __shared__ int si[32];
    const int warp = (int) (threadIdx.x >> 5), lane = (int) (threadIdx.x & 31);
    if (lane == 0) { sv[warp] = bv; si[warp] = best; }
    __syncthreads();
    if (warp == 0) {
        const int nw = (int) ((blockDim.x + 31) >> 5);
        float wv = lane < nw ? sv[lane] : __int_as_float(0xff800000);
        int wi = lane < nw ? si[lane] : n_vocab;
        for (int off = 16; off > 0; off >>= 1) {
            const float ov = __shfl_down_sync(0xFFFFFFFFu, wv, off);
            const int oi = __shfl_down_sync(0xFFFFFFFFu, wi, off);
            if (ov > wv || (ov == wv && oi < wi)) { wv = ov; wi = oi; }
        }
        if (lane == 0) out[t] = (wi < n_vocab) ? wi : 0;
    }
}

// Host oracle: the total order definition, replayed serially.  NaN never wins, -inf never
// wins, ties go to the LOWEST index, no candidate at all answers 0.
static int oracle_row(const float* l, int n_vocab, const int* hrow, int hlen, SamplerParams p) {
    auto count_of = [&](int v) {
        int c = 0;
        for (int i = 0; i < hlen; ++i) if (hrow[i] == v) ++c;
        return c;
    };
    float bv = -INFINITY; int best = n_vocab;
    for (int v = 0; v < n_vocab; ++v) {
        if (std::isnan(l[v])) continue;                 // NaN never wins a `>`
        const int c = count_of(v);
        float s = l[v];
        if (c > 0) {
            if (s <= 0.0f) s *= p.penalty_repeat; else s /= p.penalty_repeat;
            s -= (float) c * p.penalty_freq + (c > 0 ? 1.0f : 0.0f) * p.penalty_present;
        }
        if (s > bv) { bv = s; best = v; }
    }
    return (best < n_vocab) ? best : 0;
}

struct Ctx { const float* logits; int n_vocab; int n_tokens; const int* history; int history_len;
             SamplerParams p; int* out; };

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
    sample_pick(c->logits, c->n_vocab, c->n_tokens, c->history, c->history_len, c->p, 64, 64,
                c->out, (cudaStream_t) 0);
}
static void launch_reference(void* p) {
    Ctx* c = (Ctx*)p;
    const unsigned shmem = (unsigned) ((c->n_vocab + 31) / 32) * sizeof(unsigned);
    sampler_greedy_reference<<<(unsigned) c->n_tokens, 1024, shmem, (cudaStream_t) 0>>>(
        c->logits, c->n_vocab, c->history, c->history_len, c->p, 64, 64, c->out);
}

int main(int argc, char** argv) {
    const int n_vocab = argc > 1 ? atoi(argv[1]) : 248320;
    const int n_tokens = argc > 2 ? atoi(argv[2]) : 1;
    const int iters = argc > 3 ? atoi(argv[3]) : 200;
    const int history_len = 64;

    // Deterministic scenario.  Planted, penalty-sensitive structure, identical across rows
    // except the history tail, so the answer depends on the penalties and the tie rule:
    //   id 29:  strict max 10.0, but it IS in the history -> penalised to ~8.89 (must lose)
    //   id 7 and id 13: exact tie at 9.95 -> the LOWEST index (7) must win
    //   ids 900..911: near-top values 9.9 - 0.001k, ids 901..911 are in the
    //     history -> penalised below 9.95 (must lose); a candidate that drops penalties
    //     picks 29, one that flips the tie rule picks 13 - both fail the gate.
    // Base noise is [-5, 5] so the planted structure always dominates it.
    // Plus -inf, NaN, out-of-range and repeated history ids to exercise the guards.
    const int n_hist = 64;
    std::vector<float> hl((size_t) n_tokens * n_vocab);
    std::vector<int> hh((size_t) n_tokens * n_hist);
    srand(1234);
    for (size_t i = 0; i < hl.size(); ++i) hl[i] = ((rand() / (float) RAND_MAX) * 2.f - 1.f) * 5.f;
    for (int t = 0; t < n_tokens; ++t) {
        float* l = hl.data() + (size_t) t * n_vocab;
        int* h = hh.data() + (size_t) t * n_hist;
        l[29] = 10.0f;
        l[7] = 9.95f; l[13] = 9.95f;
        for (int k = 0; k < 12; ++k) l[900 + k] = 9.9f - 0.001f * (float) k;
        l[(t * 977 + 12345) % n_vocab] = -INFINITY;                 // -inf never wins
        l[(t * 977 + 54321) % n_vocab] = NAN;                       // NaN never wins
        l[(t * 977 + 54322) % n_vocab] = NAN;
        // history: id 29 (the strict max, must be demoted), the near-top ids 901..911,
        // one id three times (count 3 exercises the freq path), junk ids (ignored)
        int w = 0;
        h[w++] = 29;
        for (int k = 1; k < 12; ++k) h[w++] = 900 + k;
        h[w++] = 500; h[w++] = 500; h[w++] = 500;                   // a repeated id
        h[w++] = n_vocab + 5;                                       // out of range
        h[w++] = -3;                                                // negative
        while (w < n_hist) h[w++] = (int) (((size_t) rand() << 15 | rand()) % n_vocab);
    }

    float* dl; int *dh, *dout_c, *dout_r;
    const size_t lbytes = hl.size() * sizeof(float);
    CHECK(cudaMalloc(&dl, lbytes));
    CHECK(cudaMalloc(&dh, hh.size() * sizeof(int)));
    CHECK(cudaMalloc(&dout_c, (size_t) n_tokens * sizeof(int)));
    CHECK(cudaMalloc(&dout_r, (size_t) n_tokens * sizeof(int)));
    CHECK(cudaMemcpy(dl, hl.data(), lbytes, cudaMemcpyHostToDevice));
    CHECK(cudaMemcpy(dh, hh.data(), hh.size() * sizeof(int), cudaMemcpyHostToDevice));

    SamplerParams p;
    p.penalty_repeat = 1.1f; p.penalty_freq = 0.1f; p.penalty_present = 0.1f; p.logit_bias = nullptr;

    Ctx c{dl, n_vocab, n_tokens, dh, history_len, p, dout_c};
    Ctx cref{dl, n_vocab, n_tokens, dh, history_len, p, dout_r};

    // reference first, then the host oracle must agree with it
    launch_reference(&cref); CHECK(cudaDeviceSynchronize());
    std::vector<int> reference(n_tokens);
    CHECK(cudaMemcpy(reference.data(), dout_r, reference.size() * sizeof(int), cudaMemcpyDeviceToHost));
    for (int t = 0; t < n_tokens; ++t) {
        const int o = oracle_row(hl.data() + (size_t) t * n_vocab, n_vocab,
                                 hh.data() + (size_t) t * n_hist, n_hist, p);
        if (o != reference[t]) {
            printf("{\"gate\": false, \"oracle_mismatch\": true, \"row\": %d, \"oracle\": %d, \"ref\": %d}\n",
                   t, o, reference[t]);
            cudaFree(dl); cudaFree(dh); cudaFree(dout_c); cudaFree(dout_r);
            return 1;
        }
    }

    const float t_cand = timeit(launch_candidate, &c, iters);
    const float t_ref  = timeit(launch_reference,  &cref, iters);

    CHECK(cudaDeviceSynchronize());
    std::vector<int> got(n_tokens);
    CHECK(cudaMemcpy(got.data(), dout_c, got.size() * sizeof(int), cudaMemcpyDeviceToHost));

    // BIT-EXACT gate: every token id must match the reference exactly.
    size_t fails = 0; int first_bad = -1, first_bad_ref = -1;
    for (int t = 0; t < n_tokens; ++t) {
        if (got[t] != reference[t]) {
            ++fails;
            if (first_bad < 0) { first_bad = got[t]; first_bad_ref = reference[t]; }
        }
    }
    const bool ok = (fails == 0);
    printf("{\"gate\": %s, \"fails\": %llu, \"first_bad\": %d, \"first_bad_ref\": %d, "
           "\"oracle_ok\": true, \"cand_ms_per_%d\": %.6f, \"ref_ms_per_%d\": %.6f, \"speedup\": %.6f, "
           "\"n_vocab\": %d, \"n_tokens\": %d}\n",
           ok ? "true" : "false", (unsigned long long) fails, first_bad, first_bad_ref,
           iters, t_cand, iters, t_ref, t_ref / t_cand, n_vocab, n_tokens);
    cudaFree(dl); cudaFree(dh); cudaFree(dout_c); cudaFree(dout_r);
    return ok ? 0 : 1;
}
"""

REFERENCE_NOTE = "reference = shipped sampler_greedy_kernel + shipped launch (1 block/token, 1024 threads, penalty bitmap); gate = exact token ids"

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
# decode-realistic scenarios: (n_vocab, n_tokens) - the engine's vocab and a verify window
SCENARIOS = [(248320, 1), (248320, 8)]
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


def _run(exe: Path, device: int, n_vocab: int, n_tokens: int) -> dict:
    env = dict(os.environ, CUDA_VISIBLE_DEVICES=str(device))
    out = subprocess.run([str(exe), str(n_vocab), str(n_tokens), str(ITERATIONS)],
                         capture_output=True, text=True, timeout=900, env=env)
    if out.returncode != 0:
        raise RuntimeError("benchmark failed: " + (out.stderr or out.stdout)[-2000:])
    return json.loads(out.stdout.strip().splitlines()[-1])


def run_experiment(seed: int = 42, **_):
    """Compile the candidate for both architectures, run it on both cards, check the gate."""
    work = WORK / f"output-cand-{abs(hash(KERNEL)) % 10**12}"
    exe = _compile(PREAMBLE + KERNEL + HARNESS, work)
    result = {"speedups": {}, "gate": {}, "ms": {}}
    for n_vocab, n_tokens in SCENARIOS:
        # device 0 is the RTX 5060 Ti (sm_120), device 1 the RTX 3080 (sm_86)
        for name, device in (("rtx5060ti", 0), ("rtx3080", 1)):
            r = _run(exe, device, n_vocab, n_tokens)
            tag = f"{name}_v{n_vocab}_t{n_tokens}"
            result["speedups"][tag] = round(float(r["speedup"]), 6)
            result["gate"][tag] = bool(r["gate"])
            result["ms"][tag] = round(float(r[f"cand_ms_per_{ITERATIONS}"]), 5)
    geo = math.exp(sum(math.log(max(v, 1e-9)) for v in result["speedups"].values()) / len(result["speedups"]))
    result["geomean_speedup"] = round(geo, 6)
    result["gate_pass"] = all(result["gate"].values())
    result["reference"] = REFERENCE_NOTE
    return result


if __name__ == "__main__":
    print(json.dumps(run_experiment(), indent=1))
