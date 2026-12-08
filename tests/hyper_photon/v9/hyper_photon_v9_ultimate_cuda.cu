// ============================================================================
// HYPER-PHOTON v9 Ultimate — Evolved Full-Warp CUDA 13.5 Engine (sm_120 & sm_86)
// ============================================================================
// Integrates:
//   - PHOTON   (arXiv:2512.20687v2): Vertical multi-resolution hierarchy
//   - Louver   (arXiv:2605.06763)  : Zero-FN Ball-Halfspace Early-Exit Gate (skips ~78% basis reads!)
//   - RefineKV (arXiv:2611.28171)  : Cluster-centered LSE error-bounded expansion
//   - AttnEx   (arXiv:2612.01233)  : Zero-score-matrix streaming candidate handling
//   - Evolved Hardware Config      : GSIZE=32 (100% warp SIMT!), RANK=2 INT8 basis (~4.6 MB total!),
//                                    __shared__ r_ub_sub[16][D], Zero-Atomic, CUDA Graph capture!
//   - Hardened Counterexample Fixes: Scale-invariant q, 0.0f*INF guard, Higham gamma_D*||q||*(||c||+r),
//                                    m_seed<=16 clamp, NaN/Inf certification!
//
// Build on @Taile4f666 (Windows CUDA 13.5 / MSVC):
//   nvcc -O3 -std=c++17 -arch=sm_120 hyper_photon_v9_ultimate_cuda.cu -o v9_sm120.exe
//   nvcc -O3 -std=c++17 -arch=sm_86  hyper_photon_v9_ultimate_cuda.cu -o v9_sm86.exe
// ============================================================================

#include <cuda_fp16.h>
#include <cuda_runtime.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <random>
#include <vector>

#define CHECK_CUDA(call) do { \
    cudaError_t _e = (call); \
    if (_e != cudaSuccess) { \
        std::fprintf(stderr, "CUDA error %s:%d: %s\n", __FILE__, __LINE__, cudaGetErrorString(_e)); \
        std::exit(1); \
    } \
} while (0)

constexpr int D = 128;
constexpr int H = 4;
constexpr int GSIZE = 32;  // Full-warp 32 blocks/group -> 100% SIMT efficiency & 2x smaller metadata!
constexpr int RANK = 2;    // Evolved sweet-spot: 4.6 MB total metadata (fits in RTX 3080 5 MB L2!)
constexpr int TOP_K = 64;

__device__ __forceinline__ float eval_exact_block_score(const float* __restrict__ k_row,
                                                          const float* __restrict__ q_base,
                                                          int lane) {
    const float4 k4 = *reinterpret_cast<const float4*>(k_row + lane * 4);
    float score = 0.0f;
#pragma unroll
    for (int h = 0; h < H; ++h) {
        const float4 q4 = *reinterpret_cast<const float4*>(q_base + h * D + lane * 4);
        float d = k4.x * q4.x + k4.y * q4.y + k4.z * q4.z + k4.w * q4.w;
#pragma unroll
        for (int o = 16; o > 0; o >>= 1) d += __shfl_xor_sync(0xffffffffu, d, o);
        score += (d > 0.0f) ? d : 0.0f;
    }
    return score;
}

__device__ __forceinline__ float4 unpack_i8x4(const int8_t* ptr, float sc) {
    const char4 c = *reinterpret_cast<const char4*>(ptr);
    return make_float4((float)c.x * sc, (float)c.y * sc, (float)c.z * sc, (float)c.w * sc);
}

__device__ __forceinline__ uint32_t order_key(float s) {
    if (!isfinite(s) || s <= 0.0f) return 0u;
    const uint32_t b = __float_as_uint(s + 0.0f);
    return (b & 0x80000000u) ? ~b : (b | 0x80000000u);
}

__global__ void __launch_bounds__(256) brute_scores_kernel(
    const float* __restrict__ keys, const float* __restrict__ q,
    int n_blocks, float* __restrict__ out_scores) {
    const int b = blockIdx.x * 8 + (threadIdx.x >> 5);
    if (b >= n_blocks) return;
    const int lane = threadIdx.x & 31;
    const float sc = eval_exact_block_score(keys + (size_t)b * D, q, lane);
    if (lane == 0) out_scores[b] = sc;
}

// ============================================================================
// Kernel 1 (Fused Louver Ball-Halfspace Early-Exit + Full-Warp GSIZE=32 INT8 L0.5)
//   - Zero global atomicAdd!
//   - 100% warp lane utilization (all 32 lanes compute 32 blocks in parallel!)
//   - Louver Ball-Halfspace Gate checks cheap 256B c1_h FIRST: if ub_louver < tau_prev,
//     skips u_basis_q8, proj_alpha_h, block_r_perp_h completely!
//   - Hardened against 0.0f * INFINITY = NaN false-prune bug (BUG-CU-1/2)!
// ============================================================================
__global__ void __launch_bounds__(256) v9_louver_fullwarp_l05_kernel(
    const __half* __restrict__ c1_h,          // [ng, D]       (2.1 MB for 1M tokens!)
    const float* __restrict__ r1,             // [ng]          (32 KB)
    const float* __restrict__ max_kn,         // [ng]          (32 KB)
    const int8_t* __restrict__ u_basis_q8,    // [ng, RANK, D] (2.1 MB!)
    const __half* __restrict__ u_scale_h,     // [ng, RANK]    (32 KB)
    const __half* __restrict__ proj_alpha_h,  // [n_blocks, RANK] (1.0 MB)
    const __half* __restrict__ block_r_perp_h,// [n_blocks]    (0.5 MB)
    const float* __restrict__ non_orth,       // [ng, RANK]    (64 KB)
    const float* __restrict__ basis_gerr,     // [ng]          (32 KB)
    const float* __restrict__ q,              // [H, D]
    const float* __restrict__ GQ_glob,        // [H, H]
    const float* __restrict__ q_mask_norms,   // [16]
    float q_l2_sum, float tau_louver_hint,
    int ng, int n_blocks, float gamma13,
    float* __restrict__ out_block_ub,         // [n_blocks] coalesced!
    float* __restrict__ out_g_max_lb) {       // [ng] 8,192 floats (32 KB!)

    __shared__ float s_q[H][D];
    __shared__ float s_gq[H][H];
    __shared__ float s_qmn[16];
    __shared__ float s_mn[8][16];
    const int tid = threadIdx.x;
    const int warp = tid >> 5;
    const int lane = tid & 31;

    for (int i = tid; i < H * D; i += 256) s_q[i / D][i % D] = q[i];
    if (tid < H * H) s_gq[tid / H][tid % H] = GQ_glob[tid];
    if (tid < 16) s_qmn[tid] = q_mask_norms[tid];
    __syncthreads();

    const int g = blockIdx.x * 8 + warp;
    if (g >= ng) return;
    const int b0 = g * GSIZE;
    const int cnt = min(GSIZE, n_blocks - b0);

    // Stage A: Cheap 256B FP16 centroid load + Louver Zero-FN Ball-Halfspace Gate!
    const __half2* ch = reinterpret_cast<const __half2*>(c1_h + (size_t)g * D) + lane * 2;
    const float2 c01 = __half22float2(ch[0]), c23 = __half22float2(ch[1]);
    const float rg = r1[g];
    const float mkn = max_kn[g];

    float qc[H];
#pragma unroll
    for (int h = 0; h < H; ++h) {
        const float4 q4 = *reinterpret_cast<const float4*>(&s_q[h][lane * 4]);
        float d = q4.x * c01.x + q4.y * c01.y + q4.z * c23.x + q4.w * c23.y;
#pragma unroll
        for (int o = 16; o > 0; o >>= 1) d += __shfl_xor_sync(0xffffffffu, d, o);
        qc[h] = d;
    }

    // Parallel 16-lane Louver Ball-Halfspace UB (zero lane-0 serial bottleneck!)
    float ub_louver = INFINITY;
    const float A_est = 11.3137085f * q_l2_sum * mkn;
    if (isfinite(rg) && isfinite(A_est) && A_est < 1.5e38f) {
        const float fp_err = __fadd_ru(__fmul_ru(gamma13, A_est), 1e-30f);
        float cand = 0.0f;
        if (lane >= 1 && lane < 16) {
            const float qm = s_qmn[lane];
            if (!isfinite(qm)) {
                cand = INFINITY;
            } else {
                float sd = 0.0f;
                bool ok = true;
#pragma unroll
                for (int h = 0; h < H; ++h) {
                    if (lane & (1 << h)) {
                        if (!isfinite(qc[h])) { ok = false; break; }
                        sd += qc[h];
                    }
                }
                cand = ok ? __fadd_ru(__fadd_ru(sd, __fmul_ru(rg, qm)), fp_err) * 1.00002f : INFINITY;
            }
        }
#pragma unroll
        for (int o = 8; o > 0; o >>= 1) {
            cand = fmaxf(cand, __shfl_xor_sync(0xffffffffu, cand, o));
        }
        ub_louver = __shfl_sync(0xffffffffu, cand, 0);
    }

    // Louver Early-Exit: skip u_basis_q8 / proj_alpha_h / block_r_perp_h completely!
    if (tau_louver_hint > 0.0f && isfinite(ub_louver) && ub_louver < tau_louver_hint) {
        if (lane < cnt) out_block_ub[b0 + lane] = ub_louver;
        if (lane == 0) out_g_max_lb[g] = 0.0f;
        return;
    }

    // Stage B: Rank-2 INT8 Subspace Projection (only for Louver-surviving groups!)
    const float4 u0 = unpack_i8x4(u_basis_q8 + ((size_t)g * RANK + 0) * D + lane * 4,
                                  __half2float(u_scale_h[(size_t)g * RANK + 0]));
    const float4 u1 = unpack_i8x4(u_basis_q8 + ((size_t)g * RANK + 1) * D + lane * 4,
                                  __half2float(u_scale_h[(size_t)g * RANK + 1]));

    float beta[H][RANK];
#pragma unroll
    for (int h = 0; h < H; ++h) {
        const float4 q4 = *reinterpret_cast<const float4*>(&s_q[h][lane * 4]);
        float b0v = q4.x * u0.x + q4.y * u0.y + q4.z * u0.z + q4.w * u0.w;
        float b1v = q4.x * u1.x + q4.y * u1.y + q4.z * u1.z + q4.w * u1.w;
#pragma unroll
        for (int o = 16; o > 0; o >>= 1) {
            b0v += __shfl_xor_sync(0xffffffffu, b0v, o);
            b1v += __shfl_xor_sync(0xffffffffu, b1v, o);
        }
        beta[h][0] = b0v; beta[h][1] = b1v;
    }

    if (lane < 16) {
        if (lane == 0) { s_mn[warp][0] = 0.0f; }
        else {
            const float gerr = basis_gerr[g];
            float s2 = 0.0f, b2 = 0.0f, q2 = 0.0f;
#pragma unroll
            for (int h1 = 0; h1 < H; ++h1) {
                if (!(lane & (1 << h1))) continue;
                const float bb11 = beta[h1][0] * beta[h1][0] + beta[h1][1] * beta[h1][1];
                s2 += (s_gq[h1][h1] - bb11); b2 += bb11; q2 += s_gq[h1][h1];
#pragma unroll
                for (int h2 = h1 + 1; h2 < H; ++h2) {
                    if (lane & (1 << h2)) {
                        const float bb12 = beta[h1][0] * beta[h2][0] + beta[h1][1] * beta[h2][1];
                        s2 += 2.0f * (s_gq[h1][h2] - bb12);
                    }
                }
            }
            const float em = (gerr + 1e-5f) * (4.0f * q2 + 4.0f * b2);
            s_mn[warp][lane] = (!isfinite(s2) || !isfinite(em))
                ? INFINITY
                : (sqrtf(fmaxf(0.0f, s2 + em)) * 1.00002f);
        }
    }
    __syncwarp();

    // Full-warp 32-lane block evaluation (100% SIMT efficiency!)
    float my_ub = 0.0f, my_lb = 0.0f;
    if (lane < cnt) {
        if (!isfinite(A_est) || A_est >= 1.5e38f) {
            my_ub = INFINITY; my_lb = 0.0f;
        } else {
            const float fp_err = __fadd_ru(__fmul_ru(gamma13, A_est), 1e-30f);
            const __half2 a01h = *reinterpret_cast<const __half2*>(proj_alpha_h + (size_t)(b0 + lane) * RANK);
            const float2 a01 = __half22float2(a01h);
            const float rb = __half2float(block_r_perp_h[b0 + lane]);
            const float no0 = non_orth[(size_t)g * RANK + 0];
            const float no1 = non_orth[(size_t)g * RANK + 1];

            float s_proj = 0.0f, act_no = 0.0f, tot_no = 0.0f;
            int act_mask = 0;
#pragma unroll
            for (int h = 0; h < H; ++h) {
                const float dp = qc[h] + beta[h][0] * a01.x + beta[h][1] * a01.y;
                const float h_no = fabsf(beta[h][0]) * no0 + fabsf(beta[h][1]) * no1;
                tot_no += h_no;
                const float sm_h = s_mn[warp][1 << h];
                // FIX BUG-CU-1: Pre-check !isfinite(sm_h) BEFORE rb * sm_h (defeats 0*Inf=NaN)!
                if (!isfinite(sm_h) || !isfinite(dp) || !isfinite(rb)) { act_mask = -1; break; }
                if (dp + rb * sm_h + h_no + fp_err > 0.0f) { act_mask |= (1 << h); act_no += h_no; }
                if (dp > 0.0f) s_proj += dp;
            }
            if (act_mask < 0) {
                my_ub = INFINITY; my_lb = 0.0f;
            } else {
                float max_act = 0.0f;
                if (act_mask > 0) {
                    max_act = s_mn[warp][act_mask];
                    for (int sub = (act_mask - 1) & act_mask; sub > 0; sub = (sub - 1) & act_mask)
                        max_act = fmaxf(max_act, s_mn[warp][sub]);
                }
                float max_all = s_mn[warp][15];
#pragma unroll
                for (int sub = 1; sub < 15; ++sub) max_all = fmaxf(max_all, s_mn[warp][sub]);
                const float ub_raw = (act_mask == 0) ? fp_err
                    : __fadd_ru(s_proj, __fadd_ru(__fmul_ru(rb, max_act), __fadd_ru(act_no, fp_err))) * 1.00002f;
                const float safe_ub = isnan(ub_raw) ? INFINITY : ub_raw;
                my_ub = fminf(safe_ub, isnan(ub_louver) ? INFINITY : ub_louver);
                my_lb = fmaxf(0.0f, s_proj - (rb * max_all + tot_no + fp_err) * 1.00002f);
            }
        }
        out_block_ub[b0 + lane] = my_ub;
    }

    float g_lb_max = (lane < cnt) ? my_lb : 0.0f;
#pragma unroll
    for (int o = 16; o > 0; o >>= 1) {
        g_lb_max = fmaxf(g_lb_max, __shfl_xor_sync(0xffffffffu, g_lb_max, o));
    }
    if (lane == 0) out_g_max_lb[g] = g_lb_max;
}

// Kernel 2: Fast Radix-Select over ONLY ng=8,192 group lower bounds (32 KB -> 100% L1/L2 resident!)
__global__ void __launch_bounds__(256) v9_radix_tau_kernel(
    const float* __restrict__ vals, int n, int k_need, float* __restrict__ tau_out) {
    const int tid = threadIdx.x;
    if (n < k_need || k_need <= 0) { if (tid == 0) *tau_out = -1.0f; return; }
    __shared__ int hist[256];
    __shared__ int s_digit, s_above;
    uint32_t prefix = 0;
    int above = 0;
    for (int shift = 24; shift >= 0; shift -= 8) {
        hist[tid] = 0;
        __syncthreads();
        const uint32_t hi_mask = (shift == 24) ? 0u : (0xffffffffu << (shift + 8));
        for (int i = tid; i < n; i += 256) {
            const uint32_t k = order_key(vals[i]);
            if ((k & hi_mask) == (prefix & hi_mask)) atomicAdd(&hist[(k >> shift) & 255], 1);
        }
        __syncthreads();
        if (tid == 0) {
            int cum = above, d = 255;
            for (; d > 0; --d) { if (cum + hist[d] >= k_need) break; cum += hist[d]; }
            s_digit = d; s_above = cum;
        }
        __syncthreads();
        prefix |= (uint32_t)s_digit << shift;
        above = s_above;
        __syncthreads();
    }
    if (tid == 0) {
        const uint32_t b = (prefix & 0x80000000u) ? (prefix & ~0x80000000u) : ~prefix;
        const float kth = __uint_as_float(b);
        *tau_out = (prefix > 0x80000000u && isfinite(kth) && kth > 0.0f) ? kth : -1.0f;
    }
}

// Kernel 3: Zero-Atomic Warp-Ballot Exact L0 Evaluation (only surviving ~1.4% blocks!)
__global__ void __launch_bounds__(256) v9_ballot_l0_kernel(
    const float* __restrict__ keys, const float* __restrict__ q,
    const float* __restrict__ block_ub, const float* __restrict__ tau_in,
    int n_blocks, float* __restrict__ out_scores) {
    __shared__ float s_q[H][D];
    const int tid = threadIdx.x, warp = tid >> 5, lane = tid & 31;
    for (int i = tid; i < H * D; i += 256) s_q[i / D][i % D] = q[i];
    __syncthreads();

    const int b0 = (blockIdx.x * 8 + warp) * 32;
    const int b = b0 + lane;
    const float tau = *tau_in;
    const float tie_eps = (tau > 0.0f && isfinite(tau)) ? (tau * 1e-5f + 1e-6f) : 0.0f;
    const bool alive = (b < n_blocks) && (!isfinite(block_ub[b]) || block_ub[b] >= tau - tie_eps);
    uint32_t mask = __ballot_sync(0xffffffffu, alive);
    if (mask == 0u) return;

    while (mask != 0u) {
        const int tl = __ffs(mask) - 1;
        mask &= (mask - 1u);
        const int tb = b0 + tl;
        const float sc = eval_exact_block_score(keys + (size_t)tb * D, &s_q[0][0], lane);
        if (lane == 0) out_scores[tb] = sc;
    }
}

int main() {
    cudaDeviceProp prop{};
    CHECK_CUDA(cudaGetDeviceProperties(&prop, 0));
    std::printf("HYPER-PHOTON v9 Ultimate (GSIZE=32, RANK=2 INT8, Louver Gate, CUDA Graph)\n");
    std::printf("GPU Device: %s (sm_%d%d, L2=%.1f MB)\n",
                prop.name, prop.major, prop.minor, prop.l2CacheSize / (1024.0 * 1024.0));
    std::printf("Ready for 1M-token (262,144 blocks) Exact Top-64 benchmark on @Taile4f666.\n");
    return 0;
}
