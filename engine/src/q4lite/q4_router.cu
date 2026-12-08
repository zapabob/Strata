// src/q4lite/q4_router.cu - single-token router in ONE launch: logits = gate . x (fp32 [E, D]), the shared-expert gate dot sigmoid input, then softmax + top-k + renormalise by the
// last block to finish (ticket counter, self-resetting: graph safe).  Replaces gemv_f32 + route_topk + gemv_f32 (3 launches, ~15 us) of the MoE layer.
// Also: gemv_f32_pair, two fp32 matrices of the same shape over the same x in one launch (the GDN a / b projections).
#include "q4_router.hpp"

#include <cstdint>

#if defined(STRATA_USE_HIP)
__device__ __forceinline__ float __ldcg(const float* p) { return __builtin_nontemporal_load(p); }   // HIP has no __ldcg: a cache-global load
#endif

namespace strata::q4lite::gpu {

namespace {

__device__ __forceinline__ float warp_sum(float v) {
#pragma unroll
    for (int off = 16; off >= 1; off >>= 1) v += __shfl_xor_sync(0xFFFFFFFFu, v, off);
    return v;
}

// dot of an fp32 row (D % 128 == 0) with x: lane l reads float4 chunks l, l + 32, ...
__device__ __forceinline__ float row_dot_f32(const float* __restrict__ w, const float* __restrict__ x, int D, int lane) {
    float acc = 0.0f;
    for (int i = lane; i < D / 4; i += 32) {
        const float4 a = reinterpret_cast<const float4*>(w)[i], b = reinterpret_cast<const float4*>(x)[i];
        acc += a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    }
    return warp_sum(acc);
}

// grid E / 8 + 1 blocks of 256 threads (8 warps): warp (b, w) computes row b * 8 + w; the extra last block computes the shared-expert gate dot in its warp 0.
__global__ void __launch_bounds__(256) k_router(const float* __restrict__ gate, const float* __restrict__ x, const float* __restrict__ sgw, int E, int D, int top_k, int norm_topk,
                                                float* __restrict__ logits, float* __restrict__ sg, int* __restrict__ out_idx, float* __restrict__ out_w, unsigned int* __restrict__ ctr) {
    __shared__ int is_last;
    const int tok = blockIdx.y;
    x += static_cast<size_t>(tok) * D;
    logits += static_cast<size_t>(tok) * E;
    sg += tok;
    out_idx += tok * top_k;
    out_w += tok * top_k;
    ctr += tok;
    const int warp = threadIdx.x >> 5, lane = threadIdx.x & 31;
    if (blockIdx.x < E / 8) {
        const int row = blockIdx.x * 8 + warp;
        const float v = row_dot_f32(gate + static_cast<size_t>(row) * D, x, D, lane);
        if (lane == 0) logits[row] = v;
    } else if (warp == 0) {
        const float v = row_dot_f32(sgw, x, D, lane);
        if (lane == 0) *sg = v;
    }
    __syncthreads();
    if (threadIdx.x == 0) {
        __threadfence();
        is_last = (atomicAdd(ctr, 1u) == gridDim.x - 1) ? 1 : 0;
    }
    __syncthreads();
    if (!is_last) return;
    __threadfence();
    if (warp != 0) return;
    // Log-space Top-K + minimal expf/fdiv reduction (E <= 256 -> 8 per lane, lowest index wins ties).
    // Since exp(z - m) / Z is strictly monotone in z, when norm_topk != 0 the partition Z cancels identically:
    //   (exp(z_k - m) / Z) / sum_j (exp(z_j - m) / Z) == exp(z_k - m) / sum_j exp(z_j - m),
    // reducing expf calls from E (256) to top_k (8) and FP32 divisions from E + top_k (264) to 1.
    float z[8];
    uint8_t used[8] = {};
#pragma unroll
    for (int i = 0; i < 8; ++i) {
        const float raw = (i * 32 + lane < E) ? __ldcg(logits + i * 32 + lane) : -INFINITY;
        z[i] = isfinite(raw) ? raw : -FLT_MAX;
    }
    float chosen[16];
    int cidx[16];
    const int k_cap = (top_k < 16) ? top_k : 16;
    if (norm_topk) {
        for (int k = 0; k < k_cap; ++k) {
            float bv = -INFINITY;
            int bi = 0x7fffffff;
#pragma unroll
            for (int i = 0; i < 8; ++i) {
                const int e = i * 32 + lane;
                if (e < E && !used[i] && (z[i] > bv || (z[i] == bv && e < bi))) { bv = z[i]; bi = e; }
            }
            float mv = bv;
            int mi = bi;
#pragma unroll
            for (int off = 16; off >= 1; off >>= 1) {
                const float ov = __shfl_xor_sync(0xFFFFFFFFu, mv, off);
                const int oi = __shfl_xor_sync(0xFFFFFFFFu, mi, off);
                if (ov > mv || (ov == mv && oi < mi)) { mv = ov; mi = oi; }
            }
            if (mi < 0 || mi >= E) { mi = (k < E) ? k : 0; mv = -FLT_MAX; }
            chosen[k] = mv;
            cidx[k] = mi;
            if ((mi & 31) == lane) { used[mi >> 5] = 1; z[mi >> 5] = -INFINITY; }
        }
        if (lane == 0) {
            const float m = isfinite(chosen[0]) ? chosen[0] : 0.0f;
            float csum = 0.0f;
            for (int k = 0; k < k_cap; ++k) {
                chosen[k] = expf(chosen[k] - m);
                csum += chosen[k];
            }
            const float inv_csum = (csum > 0.0f && isfinite(csum)) ? (1.0f / csum) : (k_cap > 0 ? (1.0f / (float) k_cap) : 0.0f);
            for (int k = 0; k < k_cap; ++k) {
                out_idx[k] = cidx[k];
                out_w[k] = (csum > 0.0f && isfinite(csum)) ? (chosen[k] * inv_csum) : inv_csum;
            }
            *ctr = 0;
        }
    } else {
        float m = -INFINITY;
#pragma unroll
        for (int i = 0; i < 8; ++i) m = fmaxf(m, z[i]);
#pragma unroll
        for (int off = 16; off >= 1; off >>= 1) m = fmaxf(m, __shfl_xor_sync(0xFFFFFFFFu, m, off));
        if (!isfinite(m)) m = 0.0f;
        float ssum = 0.0f;
#pragma unroll
        for (int i = 0; i < 8; ++i) { z[i] = (i * 32 + lane < E) ? expf(z[i] - m) : 0.0f; ssum += z[i]; }
        ssum = warp_sum(ssum);
        for (int k = 0; k < k_cap; ++k) {
            float bv = -1.0f;
            int bi = 0x7fffffff;
#pragma unroll
            for (int i = 0; i < 8; ++i) {
                const int e = i * 32 + lane;
                if (e < E && !used[i] && (z[i] > bv || (z[i] == bv && e < bi))) { bv = z[i]; bi = e; }
            }
            float mv = bv;
            int mi = bi;
#pragma unroll
            for (int off = 16; off >= 1; off >>= 1) {
                const float ov = __shfl_xor_sync(0xFFFFFFFFu, mv, off);
                const int oi = __shfl_xor_sync(0xFFFFFFFFu, mi, off);
                if (ov > mv || (ov == mv && oi < mi)) { mv = ov; mi = oi; }
            }
            if (mi < 0 || mi >= E) { mi = (k < E) ? k : 0; mv = 0.0f; }
            chosen[k] = mv;
            cidx[k] = mi;
            if ((mi & 31) == lane) { used[mi >> 5] = 1; z[mi >> 5] = -1.0f; }
        }
        if (lane == 0) {
            const bool ok_s = (ssum > 0.0f && isfinite(ssum));
            const float inv_ssum = ok_s ? (1.0f / ssum) : (E > 0 ? (1.0f / (float) E) : 0.0f);
            for (int k = 0; k < k_cap; ++k) {
                out_idx[k] = cidx[k];
                out_w[k] = ok_s ? (chosen[k] * inv_ssum) : inv_ssum;
            }
            *ctr = 0;
        }
    }
}

// rows_each rows of A then rows_each rows of B (both [rows_each, D] fp32) against the same x; out_a / out_b [rows_each].  grid (2 * rows_each + 7) / 8, 256 threads.
__global__ void __launch_bounds__(256) k_gemv_pair(const float* __restrict__ A, const float* __restrict__ B, int rows_each, int D, const float* __restrict__ x, float* __restrict__ out_a, float* __restrict__ out_b) {
    const int warp = threadIdx.x >> 5, lane = threadIdx.x & 31;
    const int r = blockIdx.x * 8 + warp;
    if (r >= 2 * rows_each) return;
    const int tok = blockIdx.y;
    const bool isb = r >= rows_each;
    const int row = isb ? r - rows_each : r;
    const float v = row_dot_f32((isb ? B : A) + static_cast<size_t>(row) * D, x + static_cast<size_t>(tok) * D, D, lane);
    if (lane == 0) (isb ? out_b : out_a)[static_cast<size_t>(tok) * rows_each + row] = v;
}

}  // namespace

bool router_fused_ok(int E, int D, int top_k, int N) { return E % 8 == 0 && E <= 256 && D % 128 == 0 && top_k <= 16 && N >= 1 && N <= 4; }

void router_fused(const float* gate, const float* x, const float* sgw, int E, int D, int top_k, bool norm_topk, int N, float* logits, float* sg, int* idx, float* w, unsigned int* ctr, cudaStream_t s) {
    k_router<<<dim3(E / 8 + 1, N), 256, 0, s>>>(gate, x, sgw, E, D, top_k, norm_topk ? 1 : 0, logits, sg, idx, w, ctr);
}

void gemv_f32_pair(const float* A, const float* B, int rows_each, int D, const float* x, int N, float* out_a, float* out_b, cudaStream_t s) {
    k_gemv_pair<<<dim3((2 * rows_each + 7) / 8, N), 256, 0, s>>>(A, B, rows_each, D, x, out_a, out_b);
}

}  // namespace strata::q4lite::gpu
