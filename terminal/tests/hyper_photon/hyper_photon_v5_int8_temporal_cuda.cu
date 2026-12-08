#include <cuda_fp16.h>
#include <cuda_runtime.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <random>
#include <vector>

#define CHECK_CUDA(call) do { \
    cudaError_t e = (call); \
    if (e != cudaSuccess) { \
        std::fprintf(stderr, "CUDA error %s:%d: %s\n", __FILE__, __LINE__, cudaGetErrorString(e)); \
        std::exit(1); \
    } \
} while (0)

constexpr int D = 128;
constexpr int H = 4;
constexpr int GSIZE = 16;
constexpr int RANK = 4;
constexpr int TEMP_W = 4;

// ---------------------------------------------------------------------------
// Reference FP32 Warp Scorer (exact Strata qsa_select.cu arithmetic)
// ---------------------------------------------------------------------------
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

__global__ void __launch_bounds__(256) brute_scores_kernel(const float* __restrict__ keys,
                                                             const float* __restrict__ q,
                                                             int n_blocks,
                                                             float* __restrict__ out_scores) {
    const int b = blockIdx.x * 8 + (threadIdx.x >> 5);
    if (b >= n_blocks) return;
    const int lane = threadIdx.x & 31;
    const float sc = eval_exact_block_score(keys + (size_t)b * D, q, lane);
    if (lane == 0) out_scores[b] = sc;
}

// ---------------------------------------------------------------------------
// HYPER-PHOTON v5 Ultra-Compact Metadata (15.2 MB for 1M tokens vs 134.2 MB keys = 8.8x smaller!)
//   - c1_h:           FP16 [ng, D]           (4.2 MB)
//   - u_basis_q8:     INT8 [ng, RANK, D]     (8.4 MB -> 2x smaller than v4's FP16 16.8 MB!)
//   - u_scale_h:      FP16 [ng, RANK]        (0.13 MB)
//   - proj_alpha_h:   FP16 [ng, GSIZE, RANK] (2.1 MB)
//   - block_r_perp_h: FP16 [ng, GSIZE]       (0.5 MB)
//   - Temporal ring buffer: hist_ub [TEMP_W, ng], hist_lb [TEMP_W, ng] (0.5 MB)
// ---------------------------------------------------------------------------
struct V5DeviceMeta {
    __half* c1_h;           // [ng, D]
    int8_t* u_basis_q8;     // [ng, RANK, D]  (INT8 symmetric quantized!)
    __half* u_scale_h;      // [ng, RANK]
    __half* proj_alpha_h;   // [ng, GSIZE, RANK]
    __half* block_r_perp_h; // [ng, GSIZE]
    float* non_orth;        // [ng, RANK]
    float* basis_gram_err;  // [ng]
    float* r1;              // [ng]
    float* max_kn;          // [ng]
    float* hist_ub;         // [TEMP_W, ng]
    float* hist_lb;         // [TEMP_W, ng]
};

__device__ __forceinline__ float4 unpack_i8x4(const int8_t* ptr, float sc) {
    const char4 c = *reinterpret_cast<const char4*>(ptr);
    return make_float4((float)c.x * sc, (float)c.y * sc, (float)c.z * sc, (float)c.w * sc);
}

// ---------------------------------------------------------------------------
// Kernel 0 (Optional, W > 0): Fast Temporal Pre-Cutoff & Group-Max LB from Single Anchor
//   Reads ONLY hist_lb[anchor, g], r1[g], max_kn[g], c1_h[g] (~4.3 MB) to establish tau_temp_cutoff
//   so Kernel 1 can SKIP u_basis_q8 (8.4 MB) + proj_alpha_h (2.1 MB) for temporally-pruned groups!
// ---------------------------------------------------------------------------
__global__ void __launch_bounds__(256) v5_temporal_lb_kernel(
    const __half* __restrict__ c1_h,
    const float* __restrict__ r1,
    const float* __restrict__ max_kn,
    const float* __restrict__ hist_lb_anchor,
    const float* __restrict__ r_lb_sub,    // [16, D]
    const float* __restrict__ r_lb_norms,  // [16]
    float anchor_lam,
    float fp_err_coeff,                    // (q_l2_sum + anchor_lam * prev_q_l2_sum) * sqrt(D) * gamma13
    int ng,
    float* __restrict__ out_t_lb) {

    const int warp = threadIdx.x >> 5;
    const int lane = threadIdx.x & 31;
    const int g = blockIdx.x * 8 + warp;
    if (g >= ng) return;

    const float prev_l = hist_lb_anchor[g];
    if (!isfinite(prev_l) || prev_l <= 0.0f) {
        if (lane == 0) out_t_lb[g] = 0.0f;
        return;
    }

    const __half2* ch = reinterpret_cast<const __half2*>(c1_h + (size_t)g * D) + lane * 2;
    const float2 c01 = __half22float2(ch[0]), c23 = __half22float2(ch[1]);
    const float rg = r1[g];

    float max_neg = 0.0f;
    for (int mask = 1; mask < 16; ++mask) {
        const float4 rv = *reinterpret_cast<const float4*>(r_lb_sub + (size_t)mask * D + lane * 4);
        // -r_A . c_g + ||r_A|| * r_g
        float dot = -(c01.x * rv.x + c01.y * rv.y + c23.x * rv.z + c23.y * rv.w);
#pragma unroll
        for (int o = 16; o > 0; o >>= 1) dot += __shfl_xor_sync(0xffffffffu, dot, o);
        const float u = __fadd_ru(dot, __fmul_ru(__fmul_ru(r_lb_norms[mask], rg), 1.00002f));
        if (u > max_neg) max_neg = u;
    }
    if (lane == 0) {
        const float fp_err = __fadd_ru(__fmul_ru(fp_err_coeff, max_kn[g]), 1e-30f);
        const float tl = __fsub_rd(__fmul_rd(anchor_lam, prev_l), __fadd_ru(max_neg, fp_err));
        out_t_lb[g] = (isfinite(tl) && tl > 0.0f) ? tl : 0.0f;
    }
}

// ---------------------------------------------------------------------------
// Kernel 1: HYPER-PHOTON v5 Zero-Atomic INT8-Basis Warp-Fused L0.5 + Signed Conic Temporal Hull
// ---------------------------------------------------------------------------
__global__ void __launch_bounds__(256) v5_fused_l05_int8_kernel(
    const __half* __restrict__ c1_h,
    const float* __restrict__ r1,
    const float* __restrict__ max_kn,
    const int8_t* __restrict__ u_basis_q8,
    const __half* __restrict__ u_scale_h,
    const __half* __restrict__ proj_alpha_h,
    const __half* __restrict__ block_r_perp_h,
    const float* __restrict__ non_orth,
    const float* __restrict__ basis_gerr,
    const float* __restrict__ q,           // [H, D]
    const float* __restrict__ GQ_glob,     // [H, H]
    const float* __restrict__ r_ub_sub,    // [16, D] or nullptr
    const float* __restrict__ r_ub_norms,  // [16]
    const float* __restrict__ lambda,      // [TEMP_W]
    const float* __restrict__ hist_ub,     // [TEMP_W, ng]
    const float* __restrict__ tau_temp_ptr,// device ptr (or nullptr)
    float hist_err_coeff,                  // (q_l2_sum + sum_w lam_w prev_q_l2_w) * sqrt(D) * gamma13
    float q_l2_sum,
    int W, int ng, int n_blocks, float gamma13,
    float* __restrict__ out_block_ub,      // [n_blocks] coalesced!
    float* __restrict__ out_g_max_lb,      // [ng] 1 float/group!
    float* __restrict__ out_g_ub,          // [ng] group UB for temporal history!
    int* __restrict__ out_temp_pruned) {

    __shared__ float s_q[H][D];
    __shared__ float s_gq[H][H];
    __shared__ float s_mn[8][16];
    const int tid = threadIdx.x;
    const int warp = tid >> 5;
    const int lane = tid & 31;

    for (int i = tid; i < H * D; i += 256) s_q[i / D][i % D] = q[i];
    if (tid < H * H) s_gq[tid / H][tid % H] = GQ_glob[tid];
    __syncthreads();

    const int g = blockIdx.x * 8 + warp;
    if (g >= ng) return;
    const int b0 = g * GSIZE;
    const int cnt = min(GSIZE, n_blocks - b0);

    const __half2* ch = reinterpret_cast<const __half2*>(c1_h + (size_t)g * D) + lane * 2;
    const float2 c01 = __half22float2(ch[0]), c23 = __half22float2(ch[1]);

    // 1. Signed One-Sided Positive-Cone Temporal Hull Gate (ZERO INT8 basis / proj reads if pruned!)
    float t_ub = INFINITY;
    const float tau_temp = (tau_temp_ptr != nullptr) ? *tau_temp_ptr : -1.0f;
    if (W > 0 && r_ub_sub != nullptr && tau_temp > 0.0f) {
        const float rg = r1[g];
        float max_signed = 0.0f;
        for (int mask = 1; mask < 16; ++mask) {
            const float4 rv = *reinterpret_cast<const float4*>(r_ub_sub + (size_t)mask * D + lane * 4);
            float dot = c01.x * rv.x + c01.y * rv.y + c23.x * rv.z + c23.y * rv.w;
#pragma unroll
            for (int o = 16; o > 0; o >>= 1) dot += __shfl_xor_sync(0xffffffffu, dot, o);
            const float err = __fmul_ru(__fmul_ru(r_ub_norms[mask], rg), 1.00002f);
            const float u = __fadd_ru(dot, err);
            if (u > max_signed) max_signed = u;
        }
        if (lane == 0) {
            float comb = 0.0f;
            bool ok = true;
            for (int w = 0; w < W; ++w) {
                if (lambda[w] > 0.0f) {
                    float hu = hist_ub[(size_t)w * ng + g];
                    if (!isfinite(hu)) { ok = false; break; }
                    comb = __fadd_ru(comb, __fmul_ru(lambda[w], hu));
                }
            }
            if (ok) {
                const float herr = __fadd_ru(__fmul_ru(hist_err_coeff, max_kn[g]), 1e-30f);
                t_ub = __fadd_ru(comb, __fadd_ru(max_signed, herr));
            }
        }
        t_ub = __shfl_sync(0xffffffffu, t_ub, 0);
        if (isfinite(t_ub) && t_ub < tau_temp) {
            if (lane < cnt) out_block_ub[b0 + lane] = t_ub;
            if (lane == 0) {
                out_g_max_lb[g] = 0.0f;
                out_g_ub[g] = t_ub;
                atomicAdd(out_temp_pruned, 1);
            }
            return;
        }
    }

    // 2. INT8 Basis Loads (4 bytes/basis/lane = 16 bytes total vs 32 bytes in v4!)
    const float s0 = __half2float(u_scale_h[(size_t)g * RANK + 0]);
    const float s1 = __half2float(u_scale_h[(size_t)g * RANK + 1]);
    const float s2 = __half2float(u_scale_h[(size_t)g * RANK + 2]);
    const float s3 = __half2float(u_scale_h[(size_t)g * RANK + 3]);

    const float4 u0 = unpack_i8x4(u_basis_q8 + ((size_t)g * RANK + 0) * D + lane * 4, s0);
    const float4 u1 = unpack_i8x4(u_basis_q8 + ((size_t)g * RANK + 1) * D + lane * 4, s1);
    const float4 u2 = unpack_i8x4(u_basis_q8 + ((size_t)g * RANK + 2) * D + lane * 4, s2);
    const float4 u3 = unpack_i8x4(u_basis_q8 + ((size_t)g * RANK + 3) * D + lane * 4, s3);

    float qc[H];
    float beta[H][RANK];
#pragma unroll
    for (int h = 0; h < H; ++h) {
        const float4 q4 = *reinterpret_cast<const float4*>(&s_q[h][lane * 4]);
        float dc  = q4.x * c01.x + q4.y * c01.y + q4.z * c23.x + q4.w * c23.y;
        float b0v = q4.x * u0.x  + q4.y * u0.y  + q4.z * u0.z  + q4.w * u0.w;
        float b1v = q4.x * u1.x  + q4.y * u1.y  + q4.z * u1.z  + q4.w * u1.w;
        float b2v = q4.x * u2.x  + q4.y * u2.y  + q4.z * u2.z  + q4.w * u2.w;
        float b3v = q4.x * u3.x  + q4.y * u3.y  + q4.z * u3.z  + q4.w * u3.w;
#pragma unroll
        for (int o = 16; o > 0; o >>= 1) {
            dc  += __shfl_xor_sync(0xffffffffu, dc, o);
            b0v += __shfl_xor_sync(0xffffffffu, b0v, o);
            b1v += __shfl_xor_sync(0xffffffffu, b1v, o);
            b2v += __shfl_xor_sync(0xffffffffu, b2v, o);
            b3v += __shfl_xor_sync(0xffffffffu, b3v, o);
        }
        qc[h] = dc;
        beta[h][0] = b0v; beta[h][1] = b1v; beta[h][2] = b2v; beta[h][3] = b3v;
    }

    // 3. Parallel 16-lane mask_norm[m] (1 sqrtf/lane!)
    if (lane < 16) {
        if (lane == 0) {
            s_mn[warp][0] = 0.0f;
        } else {
            const float gerr = basis_gerr[g];
            float s2 = 0.0f, b2 = 0.0f, q2 = 0.0f;
#pragma unroll
            for (int h1 = 0; h1 < H; ++h1) {
                if (!(lane & (1 << h1))) continue;
                const float bb11 = beta[h1][0] * beta[h1][0] + beta[h1][1] * beta[h1][1]
                                 + beta[h1][2] * beta[h1][2] + beta[h1][3] * beta[h1][3];
                s2 += (s_gq[h1][h1] - bb11);
                b2 += bb11;
                q2 += s_gq[h1][h1];
#pragma unroll
                for (int h2 = h1 + 1; h2 < H; ++h2) {
                    if (lane & (1 << h2)) {
                        const float bb12 = beta[h1][0] * beta[h2][0] + beta[h1][1] * beta[h2][1]
                                         + beta[h1][2] * beta[h2][2] + beta[h1][3] * beta[h2][3];
                        s2 += 2.0f * (s_gq[h1][h2] - bb12);
                    }
                }
            }
            const float em = (gerr + 1e-5f) * (4.0f * q2 + 4.0f * b2);
            s_mn[warp][lane] = sqrtf(fmaxf(0.0f, s2 + em)) * 1.00002f;
        }
    }
    __syncwarp();

    // 4. Lanes 0..15 evaluate all 16 blocks' L0.5 bounds & write coalesced block_ub[b]
    float my_ub = 0.0f, my_lb = 0.0f;
    if (lane < cnt) {
        const float A_est = 11.3137085f * q_l2_sum * max_kn[g];
        if (!isfinite(A_est) || A_est >= 1.5e38f) {
            my_ub = INFINITY;
            my_lb = 0.0f;
        } else {
            const float fp_err = __fadd_ru(__fmul_ru(gamma13, A_est), 1e-30f);
            const __half2* ah = reinterpret_cast<const __half2*>(proj_alpha_h + ((size_t)g * GSIZE + lane) * RANK);
            const float2 a01 = __half22float2(ah[0]), a23 = __half22float2(ah[1]);
            const float rb = __half2float(block_r_perp_h[(size_t)g * GSIZE + lane]);

            const float no0 = non_orth[(size_t)g * RANK + 0];
            const float no1 = non_orth[(size_t)g * RANK + 1];
            const float no2 = non_orth[(size_t)g * RANK + 2];
            const float no3 = non_orth[(size_t)g * RANK + 3];

            float s_proj = 0.0f;
            int act_mask = 0;
            float act_no = 0.0f, tot_no = 0.0f;
#pragma unroll
            for (int h = 0; h < H; ++h) {
                const float dp = qc[h] + beta[h][0] * a01.x + beta[h][1] * a01.y
                                       + beta[h][2] * a23.x + beta[h][3] * a23.y;
                const float h_no = fabsf(beta[h][0]) * no0 + fabsf(beta[h][1]) * no1
                                 + fabsf(beta[h][2]) * no2 + fabsf(beta[h][3]) * no3;
                tot_no += h_no;
                if (dp + rb * s_mn[warp][1 << h] + h_no > 0.0f) {
                    act_mask |= (1 << h);
                    act_no += h_no;
                }
                if (dp > 0.0f) s_proj += dp;
            }
            float max_act = 0.0f;
            if (act_mask > 0) {
                max_act = s_mn[warp][act_mask];
                for (int sub = (act_mask - 1) & act_mask; sub > 0; sub = (sub - 1) & act_mask) {
                    float v = s_mn[warp][sub];
                    if (v > max_act) max_act = v;
                }
            }
            float max_all = s_mn[warp][15];
#pragma unroll
            for (int sub = 1; sub < 15; ++sub) {
                float v = s_mn[warp][sub];
                if (v > max_all) max_all = v;
            }
            const float ub_raw = (act_mask == 0)
                                     ? fp_err
                                     : __fadd_ru(s_proj, __fadd_ru(__fmul_ru(rb, max_act), __fadd_ru(act_no, fp_err))) * 1.00002f;
            my_ub = fminf(ub_raw, t_ub);
            my_lb = fmaxf(0.0f, s_proj - (rb * max_all + tot_no + fp_err) * 1.00002f);
        }
        out_block_ub[b0 + lane] = my_ub;
    }

    float g_lb_max = (lane < cnt) ? my_lb : 0.0f;
    float g_ub_max = (lane < cnt) ? my_ub : 0.0f;
#pragma unroll
    for (int o = 8; o > 0; o >>= 1) {
        g_lb_max = fmaxf(g_lb_max, __shfl_xor_sync(0xffffffffu, g_lb_max, o));
        g_ub_max = fmaxf(g_ub_max, __shfl_xor_sync(0xffffffffu, g_ub_max, o));
    }
    if (lane == 0) {
        out_g_max_lb[g] = g_lb_max;
        out_g_ub[g] = g_ub_max;
    }
}

__device__ __forceinline__ uint32_t v5_order_key(float s) {
    if (!isfinite(s) || s <= 0.0f) return 0u;
    const uint32_t b = __float_as_uint(s + 0.0f);
    return (b & 0x80000000u) ? ~b : (b | 0x80000000u);
}

__global__ void __launch_bounds__(256) v5_group_radix_tau_kernel(
    const float* __restrict__ vals,
    int n, int k_need,
    float* __restrict__ tau_out,
    bool take_max_with_existing) {

    const int tid = threadIdx.x;
    if (n < k_need || k_need <= 0) {
        if (tid == 0 && !take_max_with_existing) *tau_out = -1.0f;
        return;
    }
    __shared__ int hist[256];
    __shared__ int s_digit, s_above;
    uint32_t prefix = 0;
    int above = 0;
    for (int shift = 24; shift >= 0; shift -= 8) {
        hist[tid] = 0;
        __syncthreads();
        const uint32_t hi_mask = (shift == 24) ? 0u : (0xffffffffu << (shift + 8));
        for (int i = tid; i < n; i += 256) {
            const uint32_t k = v5_order_key(vals[i]);
            if ((k & hi_mask) == (prefix & hi_mask)) atomicAdd(&hist[(k >> shift) & 255], 1);
        }
        __syncthreads();
        if (tid == 0) {
            int cum = above, d = 255;
            for (; d > 0; --d) {
                if (cum + hist[d] >= k_need) break;
                cum += hist[d];
            }
            s_digit = d;
            s_above = cum;
        }
        __syncthreads();
        prefix |= (uint32_t)s_digit << shift;
        above = s_above;
        __syncthreads();
    }
    if (tid == 0) {
        const uint32_t b = (prefix & 0x80000000u) ? (prefix & ~0x80000000u) : ~prefix;
        const float kth = __uint_as_float(b);
        const float res = (prefix > 0x80000000u && isfinite(kth) && kth > 0.0f) ? kth : -1.0f;
        *tau_out = take_max_with_existing ? fmaxf(*tau_out, res) : res;
    }
}

__global__ void __launch_bounds__(256) v5_ballot_l0_sparse_kernel(
    const float* __restrict__ keys,
    const float* __restrict__ q,
    const float* __restrict__ block_ub,
    const float* __restrict__ tau_in,
    int n_blocks,
    float* __restrict__ out_scores,
    int* __restrict__ l0_eval_counter) {

    __shared__ float s_q[H][D];
    const int tid = threadIdx.x;
    const int warp = tid >> 5;
    const int lane = tid & 31;
    for (int i = tid; i < H * D; i += 256) s_q[i / D][i % D] = q[i];
    __syncthreads();

    const float tau = *tau_in;
    const int base_b = (blockIdx.x * 8 + warp) * 32;
    const int my_b = base_b + lane;
    const float my_ub = (my_b < n_blocks) ? block_ub[my_b] : -1.0f;
    const bool keep = (my_b < n_blocks) && (tau <= 0.0f || !isfinite(my_ub) || my_ub >= tau);
    if (my_b < n_blocks && !keep) out_scores[my_b] = -1.0f;

    uint32_t mask = __ballot_sync(0xffffffffu, keep);
    while (mask != 0u) {
        const int bit = __ffs(mask) - 1;
        mask &= (mask - 1u);
        const int b = base_b + bit;
        const float4 k4 = *reinterpret_cast<const float4*>(keys + (size_t)b * D + lane * 4);
        float score = 0.0f;
#pragma unroll
        for (int h = 0; h < H; ++h) {
            const float4 q4 = *reinterpret_cast<const float4*>(&s_q[h][lane * 4]);
            float d = k4.x * q4.x + k4.y * q4.y + k4.z * q4.z + k4.w * q4.w;
#pragma unroll
            for (int o = 16; o > 0; o >>= 1) d += __shfl_xor_sync(0xffffffffu, d, o);
            score += (d > 0.0f) ? d : 0.0f;
        }
        if (lane == 0) {
            out_scores[b] = score;
            atomicAdd(l0_eval_counter, 1);
        }
    }
}

// ---------------------------------------------------------------------------
// Host builder (INT8 basis with exact post-quantization residual & Gram certification!)
// ---------------------------------------------------------------------------
static void build_v5_host(const float* keys, int n_blocks, V5DeviceMeta& dm) {
    const int ng = (n_blocks + GSIZE - 1) / GSIZE;
    std::vector<__half> h_c1h((size_t)ng * D);
    std::vector<int8_t> h_uq8((size_t)ng * RANK * D, 0);
    std::vector<__half> h_ush((size_t)ng * RANK);
    std::vector<__half> h_alph((size_t)ng * GSIZE * RANK);
    std::vector<__half> h_rph((size_t)ng * GSIZE);
    std::vector<float> h_no((size_t)ng * RANK, 0.0f);
    std::vector<float> h_gerr(ng, 0.0f);
    std::vector<float> h_r1(ng, 0.0f);
    std::vector<float> h_max_kn(ng, 0.0f);

    for (int g = 0; g < ng; ++g) {
        const int b0 = g * GSIZE;
        const int cnt = std::min(GSIZE, n_blocks - b0);
        std::vector<float> c_f(D, 0.0f);
        for (int d = 0; d < D; ++d) {
            double lo = keys[(size_t)b0 * D + d], hi = lo;
            for (int i = 1; i < cnt; ++i) {
                double v = keys[(size_t)(b0 + i) * D + d];
                if (v < lo) lo = v;
                if (v > hi) hi = v;
            }
            __half hc = __float2half((float)(0.5 * (lo + hi)));
            h_c1h[(size_t)g * D + d] = hc;
            c_f[d] = __half2float(hc);
        }
        std::vector<double> delta((size_t)cnt * D);
        double max_r = 0.0, max_kn = 0.0;
        for (int i = 0; i < cnt; ++i) {
            double r2 = 0.0, kn2 = 0.0;
            for (int d = 0; d < D; ++d) {
                double kv = keys[(size_t)(b0 + i) * D + d];
                double df = kv - (double)c_f[d];
                delta[(size_t)i * D + d] = df;
                r2 += df * df;
                kn2 += kv * kv;
            }
            max_r = std::max(max_r, std::sqrt(r2));
            max_kn = std::max(max_kn, std::sqrt(kn2));
        }
        h_r1[g] = (float)(max_r * (1.0 + 1e-5));
        h_max_kn[g] = (float)(max_kn * (1.0 + 1e-5));

        std::vector<double> work = delta;
        std::vector<float> u_f((size_t)RANK * D, 0.0f);
        int rank = 0;
        for (int j = 0; j < RANK; ++j) {
            int bi = 0; double bn = -1.0;
            for (int i = 0; i < cnt; ++i) {
                double n2 = 0.0;
                for (int d = 0; d < D; ++d) n2 += work[(size_t)i * D + d] * work[(size_t)i * D + d];
                if (n2 > bn) { bn = n2; bi = i; }
            }
            if (bn <= 1e-12) break;
            std::vector<double> u(D), nxt(D);
            double inv = 1.0 / std::sqrt(bn);
            for (int d = 0; d < D; ++d) u[d] = work[(size_t)bi * D + d] * inv;
            for (int it = 0; it < 4; ++it) {
                std::fill(nxt.begin(), nxt.end(), 0.0);
                for (int i = 0; i < cnt; ++i) {
                    double dot = 0.0;
                    for (int d = 0; d < D; ++d) dot += work[(size_t)i * D + d] * u[d];
                    for (int d = 0; d < D; ++d) nxt[d] += dot * work[(size_t)i * D + d];
                }
                for (int p = 0; p < rank; ++p) {
                    const float* up = &u_f[(size_t)p * D];
                    double dot = 0.0;
                    for (int d = 0; d < D; ++d) dot += nxt[d] * up[d];
                    for (int d = 0; d < D; ++d) nxt[d] -= dot * up[d];
                }
                double n2 = 0.0;
                for (int d = 0; d < D; ++d) n2 += nxt[d] * nxt[d];
                if (n2 <= 1e-12) break;
                double invn = 1.0 / std::sqrt(n2);
                for (int d = 0; d < D; ++d) u[d] = nxt[d] * invn;
            }
            // Symmetric INT8 quantization + exact post-quantization reconstruction into u_f!
            double n2 = 0.0;
            for (int d = 0; d < D; ++d) n2 += u[d] * u[d];
            double invn = (n2 > 0.0) ? (1.0 / std::sqrt(n2)) : 0.0;
            double amax = 0.0;
            for (int d = 0; d < D; ++d) { u[d] *= invn; amax = std::max(amax, std::fabs(u[d])); }
            __half hsc = __float2half((float)(amax / 127.0));
            float sc = __half2float(hsc);
            h_ush[(size_t)g * RANK + rank] = hsc;
            for (int d = 0; d < D; ++d) {
                int qv = (sc > 0.0f) ? (int)std::lrint(u[d] / (double)sc) : 0;
                qv = std::max(-127, std::min(127, qv));
                h_uq8[((size_t)g * RANK + rank) * D + d] = (int8_t)qv;
                u_f[(size_t)rank * D + d] = (float)qv * sc;
            }
            const float* dst = &u_f[(size_t)rank * D];
            for (int i = 0; i < cnt; ++i) {
                double dot = 0.0;
                for (int d = 0; d < D; ++d) dot += work[(size_t)i * D + d] * dst[d];
                for (int d = 0; d < D; ++d) work[(size_t)i * D + d] -= dot * dst[d];
            }
            ++rank;
        }
        double ge2 = 0.0;
        for (int j1 = 0; j1 < rank; ++j1) {
            for (int j2 = 0; j2 < rank; ++j2) {
                double d = 0.0;
                for (int dd = 0; dd < D; ++dd) d += (double)u_f[(size_t)j1 * D + dd] * (double)u_f[(size_t)j2 * D + dd];
                double df = d - ((j1 == j2) ? 1.0 : 0.0);
                ge2 += df * df;
            }
        }
        h_gerr[g] = (float)(std::sqrt(ge2) * (1.0 + 1e-5));

        for (int i = 0; i < cnt; ++i) {
            std::vector<double> rv(D);
            for (int d = 0; d < D; ++d) rv[d] = delta[(size_t)i * D + d];
            for (int j = 0; j < rank; ++j) {
                const float* uj = &u_f[(size_t)j * D];
                double a = 0.0;
                for (int d = 0; d < D; ++d) a += rv[d] * uj[d];
                __half ha = __float2half((float)a);
                h_alph[((size_t)g * GSIZE + i) * RANK + j] = ha;
                float af = __half2float(ha);
                for (int d = 0; d < D; ++d) rv[d] -= (double)af * (double)uj[d];
            }
            double rp2 = 0.0;
            for (int d = 0; d < D; ++d) rp2 += rv[d] * rv[d];
            float rp_up = (float)(std::sqrt(rp2) * (1.0 + 1e-3) + 1e-4);
            h_rph[(size_t)g * GSIZE + i] = __float2half_ru(rp_up);
            for (int j = 0; j < rank; ++j) {
                const float* uj = &u_f[(size_t)j * D];
                double ur = 0.0;
                for (int d = 0; d < D; ++d) ur += (double)uj[d] * rv[d];
                h_no[(size_t)g * RANK + j] = std::max(h_no[(size_t)g * RANK + j], (float)(std::fabs(ur) * (1.0 + 1e-5)));
            }
        }
    }

    CHECK_CUDA(cudaMalloc(&dm.c1_h, h_c1h.size() * sizeof(__half)));
    CHECK_CUDA(cudaMalloc(&dm.u_basis_q8, h_uq8.size() * sizeof(int8_t)));
    CHECK_CUDA(cudaMalloc(&dm.u_scale_h, h_ush.size() * sizeof(__half)));
    CHECK_CUDA(cudaMalloc(&dm.proj_alpha_h, h_alph.size() * sizeof(__half)));
    CHECK_CUDA(cudaMalloc(&dm.block_r_perp_h, h_rph.size() * sizeof(__half)));
    CHECK_CUDA(cudaMalloc(&dm.non_orth, h_no.size() * sizeof(float)));
    CHECK_CUDA(cudaMalloc(&dm.basis_gram_err, h_gerr.size() * sizeof(float)));
    CHECK_CUDA(cudaMalloc(&dm.r1, h_r1.size() * sizeof(float)));
    CHECK_CUDA(cudaMalloc(&dm.max_kn, h_max_kn.size() * sizeof(float)));
    CHECK_CUDA(cudaMalloc(&dm.hist_ub, (size_t)TEMP_W * ng * sizeof(float)));
    CHECK_CUDA(cudaMalloc(&dm.hist_lb, (size_t)TEMP_W * ng * sizeof(float)));

    CHECK_CUDA(cudaMemcpy(dm.c1_h, h_c1h.data(), h_c1h.size() * sizeof(__half), cudaMemcpyHostToDevice));
    CHECK_CUDA(cudaMemcpy(dm.u_basis_q8, h_uq8.data(), h_uq8.size() * sizeof(int8_t), cudaMemcpyHostToDevice));
    CHECK_CUDA(cudaMemcpy(dm.u_scale_h, h_ush.data(), h_ush.size() * sizeof(__half), cudaMemcpyHostToDevice));
    CHECK_CUDA(cudaMemcpy(dm.proj_alpha_h, h_alph.data(), h_alph.size() * sizeof(__half), cudaMemcpyHostToDevice));
    CHECK_CUDA(cudaMemcpy(dm.block_r_perp_h, h_rph.data(), h_rph.size() * sizeof(__half), cudaMemcpyHostToDevice));
    CHECK_CUDA(cudaMemcpy(dm.non_orth, h_no.data(), h_no.size() * sizeof(float), cudaMemcpyHostToDevice));
    CHECK_CUDA(cudaMemcpy(dm.basis_gram_err, h_gerr.data(), h_gerr.size() * sizeof(float), cudaMemcpyHostToDevice));
    CHECK_CUDA(cudaMemcpy(dm.r1, h_r1.data(), h_r1.size() * sizeof(float), cudaMemcpyHostToDevice));
    CHECK_CUDA(cudaMemcpy(dm.max_kn, h_max_kn.data(), h_max_kn.size() * sizeof(float), cudaMemcpyHostToDevice));
}

static void run_bench_for_k(int K, int N, const float* d_keys, const V5DeviceMeta& dm,
                            const std::vector<float>& qA, const std::vector<float>& qB) {
    const int ng = (N + GSIZE - 1) / GSIZE;
    std::mt19937 rng(123 + K);
    std::normal_distribution<float> nd(0.0f, 1.0f);

    float *d_q, *d_scores_ref, *d_scores_v5, *d_GQ, *d_tau, *d_tau_temp, *d_b_ub, *d_g_max_lb, *d_g_ub, *d_t_lb;
    float *d_r_ub_sub, *d_r_ub_norms, *d_r_lb_sub, *d_r_lb_norms, *d_lam;
    int *d_l0_cnt, *d_tpruned;
    CHECK_CUDA(cudaMalloc(&d_q, H * D * sizeof(float)));
    CHECK_CUDA(cudaMalloc(&d_scores_ref, N * sizeof(float)));
    CHECK_CUDA(cudaMalloc(&d_scores_v5, N * sizeof(float)));
    CHECK_CUDA(cudaMalloc(&d_GQ, H * H * sizeof(float)));
    CHECK_CUDA(cudaMalloc(&d_tau, sizeof(float)));
    CHECK_CUDA(cudaMalloc(&d_tau_temp, sizeof(float)));
    CHECK_CUDA(cudaMalloc(&d_b_ub, N * sizeof(float)));
    CHECK_CUDA(cudaMalloc(&d_g_max_lb, ng * sizeof(float)));
    CHECK_CUDA(cudaMalloc(&d_g_ub, ng * sizeof(float)));
    CHECK_CUDA(cudaMalloc(&d_t_lb, ng * sizeof(float)));
    CHECK_CUDA(cudaMalloc(&d_r_ub_sub, 16 * D * sizeof(float)));
    CHECK_CUDA(cudaMalloc(&d_r_ub_norms, 16 * sizeof(float)));
    CHECK_CUDA(cudaMalloc(&d_r_lb_sub, 16 * D * sizeof(float)));
    CHECK_CUDA(cudaMalloc(&d_r_lb_norms, 16 * sizeof(float)));
    CHECK_CUDA(cudaMalloc(&d_lam, TEMP_W * sizeof(float)));
    CHECK_CUDA(cudaMalloc(&d_l0_cnt, sizeof(int)));
    CHECK_CUDA(cudaMalloc(&d_tpruned, sizeof(int)));

    const float u24 = 5.9604644775390625e-8f;
    const float gamma13 = (13.0f * u24) / (1.0f - 13.0f * u24);

    cudaEvent_t e0, e1;
    CHECK_CUDA(cudaEventCreate(&e0));
    CHECK_CUDA(cudaEventCreate(&e1));

    std::vector<std::vector<float>> q_hist;
    std::vector<float> q_l2_hist;
    int ring_head = 0;

    double tot_ref_us = 0.0, tot_v5_us = 0.0, tot_l0 = 0.0, tot_tp = 0.0;
    const int steps = 8;

    std::printf("\n--- Running 1M-Token Benchmark: K = %d blocks (%d KV tokens) ---\n", K, K * 4);
    for (int t = 0; t < steps; ++t) {
        float wA = 0.6f + 0.4f * std::fabs(std::cos(0.7f * t));
        float wB = 0.3f + 0.5f * std::fabs(std::sin(0.7f * t));
        float scale = (t % 2 == 0) ? 1.35f : 0.75f;
        std::vector<float> qt(H * D), GQ(H * H);
        for (int i = 0; i < H * D; ++i) qt[i] = scale * (wA * qA[i] + wB * qB[i]) + 0.005f * nd(rng);
        float q_l2_sum = 0.0f;
        for (int h = 0; h < H; ++h) {
            double s = 0.0;
            for (int d = 0; d < D; ++d) s += (double)qt[h * D + d] * qt[h * D + d];
            q_l2_sum += (float)std::sqrt(s);
            for (int h2 = 0; h2 < H; ++h2) {
                double gq = 0.0;
                for (int d = 0; d < D; ++d) gq += (double)qt[h * D + d] * qt[h2 * D + d];
                GQ[h * H + h2] = (float)gq;
            }
        }
        CHECK_CUDA(cudaMemcpy(d_q, qt.data(), H * D * sizeof(float), cudaMemcpyHostToDevice));
        CHECK_CUDA(cudaMemcpy(d_GQ, GQ.data(), H * H * sizeof(float), cudaMemcpyHostToDevice));

        // Solve 4x4 NNLS on host (< 1 us!) for Signed Positive-Cone Temporal Hull
        const int W = (int)q_hist.size();
        float h_lam[TEMP_W] = {};
        int best_a = -1;
        float best_a_lam = 0.0f;
        float hist_err_coeff = 0.0f, anchor_err_coeff = 0.0f;
        if (W > 0) {
            double G[TEMP_W][TEMP_W] = {}, rhs[TEMP_W] = {};
            const int QN = H * D;
            double qn2 = 0.0;
            for (int i = 0; i < QN; ++i) qn2 += (double)qt[i] * qt[i];
            double best_r2 = 1e300;
            for (int a = 0; a < W; ++a) {
                double r = 0.0;
                for (int i = 0; i < QN; ++i) r += (double)qt[i] * q_hist[a][i];
                rhs[a] = r;
                for (int b = a; b < W; ++b) {
                    double dot = 0.0;
                    for (int i = 0; i < QN; ++i) dot += (double)q_hist[a][i] * q_hist[b][i];
                    G[a][b] = G[b][a] = dot;
                }
                if (G[a][a] > 0.0) {
                    double l = std::max(0.0, rhs[a] / G[a][a]);
                    double r2 = std::max(0.0, qn2 - 2.0 * l * rhs[a] + l * l * G[a][a]);
                    if (r2 < best_r2) { best_r2 = r2; best_a = a; best_a_lam = (float)l; }
                }
            }
            if (best_a >= 0) h_lam[best_a] = best_a_lam;
            for (int it = 0; it < 12; ++it) {
                for (int a = 0; a < W; ++a) {
                    if (G[a][a] <= 0.0) { h_lam[a] = 0.0f; continue; }
                    double num = rhs[a];
                    for (int b = 0; b < W; ++b) if (b != a) num -= G[a][b] * (double)h_lam[b];
                    h_lam[a] = (float)std::max(0.0, num / G[a][a]);
                }
            }
            std::vector<float> r_ub_sub(16 * D, 0.0f), r_ub_norms(16, 0.0f);
            std::vector<float> r_lb_sub(16 * D, 0.0f), r_lb_norms(16, 0.0f);
            std::vector<double> rub(QN), rlb(QN);
            for (int i = 0; i < QN; ++i) {
                double v = qt[i];
                for (int w = 0; w < W; ++w) v -= (double)h_lam[w] * q_hist[w][i];
                rub[i] = v;
                rlb[i] = (best_a >= 0) ? ((double)qt[i] - (double)best_a_lam * q_hist[best_a][i]) : 0.0;
            }
            for (int m = 1; m < 16; ++m) {
                double nu = 0.0, nl = 0.0;
                for (int d = 0; d < D; ++d) {
                    double su = 0.0, sl = 0.0;
                    for (int h = 0; h < H; ++h) if (m & (1 << h)) { su += rub[h * D + d]; sl += rlb[h * D + d]; }
                    r_ub_sub[m * D + d] = (float)su; nu += su * su;
                    r_lb_sub[m * D + d] = (float)sl; nl += sl * sl;
                }
                r_ub_norms[m] = (float)(std::sqrt(nu) * (1.0 + 1e-5));
                r_lb_norms[m] = (float)(std::sqrt(nl) * (1.0 + 1e-5));
            }
            float q_sum_w = q_l2_sum;
            for (int w = 0; w < W; ++w) q_sum_w += h_lam[w] * q_l2_hist[w];
            hist_err_coeff = 11.3137085f * q_sum_w * gamma13;
            anchor_err_coeff = (best_a >= 0) ? (11.3137085f * (q_l2_sum + best_a_lam * q_l2_hist[best_a]) * gamma13) : 0.0f;
            CHECK_CUDA(cudaMemcpy(d_lam, h_lam, TEMP_W * sizeof(float), cudaMemcpyHostToDevice));
            CHECK_CUDA(cudaMemcpy(d_r_ub_sub, r_ub_sub.data(), 16 * D * sizeof(float), cudaMemcpyHostToDevice));
            CHECK_CUDA(cudaMemcpy(d_r_ub_norms, r_ub_norms.data(), 16 * sizeof(float), cudaMemcpyHostToDevice));
            CHECK_CUDA(cudaMemcpy(d_r_lb_sub, r_lb_sub.data(), 16 * D * sizeof(float), cudaMemcpyHostToDevice));
            CHECK_CUDA(cudaMemcpy(d_r_lb_norms, r_lb_norms.data(), 16 * sizeof(float), cudaMemcpyHostToDevice));
        }

        // Time Brute-Force
        brute_scores_kernel<<<(N + 7) / 8, 256>>>(d_keys, d_q, N, d_scores_ref);
        CHECK_CUDA(cudaDeviceSynchronize());
        CHECK_CUDA(cudaEventRecord(e0));
        for (int r = 0; r < 10; ++r) brute_scores_kernel<<<(N + 7) / 8, 256>>>(d_keys, d_q, N, d_scores_ref);
        CHECK_CUDA(cudaEventRecord(e1));
        CHECK_CUDA(cudaEventSynchronize(e1));
        float ref_ms = 0.0f;
        CHECK_CUDA(cudaEventElapsedTime(&ref_ms, e0, e1));

        // Time HYPER-PHOTON v5 GPU pipeline
        auto run_v5 = [&]() {
            CHECK_CUDA(cudaMemsetAsync(d_l0_cnt, 0, sizeof(int)));
            CHECK_CUDA(cudaMemsetAsync(d_tpruned, 0, sizeof(int)));
            const float* tau_t_ptr = nullptr;
            if (W > 0 && best_a >= 0) {
                v5_temporal_lb_kernel<<<(ng + 7) / 8, 256>>>(
                    dm.c1_h, dm.r1, dm.max_kn, dm.hist_lb + (size_t)best_a * ng,
                    d_r_lb_sub, d_r_lb_norms, best_a_lam, anchor_err_coeff, ng, d_t_lb);
                v5_group_radix_tau_kernel<<<1, 256>>>(d_t_lb, ng, K, d_tau_temp, false);
                tau_t_ptr = d_tau_temp;
            }
            v5_fused_l05_int8_kernel<<<(ng + 7) / 8, 256>>>(
                dm.c1_h, dm.r1, dm.max_kn, dm.u_basis_q8, dm.u_scale_h, dm.proj_alpha_h, dm.block_r_perp_h,
                dm.non_orth, dm.basis_gram_err, d_q, d_GQ, (W > 0 ? d_r_ub_sub : nullptr),
                (W > 0 ? d_r_ub_norms : nullptr), (W > 0 ? d_lam : nullptr), dm.hist_ub, tau_t_ptr,
                hist_err_coeff, q_l2_sum, W, ng, N, gamma13, d_b_ub, d_g_max_lb, d_g_ub, d_tpruned);
            v5_group_radix_tau_kernel<<<1, 256>>>(d_g_max_lb, ng, K, d_tau, false);
            if (W > 0 && best_a >= 0) {
                // Keep max(tau_spatial, tau_temp)
                v5_group_radix_tau_kernel<<<1, 256>>>(d_t_lb, ng, K, d_tau, true);
            }
            v5_ballot_l0_sparse_kernel<<<(N + 255) / 256, 256>>>(
                d_keys, d_q, d_b_ub, d_tau, N, d_scores_v5, d_l0_cnt);
        };
        run_v5();
        CHECK_CUDA(cudaDeviceSynchronize());
        CHECK_CUDA(cudaEventRecord(e0));
        for (int r = 0; r < 10; ++r) run_v5();
        CHECK_CUDA(cudaEventRecord(e1));
        CHECK_CUDA(cudaEventSynchronize(e1));
        float v5_ms = 0.0f;
        CHECK_CUDA(cudaEventElapsedTime(&v5_ms, e0, e1));

        // Update temporal history ring slot
        int slot = (W < TEMP_W) ? W : ring_head;
        CHECK_CUDA(cudaMemcpy(dm.hist_ub + (size_t)slot * ng, d_g_ub, ng * sizeof(float), cudaMemcpyDeviceToDevice));
        CHECK_CUDA(cudaMemcpy(dm.hist_lb + (size_t)slot * ng, d_g_max_lb, ng * sizeof(float), cudaMemcpyDeviceToDevice));
        if (W < TEMP_W) { q_hist.push_back(qt); q_l2_hist.push_back(q_l2_sum); }
        else { q_hist[slot] = qt; q_l2_hist[slot] = q_l2_sum; ring_head = (ring_head + 1) % TEMP_W; }

        // Verify 100% Exact Top-K
        std::vector<float> h_ref(N), h_v5(N);
        int h_l0 = 0, h_tp = 0;
        CHECK_CUDA(cudaMemcpy(h_ref.data(), d_scores_ref, N * sizeof(float), cudaMemcpyDeviceToHost));
        CHECK_CUDA(cudaMemcpy(h_v5.data(), d_scores_v5, N * sizeof(float), cudaMemcpyDeviceToHost));
        CHECK_CUDA(cudaMemcpy(&h_l0, d_l0_cnt, sizeof(int), cudaMemcpyDeviceToHost));
        CHECK_CUDA(cudaMemcpy(&h_tp, d_tpruned, sizeof(int), cudaMemcpyDeviceToHost));

        auto topk_of = [&](const std::vector<float>& sc) {
            std::vector<std::pair<float, int>> v(N);
            for (int i = 0; i < N; ++i) v[i] = {std::isnan(sc[i]) ? -1.0f : sc[i], i};
            std::partial_sort(v.begin(), v.begin() + K, v.end(), [](const auto& a, const auto& b) {
                return a.first != b.first ? (a.first > b.first) : (a.second < b.second);
            });
            std::vector<int> ids(K);
            for (int i = 0; i < K; ++i) ids[i] = v[i].second;
            return ids;
        };
        bool exact = (topk_of(h_ref) == topk_of(h_v5));
        double ref_us = ref_ms * 100.0;
        double v5_us = v5_ms * 100.0;
        tot_ref_us += ref_us; tot_v5_us += v5_us; tot_l0 += h_l0; tot_tp += h_tp;
        std::printf("Step %2d | Brute=%6.1f us | v5=%6.1f us (%.2fx) | TempPruned=%5d/%d | L0=%5d/%d (%.2f%%) | Exact=%s\n",
                    t, ref_us, v5_us, ref_us / v5_us, h_tp, ng, h_l0, N, 100.0 * h_l0 / N, exact ? "OK" : "FAIL");
        if (!exact) std::exit(2);
    }

    std::printf("=== Summary K=%d (%d tok): Brute=%.1f us | v5=%.1f us (%.2fx!) | AvgTemp=%5.1f/%d | AvgL0=%.2f%% ===\n",
                K, K * 4, tot_ref_us / steps, tot_v5_us / steps, tot_ref_us / tot_v5_us,
                tot_tp / steps, ng, 100.0 * (tot_l0 / steps) / N);

    cudaFree(d_q); cudaFree(d_scores_ref); cudaFree(d_scores_v5); cudaFree(d_GQ);
    cudaFree(d_tau); cudaFree(d_tau_temp); cudaFree(d_b_ub); cudaFree(d_g_max_lb);
    cudaFree(d_g_ub); cudaFree(d_t_lb); cudaFree(d_r_ub_sub); cudaFree(d_r_ub_norms);
    cudaFree(d_r_lb_sub); cudaFree(d_r_lb_norms); cudaFree(d_lam); cudaFree(d_l0_cnt); cudaFree(d_tpruned);
    cudaEventDestroy(e0); cudaEventDestroy(e1);
}

int main() {
    int dev = 0;
    CHECK_CUDA(cudaGetDevice(&dev));
    cudaDeviceProp prop;
    CHECK_CUDA(cudaGetDeviceProperties(&prop, dev));
    std::printf("GPU Device: %s (sm_%d%d, L2=%.1f MB)\n",
                prop.name, prop.major, prop.minor, prop.l2CacheSize / (1024.0 * 1024.0));

    const int N = 262144; // 1,048,576 KV tokens (134.2 MB keys vs 15.2 MB v5 INT8 metadata = 8.8x!)
    const int ng = (N + GSIZE - 1) / GSIZE;
    std::mt19937 rng(42);
    std::normal_distribution<float> nd(0.0f, 1.0f);

    std::vector<float> h_keys((size_t)N * D);
    for (int g = 0; g < ng; ++g) {
        std::vector<float> c(D);
        for (int d = 0; d < D; ++d) c[d] = 0.8f * nd(rng);
        std::vector<float> B(4 * D);
        for (int j = 0; j < 4; ++j) {
            float n2 = 0.0f;
            for (int d = 0; d < D; ++d) { B[j * D + d] = nd(rng); n2 += B[j * D + d] * B[j * D + d]; }
            float inv = 1.0f / std::sqrt(n2);
            for (int d = 0; d < D; ++d) B[j * D + d] *= inv;
        }
        for (int i = 0; i < GSIZE; ++i) {
            float coeff[4] = {1.8f * nd(rng), 1.4f * nd(rng), 1.1f * nd(rng), 0.8f * nd(rng)};
            float* kb = &h_keys[(size_t)(g * GSIZE + i) * D];
            for (int d = 0; d < D; ++d) {
                float v = c[d] + 0.015f * nd(rng);
                for (int j = 0; j < 4; ++j) v += coeff[j] * B[j * D + d];
                kb[d] = v;
            }
        }
    }

    float* d_keys;
    CHECK_CUDA(cudaMalloc(&d_keys, (size_t)N * D * sizeof(float)));
    CHECK_CUDA(cudaMemcpy(d_keys, h_keys.data(), (size_t)N * D * sizeof(float), cudaMemcpyHostToDevice));

    V5DeviceMeta dm{};
    build_v5_host(h_keys.data(), N, dm);

    std::vector<float> qA(H * D), qB(H * D);
    for (int i = 0; i < H * D; ++i) { qA[i] = 0.25f * nd(rng); qB[i] = 0.25f * nd(rng); }

    // Test BOTH K=64 (256 tokens) AND engine-real K=512 (2048 tokens)!
    run_bench_for_k(64, N, d_keys, dm, qA, qB);
    run_bench_for_k(512, N, d_keys, dm, qA, qB);
    return 0;
}
