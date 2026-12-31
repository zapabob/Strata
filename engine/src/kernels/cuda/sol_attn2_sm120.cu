// src/kernels/cuda/sol_attn2_sm120.cu - Clean-room MIT Blackwell (sm_120a / sm_121a) Sol-Attn2 kernels.
//
// MIT License
// Copyright (c) 2026 Niko1221 and the Strata contributors
//
// Implements Sol-Attn2 (arXiv:2612.45446v1) on NVIDIA Blackwell SM120/SM121 Tensor Cores:
//   - mma.sync.aligned.kind::mxf4nvf4.block_scale.scale_vec::4X.m16n8k64.row.col.f32.e2m1.e2m1.f32.ue4m3
//   - cvt.rn.satfinite.e4m3x2.f32 (Sol-Exp FP8 subnormal direct bit-packing, Eq. 11)
//   - Phase-1 pooled-query routing s_hat_ij = Q_bar_i * K_tilde_j^T (Eq. 2, 1/64 compute)
//   - cp.async.cg.shared.global 2-stage double-buffering on dK slices and V^T tiles
//   - Direct Strata QSA paged-KV FP16 prefill hook (STRATA_SOL_ATTN2=1, opt-in)
#include "strata/kernels/sol_attn2_sm120.hpp"
#include "strata/core/emulate.hpp"

#include <cuda_fp16.h>
#include <cuda_fp4.h>
#include <cuda_fp8.h>
#include <cuda_runtime.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>

namespace strata::kernels::sol_attn2 {
namespace {

constexpr float kLog2E = 1.44269504088896340736f;
constexpr float kInvSolExpNorm = 1.0f / 384.0f;  // 1 / (6 * 2^6), aligns Sol-Exp weights to 2^(z - m_row)
constexpr int kSmStride = 48;                    // 32B NVFP4 slice + 16B pad (bank-conflict-free ldmatrix)
constexpr int kMaxCoarseBatch = 16;              // 16 key blocks scored per outer tile

#if defined(__CUDA_ARCH__) && (__CUDA_ARCH__ >= 1200) && (__CUDA_ARCH__ < 1300)
#define STRATA_SOL_ATTN2_DEV 1
#endif

__host__ __device__ __forceinline__ size_t align256(size_t x) {
    return (x + 255u) & ~size_t(255u);
}

#if defined(STRATA_SOL_ATTN2_DEV)

__device__ __forceinline__ uint32_t smem_u32(const void* p) {
    return (uint32_t) __cvta_generic_to_shared(p);
}

__device__ __forceinline__ void cp16_async(void* dst_smem, const void* src_glob) {
    const uint32_t d = smem_u32(dst_smem);
    asm volatile("cp.async.cg.shared.global [%0], [%1], 16;\n" :: "r"(d), "l"(src_glob));
}

__device__ __forceinline__ void cp_commit() { asm volatile("cp.async.commit_group;\n"); }
__device__ __forceinline__ void cp_wait0() { asm volatile("cp.async.wait_group 0;\n"); }

__device__ __forceinline__ void ldsm4(uint32_t (&r)[4], const void* src_smem) {
    const uint32_t a = smem_u32(src_smem);
    asm volatile("ldmatrix.sync.aligned.m8n8.x4.shared.b16 {%0, %1, %2, %3}, [%4];\n"
                 : "=r"(r[0]), "=r"(r[1]), "=r"(r[2]), "=r"(r[3])
                 : "r"(a));
}

__device__ __forceinline__ void mma_nvfp4_m16n8k64(float (&d)[4], const uint32_t (&a)[4], uint32_t b0, uint32_t b1,
                                                   uint32_t sfa, uint32_t sfb) {
    asm volatile(
        "mma.sync.aligned.kind::mxf4nvf4.block_scale.scale_vec::4X.m16n8k64.row.col.f32.e2m1.e2m1.f32.ue4m3 "
        "{%0, %1, %2, %3}, {%4, %5, %6, %7}, {%8, %9}, {%0, %1, %2, %3}, "
        "%10, {0, 0}, %11, {0, 0};\n"
        : "+f"(d[0]), "+f"(d[1]), "+f"(d[2]), "+f"(d[3])
        : "r"(a[0]), "r"(a[1]), "r"(a[2]), "r"(a[3]), "r"(b0), "r"(b1), "r"(sfa), "r"(sfb));
}

__device__ __forceinline__ void mma_f16_m16n8k16(float (&d)[4], const uint32_t (&a)[4], uint32_t b0, uint32_t b1) {
    asm volatile(
        "mma.sync.aligned.m16n8k16.row.col.f32.f16.f16.f32 "
        "{%0, %1, %2, %3}, {%4, %5, %6, %7}, {%8, %9}, {%0, %1, %2, %3};\n"
        : "+f"(d[0]), "+f"(d[1]), "+f"(d[2]), "+f"(d[3])
        : "r"(a[0]), "r"(a[1]), "r"(a[2]), "r"(a[3]), "r"(b0), "r"(b1));
}

__device__ __forceinline__ uint8_t encode_ue4m3(float x, float& decoded) {
    if (!(x > 0.0f)) {
        decoded = 0.0f;
        return 0u;
    }
    const float clamped = fminf(x, 448.0f);
    const __nv_fp8_e4m3 fp8(clamped);
    decoded = (float) fp8;
    return fp8.__x;
}

__device__ __forceinline__ float decode_ue4m3(uint8_t b) {
    if (b == 0u || b >= 127u) return 0.0f;
    const uint32_t exp = (uint32_t) (b >> 3) & 0x0Fu;
    const uint32_t man = (uint32_t) b & 0x07u;
    if (exp == 0u) return ldexpf((float) man, -9);
    return ldexpf((float) (8u + man), (int) exp - 10);
}

__device__ __forceinline__ float decode_e2m1_pos(uint32_t c) {
    static constexpr float kLut[8] = {0.0f, 0.5f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f, 6.0f};
    return kLut[c & 7u];
}

__device__ __forceinline__ float decode_e2m1_signed(uint32_t c) {
    const float mag = decode_e2m1_pos(c & 7u);
    return (c & 8u) ? -mag : mag;
}

__device__ __forceinline__ uint8_t pack_e2m1x2(float v_lo, float v_hi) {
    const __nv_fp4x2_e2m1 q2(make_float2(v_lo, v_hi));
    return q2.__x;
}

// Sol-Exp Eq. (11): convert two scaled code indices (u_lo/512, u_hi/512) in [0, 7/512] directly into
// one packed NVFP4 byte (low nibble = c_lo, high nibble = c_hi) via FP8 E4M3 subnormal conversion.
__device__ __forceinline__ uint8_t sol_exp_pack2_e4m3_subnormal(float u_lo_div512, float u_hi_div512) {
    const float c_lo = fminf(fmaxf(u_lo_div512, 0.0f), 7.0f / 512.0f);
    const float c_hi = fminf(fmaxf(u_hi_div512, 0.0f), 7.0f / 512.0f);
    uint16_t e4m3_pair = 0;
    asm volatile("cvt.rn.satfinite.e4m3x2.f32 %0, %1, %2;\n" : "=h"(e4m3_pair) : "f"(c_hi), "f"(c_lo));
    return (uint8_t) ((e4m3_pair & 0x000Fu) | ((e4m3_pair >> 4) & 0x00F0u));
}

__device__ __forceinline__ void warp_quantize_row_nvfp4(const float* s_row, int D, uint8_t* dst_qs,
                                                        uint8_t* dst_sc, float* dst_g, float* s_dequant_out) {
    const int lane = threadIdx.x & 31;
    const int n_slices = D / 64;

    float am = 0.0f;
    for (int i = lane; i < D; i += 32) {
        const float v = s_row[i];
        am = fmaxf(am, isfinite(v) ? fabsf(v) : 0.0f);
    }
#pragma unroll
    for (int o = 16; o > 0; o >>= 1) am = fmaxf(am, __shfl_xor_sync(0xffffffffu, am, o));

    const float g_row = (am > 0.0f && isfinite(am)) ? (am * (1.0f / (6.0f * 448.0f))) : 0.0f;
    const float inv_6g = (g_row > 0.0f) ? (1.0f / (6.0f * g_row)) : 0.0f;
    if (lane == 0 && dst_g != nullptr) *dst_g = g_row;

    const int sub = lane >> 3;
    const int j = lane & 7;
    for (int sl = 0; sl < n_slices; ++sl) {
        const int base = sl * 64 + sub * 16 + 2 * j;
        const float r0 = s_row[base];
        const float r1 = s_row[base + 1];
        const float v0 = isfinite(r0) ? r0 : 0.0f;
        const float v1 = isfinite(r1) ? r1 : 0.0f;

        float am_sub = fmaxf(fabsf(v0), fabsf(v1));
#pragma unroll
        for (int o = 4; o > 0; o >>= 1) am_sub = fmaxf(am_sub, __shfl_xor_sync(0xffffffffu, am_sub, o));

        float s_sub = 0.0f;
        const uint8_t d_code = encode_ue4m3(am_sub * inv_6g, s_sub);
        const float denom = g_row * s_sub;
        const float inv = (denom > 0.0f && isfinite(denom)) ? (1.0f / denom) : 0.0f;
        const uint8_t packed = pack_e2m1x2(v0 * inv, v1 * inv);

        dst_qs[sl * 32 + lane] = packed;
        if (j == 0) dst_sc[sl * 4 + sub] = d_code;

        if (s_dequant_out != nullptr) {
            s_dequant_out[base] = decode_e2m1_signed(packed & 0x0Fu) * denom;
            s_dequant_out[base + 1] = decode_e2m1_signed((packed >> 4) & 0x0Fu) * denom;
        }
    }
}

#endif  // STRATA_SOL_ATTN2_DEV

// -----------------------------------------------------------------------------
// Kernel 1a: Quantize Q [H, L_q, D] (FP16) -> NVFP4 + Pooled Block Query Q_bar_i (Eq. 2)
// Grid: (ceil(L_q / 64), H), Block: 128 (4 warps)
// -----------------------------------------------------------------------------
__global__ void __launch_bounds__(128) sol_attn2_quantize_q_f16_kernel(
    const uint16_t* __restrict__ q_f16, int L_q, int D, int n_q_blocks,
    uint8_t* __restrict__ q_qs, uint8_t* __restrict__ q_sc, float* __restrict__ q_g,
    uint16_t* __restrict__ q_blk_mean) {
#if defined(STRATA_SOL_ATTN2_DEV)
    const int qb = (int) blockIdx.x;
    const int h = (int) blockIdx.y;
    const int q0 = qb * kBlockQ;
    if (q0 >= L_q) return;

    const int tid = threadIdx.x;
    const int warp = tid >> 5;
    const int lane = tid & 31;
    const int nq = min(kBlockQ, L_q - q0);

    __shared__ float s_row[4][256];
    __shared__ float s_wsum[4][256];
    for (int d = lane; d < D; d += 32) s_wsum[warp][d] = 0.0f;
    __syncwarp();

    const size_t head_row0 = (size_t) h * (size_t) L_q;
    for (int r = warp; r < nq; r += 4) {
        const size_t row_idx = head_row0 + (size_t) (q0 + r);
        const uint16_t* src = q_f16 + row_idx * (size_t) D;
        float* wr = s_row[warp];
        for (int d = lane; d < D; d += 32) {
            const float v = __half2float(__ushort_as_half(__ldg(src + d)));
            wr[d] = v;
            s_wsum[warp][d] += v;
        }
        __syncwarp();
        warp_quantize_row_nvfp4(
            wr, D,
            q_qs + row_idx * (size_t) (D / 2),
            q_sc + row_idx * (size_t) (D / 16),
            q_g + row_idx,
            nullptr);
    }
    __syncthreads();

    const float inv_nq = (nq > 0) ? (1.0f / (float) nq) : 0.0f;
    uint16_t* dst_mean = q_blk_mean + ((size_t) h * (size_t) n_q_blocks + (size_t) qb) * (size_t) D;
    for (int d = tid; d < D; d += 128) {
        const float sum = s_wsum[0][d] + s_wsum[1][d] + s_wsum[2][d] + s_wsum[3][d];
        dst_mean[d] = __half_as_ushort(__float2half(sum * inv_nq));
    }
#else
    (void) q_f16; (void) L_q; (void) D; (void) n_q_blocks; (void) q_qs; (void) q_sc; (void) q_g; (void) q_blk_mean;
#endif
}

// -----------------------------------------------------------------------------
// Kernel 1b: Quantize Q [L_q, H, D] (FP32 token-major, Strata QSA layout) -> NVFP4 + Q_bar_i
// Grid: (ceil(L_q / 64), H), Block: 128 (4 warps)
// -----------------------------------------------------------------------------
__global__ void __launch_bounds__(128) sol_attn2_quantize_q_f32_tm_kernel(
    const float* __restrict__ q_f32_tm, int H, int L_q, int D, int n_q_blocks,
    uint8_t* __restrict__ q_qs, uint8_t* __restrict__ q_sc, float* __restrict__ q_g,
    uint16_t* __restrict__ q_blk_mean) {
#if defined(STRATA_SOL_ATTN2_DEV)
    const int qb = (int) blockIdx.x;
    const int h = (int) blockIdx.y;
    const int q0 = qb * kBlockQ;
    if (q0 >= L_q) return;

    const int tid = threadIdx.x;
    const int warp = tid >> 5;
    const int lane = tid & 31;
    const int nq = min(kBlockQ, L_q - q0);

    __shared__ float s_row[4][256];
    __shared__ float s_wsum[4][256];
    for (int d = lane; d < D; d += 32) s_wsum[warp][d] = 0.0f;
    __syncwarp();

    const size_t head_row0 = (size_t) h * (size_t) L_q;
    for (int r = warp; r < nq; r += 4) {
        const int pos = q0 + r;
        const size_t row_idx = head_row0 + (size_t) pos;
        const float* src = q_f32_tm + ((size_t) pos * (size_t) H + (size_t) h) * (size_t) D;
        float* wr = s_row[warp];
        for (int d = lane; d < D; d += 32) {
            const float v = __ldg(src + d);
            wr[d] = v;
            s_wsum[warp][d] += v;
        }
        __syncwarp();
        warp_quantize_row_nvfp4(
            wr, D,
            q_qs + row_idx * (size_t) (D / 2),
            q_sc + row_idx * (size_t) (D / 16),
            q_g + row_idx,
            nullptr);
    }
    __syncthreads();

    const float inv_nq = (nq > 0) ? (1.0f / (float) nq) : 0.0f;
    uint16_t* dst_mean = q_blk_mean + ((size_t) h * (size_t) n_q_blocks + (size_t) qb) * (size_t) D;
    for (int d = tid; d < D; d += 128) {
        const float sum = s_wsum[0][d] + s_wsum[1][d] + s_wsum[2][d] + s_wsum[3][d];
        dst_mean[d] = __half_as_ushort(__float2half(sum * inv_nq));
    }
#else
    (void) q_f32_tm; (void) H; (void) L_q; (void) D; (void) n_q_blocks;
    (void) q_qs; (void) q_sc; (void) q_g; (void) q_blk_mean;
#endif
}

// -----------------------------------------------------------------------------
// Kernel 2a: Prepare KV blocks (Bk = 64) from contiguous FP16 [H_kv, L_kv, D]
// -----------------------------------------------------------------------------
__global__ void __launch_bounds__(128) sol_attn2_prepare_kv_kernel(
    const uint16_t* __restrict__ k_f16, const uint16_t* __restrict__ v_f16,
    int L_kv, int D, int n_blocks, bool use_key_smoothing,
    uint8_t* __restrict__ k_cent_qs, uint8_t* __restrict__ k_cent_sc, float* __restrict__ k_cent_g,
    uint16_t* __restrict__ k_cent_f16,
    uint8_t* __restrict__ dk_qs, uint8_t* __restrict__ dk_sc, float* __restrict__ dk_g,
    float* __restrict__ v_cent,
    uint8_t* __restrict__ v_qs, uint8_t* __restrict__ v_sc, float* __restrict__ v_g,
    int32_t* __restrict__ blk_len) {
#if defined(STRATA_SOL_ATTN2_DEV)
    const int blk = (int) blockIdx.x;
    const int hkv = (int) blockIdx.y;
    if (blk >= n_blocks) return;

    const int tid = threadIdx.x;
    const int warp = tid >> 5;
    const int lane = tid & 31;
    const int tok0 = blk * kBlockK;
    const int blen = min(kBlockK, L_kv - tok0);
    const float inv_len = (blen > 0) ? (1.0f / (float) blen) : 0.0f;
    if (hkv == 0 && tid == 0) blk_len[blk] = blen;

    const size_t blk_global = (size_t) hkv * (size_t) n_blocks + (size_t) blk;
    const size_t head_base = (size_t) hkv * (size_t) L_kv * (size_t) D;

    __shared__ float s_k_mean[256];
    __shared__ float s_k_cent_dq[256];
    __shared__ float s_v_mean[256];
    __shared__ float s_row[4][256];

    for (int d = tid; d < D; d += 128) {
        float ks = 0.0f, vs = 0.0f;
        for (int t = 0; t < blen; ++t) {
            const size_t idx = head_base + (size_t) (tok0 + t) * (size_t) D + (size_t) d;
            ks += __half2float(__ushort_as_half(__ldg(k_f16 + idx)));
            vs += __half2float(__ushort_as_half(__ldg(v_f16 + idx)));
        }
        s_k_mean[d] = ks * inv_len;
        s_v_mean[d] = vs * inv_len;
        v_cent[blk_global * (size_t) D + (size_t) d] = s_v_mean[d];
    }
    __syncthreads();

    if (warp == 0) {
        warp_quantize_row_nvfp4(
            s_k_mean, D,
            k_cent_qs + blk_global * (size_t) (D / 2),
            k_cent_sc + blk_global * (size_t) (D / 16),
            k_cent_g + blk_global,
            s_k_cent_dq);
    }
    __syncthreads();

    // Store FP16 dequantized centroid K_tilde_j for Phase-1 Q_bar_i * K_tilde_j^T routing.
    for (int d = tid; d < D; d += 128) {
        k_cent_f16[blk_global * (size_t) D + (size_t) d] = __half_as_ushort(__float2half(s_k_cent_dq[d]));
    }

    const size_t dk_blk_tok0 = blk_global * (size_t) kBlockK;
    for (int t = warp; t < kBlockK; t += 4) {
        float* wr = s_row[warp];
        if (t < blen) {
            const uint16_t* ksrc = k_f16 + head_base + (size_t) (tok0 + t) * (size_t) D;
            for (int d = lane; d < D; d += 32) {
                const float kv = __half2float(__ushort_as_half(__ldg(ksrc + d)));
                wr[d] = use_key_smoothing ? (kv - s_k_cent_dq[d]) : kv;
            }
        } else {
            for (int d = lane; d < D; d += 32) wr[d] = 0.0f;
        }
        __syncwarp();
        const size_t tok_idx = dk_blk_tok0 + (size_t) t;
        warp_quantize_row_nvfp4(
            wr, D,
            dk_qs + tok_idx * (size_t) (D / 2),
            dk_sc + tok_idx * (size_t) (D / 16),
            dk_g + tok_idx,
            nullptr);
    }
    __syncthreads();

    const size_t v_blk_row0 = blk_global * (size_t) D;
    for (int d = warp; d < D; d += 4) {
        float* wr = s_row[warp];
        for (int t = lane; t < kBlockK; t += 32) {
            if (t < blen) {
                const size_t idx = head_base + (size_t) (tok0 + t) * (size_t) D + (size_t) d;
                wr[t] = __half2float(__ushort_as_half(__ldg(v_f16 + idx)));
            } else {
                wr[t] = 0.0f;
            }
        }
        __syncwarp();
        const size_t vrow = v_blk_row0 + (size_t) d;
        warp_quantize_row_nvfp4(wr, kBlockK, v_qs + vrow * 32u, v_sc + vrow * 4u, v_g + vrow, nullptr);
    }
#else
    (void) k_f16; (void) v_f16; (void) L_kv; (void) D; (void) n_blocks; (void) use_key_smoothing;
    (void) k_cent_qs; (void) k_cent_sc; (void) k_cent_g; (void) k_cent_f16; (void) dk_qs; (void) dk_sc; (void) dk_g;
    (void) v_cent; (void) v_qs; (void) v_sc; (void) v_g; (void) blk_len;
#endif
}

// -----------------------------------------------------------------------------
// Kernel 2b: Prepare KV blocks directly from Strata paged FP16 pools [page][H_kv][page_size][D]
// -----------------------------------------------------------------------------
__global__ void __launch_bounds__(128) sol_attn2_prepare_paged_kv_f16_kernel(
    const uint16_t* __restrict__ k_pool, const uint16_t* __restrict__ v_pool,
    const int32_t* __restrict__ page_table,
    int H_kv, int L_kv, int D, int page_size, int n_blocks, bool use_key_smoothing,
    uint8_t* __restrict__ k_cent_qs, uint8_t* __restrict__ k_cent_sc, float* __restrict__ k_cent_g,
    uint16_t* __restrict__ k_cent_f16,
    uint8_t* __restrict__ dk_qs, uint8_t* __restrict__ dk_sc, float* __restrict__ dk_g,
    float* __restrict__ v_cent,
    uint8_t* __restrict__ v_qs, uint8_t* __restrict__ v_sc, float* __restrict__ v_g,
    int32_t* __restrict__ blk_len) {
#if defined(STRATA_SOL_ATTN2_DEV)
    const int blk = (int) blockIdx.x;
    const int hkv = (int) blockIdx.y;
    if (blk >= n_blocks) return;

    const int tid = threadIdx.x;
    const int warp = tid >> 5;
    const int lane = tid & 31;
    const int tok0 = blk * kBlockK;
    const int blen = min(kBlockK, L_kv - tok0);
    const float inv_len = (blen > 0) ? (1.0f / (float) blen) : 0.0f;
    if (hkv == 0 && tid == 0) blk_len[blk] = blen;

    const size_t blk_global = (size_t) hkv * (size_t) n_blocks + (size_t) blk;

    __shared__ float s_k_mean[256];
    __shared__ float s_k_cent_dq[256];
    __shared__ float s_v_mean[256];
    __shared__ float s_row[4][256];
    __shared__ int32_t s_tok_row[kBlockK];

    // Precompute physical row index ((page * H_kv + hkv) * page_size + off) for all 64 tokens once.
    if (tid < kBlockK) {
        if (tid < blen) {
            const int pos = tok0 + tid;
            const int pg = __ldg(page_table + (pos / page_size));
            s_tok_row[tid] = (pg >= 0) ? ((pg * H_kv + hkv) * page_size + (pos % page_size)) : -1;
        } else {
            s_tok_row[tid] = -1;
        }
    }
    __syncthreads();

    for (int d = tid; d < D; d += 128) {
        float ks = 0.0f, vs = 0.0f;
        for (int t = 0; t < blen; ++t) {
            const int r = s_tok_row[t];
            if (r >= 0) {
                const size_t idx = (size_t) r * (size_t) D + (size_t) d;
                ks += __half2float(__ushort_as_half(__ldg(k_pool + idx)));
                vs += __half2float(__ushort_as_half(__ldg(v_pool + idx)));
            }
        }
        s_k_mean[d] = ks * inv_len;
        s_v_mean[d] = vs * inv_len;
        v_cent[blk_global * (size_t) D + (size_t) d] = s_v_mean[d];
    }
    __syncthreads();

    if (warp == 0) {
        warp_quantize_row_nvfp4(
            s_k_mean, D,
            k_cent_qs + blk_global * (size_t) (D / 2),
            k_cent_sc + blk_global * (size_t) (D / 16),
            k_cent_g + blk_global,
            s_k_cent_dq);
    }
    __syncthreads();

    for (int d = tid; d < D; d += 128) {
        k_cent_f16[blk_global * (size_t) D + (size_t) d] = __half_as_ushort(__float2half(s_k_cent_dq[d]));
    }

    const size_t dk_blk_tok0 = blk_global * (size_t) kBlockK;
    for (int t = warp; t < kBlockK; t += 4) {
        float* wr = s_row[warp];
        const int r = s_tok_row[t];
        if (r >= 0) {
            const uint16_t* ksrc = k_pool + (size_t) r * (size_t) D;
            for (int d = lane; d < D; d += 32) {
                const float kv = __half2float(__ushort_as_half(__ldg(ksrc + d)));
                wr[d] = use_key_smoothing ? (kv - s_k_cent_dq[d]) : kv;
            }
        } else {
            for (int d = lane; d < D; d += 32) wr[d] = 0.0f;
        }
        __syncwarp();
        const size_t tok_idx = dk_blk_tok0 + (size_t) t;
        warp_quantize_row_nvfp4(
            wr, D,
            dk_qs + tok_idx * (size_t) (D / 2),
            dk_sc + tok_idx * (size_t) (D / 16),
            dk_g + tok_idx,
            nullptr);
    }
    __syncthreads();

    const size_t v_blk_row0 = blk_global * (size_t) D;
    for (int d = warp; d < D; d += 4) {
        float* wr = s_row[warp];
        for (int t = lane; t < kBlockK; t += 32) {
            const int r = s_tok_row[t];
            wr[t] = (r >= 0) ? __half2float(__ushort_as_half(__ldg(v_pool + (size_t) r * (size_t) D + (size_t) d))) : 0.0f;
        }
        __syncwarp();
        const size_t vrow = v_blk_row0 + (size_t) d;
        warp_quantize_row_nvfp4(wr, kBlockK, v_qs + vrow * 32u, v_sc + vrow * 4u, v_g + vrow, nullptr);
    }
#else
    (void) k_pool; (void) v_pool; (void) page_table; (void) H_kv; (void) L_kv; (void) D; (void) page_size;
    (void) n_blocks; (void) use_key_smoothing; (void) k_cent_qs; (void) k_cent_sc; (void) k_cent_g; (void) k_cent_f16;
    (void) dk_qs; (void) dk_sc; (void) dk_g; (void) v_cent; (void) v_qs; (void) v_sc; (void) v_g; (void) blk_len;
#endif
}

// -----------------------------------------------------------------------------
// Kernel 3: Single-Pass Sol-Attn2 Forward (SM120 mxf4nvf4 + Sol-Exp + Q_bar*K_tilde Phase-1 + cp.async 2-stage)
//   Tile: Bq = 64 (4 warps x 16 query rows), Bk = 64, HD in {128, 256}
//   Grid: (ceil(L_q / 64), H), Block: 128 (4 warps)
// -----------------------------------------------------------------------------
template <int HD>
__global__ void __launch_bounds__(128, 2) sol_attn2_forward_kernel(
    const uint8_t* __restrict__ q_qs, const uint8_t* __restrict__ q_sc, const float* __restrict__ q_g,
    const uint16_t* __restrict__ q_blk_mean,
    const uint8_t* __restrict__ k_cent_qs, const uint8_t* __restrict__ k_cent_sc, const float* __restrict__ k_cent_g,
    const uint16_t* __restrict__ k_cent_f16,
    const uint8_t* __restrict__ dk_qs, const uint8_t* __restrict__ dk_sc, const float* __restrict__ dk_g,
    const float* __restrict__ v_cent,
    const uint8_t* __restrict__ v_qs, const uint8_t* __restrict__ v_sc, const float* __restrict__ v_g,
    const int32_t* __restrict__ blk_len,
    int H, int H_kv, int L_q, int L_kv, int n_q_blocks, int n_blocks, int q_pos_offset,
    float scale, float beta, bool causal, bool use_approx, bool use_key_smoothing, bool use_sol_exp, bool force_dense,
    bool out_token_major, float alpha, float c0,
    float* __restrict__ out_f32, uint64_t* __restrict__ d_stats) {
#if defined(STRATA_SOL_ATTN2_DEV)
    static_assert(HD == 128 || HD == 256, "HD must be 128 or 256");
    constexpr int NS = HD / 64;

    const int qb = (int) blockIdx.x;
    const int h = (int) blockIdx.y;
    const int q0 = qb * kBlockQ;
    if (q0 >= L_q) return;

    const int hkv = h / (H / H_kv);
    const int tid = threadIdx.x;
    const int warp = tid >> 5;
    const int lane = tid & 31;
    const int g = lane >> 2;
    const int tig = lane & 3;
    const int lm = lane >> 3;
    const int l8 = lane & 7;
    const int tidx_a = g + (tig & 1) * 8;

    const int nq_valid = min(kBlockQ, L_q - q0);
    const int abs_q0 = q_pos_offset + q0;
    const int max_q_pos = abs_q0 + nq_valid - 1;
    const int n_valid_blks = causal ? min(n_blocks, (max_q_pos / kBlockK) + 1) : n_blocks;
    if (n_valid_blks <= 0) return;

    // Shared memory layout:
    //   HD=128: ~21.6 KB (2-stage s_b_qs)
    //   HD=256: ~45.8 KB < 48 KB (2-stage s_b_qs + FP16 s_o_hi for 0-spill!)
    __shared__ alignas(16) uint8_t s_q_qs[NS][kBlockQ * kSmStride];
    __shared__ uint32_t s_q_sc[NS][kBlockQ];
    __shared__ float s_q_g[kBlockQ];

    // 2-stage double buffer for cp.async overlap of dK slices and V^T tiles
    __shared__ alignas(16) uint8_t s_b_qs[2][kBlockK * kSmStride];
    __shared__ uint32_t s_b_sc[2][kBlockK];
    __shared__ float s_b_g[2][kBlockK];

    __shared__ alignas(16) uint8_t s_p_qs[kBlockQ * kSmStride];
    __shared__ uint32_t s_p_sc[kBlockQ];
    __shared__ float s_coarse_scores[kMaxCoarseBatch][kBlockQ];
    __shared__ float s_blk_mean[kMaxCoarseBatch];
    __shared__ float s_vcent_tmp[HD];   // reused as s_q_mean in Phase 1
    __shared__ float s_w_m1[4];
    __shared__ float s_w_m2[4];
    __shared__ uint16_t s_o_hi[HD == 256 ? (kBlockQ * 128) : 1];

    // Load Q tile [q0 .. q0+63] into shared memory via cp.async
    const size_t q_head_base = (size_t) h * (size_t) L_q;
    for (int r = tid; r < kBlockQ; r += 128) {
        const int qr = q0 + r;
        if (qr < L_q) {
            const size_t row_idx = q_head_base + (size_t) qr;
            s_q_g[r] = q_g[row_idx];
            const uint8_t* qs_src = q_qs + row_idx * (size_t) (HD / 2);
            const uint32_t* sc_src = reinterpret_cast<const uint32_t*>(q_sc + row_idx * (size_t) (HD / 16));
#pragma unroll
            for (int sl = 0; sl < NS; ++sl) {
                cp16_async(s_q_qs[sl] + r * kSmStride + 0, qs_src + sl * 32 + 0);
                cp16_async(s_q_qs[sl] + r * kSmStride + 16, qs_src + sl * 32 + 16);
                s_q_sc[sl][r] = sc_src[sl];
            }
        } else {
            s_q_g[r] = 0.0f;
#pragma unroll
            for (int sl = 0; sl < NS; ++sl) {
                uint4* dst4 = reinterpret_cast<uint4*>(s_q_qs[sl] + r * kSmStride);
                dst4[0] = make_uint4(0u, 0u, 0u, 0u);
                dst4[1] = make_uint4(0u, 0u, 0u, 0u);
                s_q_sc[sl][r] = 0u;
            }
        }
    }
    cp_commit();
    cp_wait0();
    __syncthreads();

    uint32_t q_a_pin[HD == 128 ? 2 : 1][4];
    uint32_t q_sfa_pin[HD == 128 ? 2 : 1];
    const int a_off = (16 * warp + 8 * (lm & 1) + l8) * kSmStride + 16 * (lm >> 1);
    if constexpr (HD == 128) {
#pragma unroll
        for (int sl = 0; sl < NS; ++sl) {
            ldsm4(q_a_pin[sl], s_q_qs[sl] + a_off);
            q_sfa_pin[sl] = s_q_sc[sl][16 * warp + tidx_a];
        }
    }
    auto load_q_slice = [&](int sl, uint32_t (&qa)[4], uint32_t& qsfa) {
        if constexpr (HD == 128) {
            qa[0] = q_a_pin[sl][0]; qa[1] = q_a_pin[sl][1];
            qa[2] = q_a_pin[sl][2]; qa[3] = q_a_pin[sl][3];
            qsfa = q_sfa_pin[sl];
        } else {
            ldsm4(qa, s_q_qs[sl] + a_off);
            qsfa = s_q_sc[sl][16 * warp + tidx_a];
        }
    };

    const int r_lo = 16 * warp + g;
    const int r_hi = r_lo + 8;
    const float qg_lo = s_q_g[r_lo];
    const float qg_hi = s_q_g[r_hi];

    const size_t kv_blk_base = (size_t) hkv * (size_t) n_blocks;
    const int b_off16 = (8 * (lm >> 1) + l8) * kSmStride + 16 * (lm & 1);

    // -------------------------------------------------------------------------
    // Phase 1: Ultra-Fast Pooled-Query Routing Threshold tau_i = mu_i + beta * sigma_i (Eq. 2)
    // Uses Q_bar_i * K_tilde_j^T (1/64 compute vs full 64-row MMA, 4-warp parallel across blocks).
    // -------------------------------------------------------------------------
    float tau = -1e30f;
    if (!force_dense) {
        const uint16_t* qm_src = q_blk_mean + ((size_t) h * (size_t) n_q_blocks + (size_t) qb) * (size_t) HD;
        for (int d = tid; d < HD; d += 128) {
            s_vcent_tmp[d] = __half2float(__ushort_as_half(__ldg(qm_src + d))) * scale;
        }
        __syncthreads();

        float w_s1 = 0.0f;
        float w_s2 = 0.0f;
        for (int jb = warp; jb < n_valid_blks; jb += 4) {
            const uint16_t* kc = k_cent_f16 + (kv_blk_base + (size_t) jb) * (size_t) HD;
            float dot = 0.0f;
#pragma unroll
            for (int d = lane; d < HD; d += 32) {
                dot = fmaf(s_vcent_tmp[d], __half2float(__ushort_as_half(__ldg(kc + d))), dot);
            }
#pragma unroll
            for (int o = 16; o > 0; o >>= 1) dot += __shfl_xor_sync(0xffffffffu, dot, o);
            if (lane == 0) {
                w_s1 += dot;
                w_s2 += dot * dot;
            }
        }
        if (lane == 0) {
            s_w_m1[warp] = w_s1;
            s_w_m2[warp] = w_s2;
        }
        __syncthreads();

        const float tot_s1 = s_w_m1[0] + s_w_m1[1] + s_w_m1[2] + s_w_m1[3];
        const float tot_s2 = s_w_m2[0] + s_w_m2[1] + s_w_m2[2] + s_w_m2[3];
        const float inv_n = 1.0f / (float) n_valid_blks;
        const float mu = tot_s1 * inv_n;
        const float var = fmaxf(tot_s2 * inv_n - mu * mu, 0.0f);
        tau = mu + beta * sqrtf(var);
    }

    // -------------------------------------------------------------------------
    // Phase 2: Single-Pass Online Softmax (Approximation as Smoothing + Sol-Exp + cp.async 2-stage)
    // -------------------------------------------------------------------------
    float m_lo = -1e30f, l_lo = 0.0f;
    float m_hi = -1e30f, l_hi = 0.0f;
    constexpr int ND_REG = 16;
    float o_acc[ND_REG][4];
#pragma unroll
    for (int dt = 0; dt < ND_REG; ++dt) {
        o_acc[dt][0] = 0.0f; o_acc[dt][1] = 0.0f;
        o_acc[dt][2] = 0.0f; o_acc[dt][3] = 0.0f;
    }
    if constexpr (HD == 256) {
        for (int i = tid; i < kBlockQ * 128; i += 128) s_o_hi[i] = 0u;
        __syncthreads();
    }

    uint64_t local_total = 0;
    uint64_t local_selected = 0;

    // Helper: issue cp.async load of 64 dK rows for slice `sl` into buffer `buf`.
    // (Inline macros/blocks avoid NVVM 13.5 cicc ICE on [&] lambdas capturing 2D __shared__ arrays.)
#define ISSUE_DK_SLICE(dk_tok0_, sl_, buf_)                                                               \
    do {                                                                                                   \
        const int k_ = tid >> 1;                                                                           \
        const int h_ = tid & 1;                                                                            \
        const size_t kt_ = (dk_tok0_) + (size_t) k_;                                                       \
        cp16_async(s_b_qs[(buf_)] + k_ * kSmStride + 16 * h_,                                              \
                   dk_qs + kt_ * (size_t) (HD / 2) + (sl_) * 32 + 16 * h_);                                \
        if (h_ == 0) {                                                                                     \
            s_b_sc[(buf_)][k_] = reinterpret_cast<const uint32_t*>(dk_sc + kt_ * (size_t) (HD / 16))[(sl_)]; \
            if ((sl_) == 0) s_b_g[(buf_)][k_] = dk_g[kt_];                                                 \
        }                                                                                                  \
        cp_commit();                                                                                       \
    } while (0)

#define ISSUE_VT_TILE(v_blk_row0_, d0_, buf_)                                                              \
    do {                                                                                                   \
        const int r_ = tid >> 1;                                                                           \
        const int h_ = tid & 1;                                                                            \
        const size_t vr_ = (v_blk_row0_) + (size_t) ((d0_) + r_);                                          \
        cp16_async(s_b_qs[(buf_)] + r_ * kSmStride + 16 * h_, v_qs + vr_ * 32u + 16 * h_);                 \
        if (h_ == 0) {                                                                                     \
            s_b_sc[(buf_)][r_] = *reinterpret_cast<const uint32_t*>(v_sc + vr_ * 4u);                      \
            s_b_g[(buf_)][r_] = v_g[vr_] * kInvSolExpNorm;                                                 \
        }                                                                                                  \
        cp_commit();                                                                                       \
    } while (0)

    for (int jb0 = 0; jb0 < n_valid_blks; jb0 += kMaxCoarseBatch) {
        const int nb = min(kMaxCoarseBatch, n_valid_blks - jb0);

        // Compute on-chip token-to-block coarse scores S_tilde_ij = psi(Q_i) * K_tilde_j^T
        float cs[2][4] = {};
#pragma unroll
        for (int sl = 0; sl < NS; ++sl) {
            for (int j = tid; j < kMaxCoarseBatch; j += 128) {
                if (j < nb) {
                    const size_t bidx = kv_blk_base + (size_t) (jb0 + j);
                    const uint8_t* src = k_cent_qs + bidx * (size_t) (HD / 2) + sl * 32;
                    cp16_async(s_b_qs[0] + j * kSmStride + 0, src + 0);
                    cp16_async(s_b_qs[0] + j * kSmStride + 16, src + 16);
                    s_b_sc[0][j] = reinterpret_cast<const uint32_t*>(k_cent_sc + bidx * (size_t) (HD / 16))[sl];
                    if (sl == 0) s_b_g[0][j] = k_cent_g[bidx];
                } else {
                    uint4* dst4 = reinterpret_cast<uint4*>(s_b_qs[0] + j * kSmStride);
                    dst4[0] = make_uint4(0u, 0u, 0u, 0u);
                    dst4[1] = make_uint4(0u, 0u, 0u, 0u);
                    s_b_sc[0][j] = 0u;
                    if (sl == 0) s_b_g[0][j] = 0.0f;
                }
            }
            cp_commit();
            cp_wait0();
            __syncthreads();

            uint32_t qa[4], bq[4];
            uint32_t qsfa;
            load_q_slice(sl, qa, qsfa);
            ldsm4(bq, s_b_qs[0] + b_off16);
            const uint32_t sfb0 = s_b_sc[0][g];
            const uint32_t sfb1 = s_b_sc[0][8 + g];
            mma_nvfp4_m16n8k64(cs[0], qa, bq[0], bq[1], qsfa, sfb0);
            mma_nvfp4_m16n8k64(cs[1], qa, bq[2], bq[3], qsfa, sfb1);
            __syncthreads();
        }

#pragma unroll
        for (int n = 0; n < 2; ++n) {
            const int j0 = 8 * n + 2 * tig;
            const int j1 = j0 + 1;
            if (j0 < nb) {
                const float kg0 = s_b_g[0][j0] * scale;
                s_coarse_scores[j0][r_lo] = cs[n][0] * qg_lo * kg0;
                s_coarse_scores[j0][r_hi] = cs[n][2] * qg_hi * kg0;
            }
            if (j1 < nb) {
                const float kg1 = s_b_g[0][j1] * scale;
                s_coarse_scores[j1][r_lo] = cs[n][1] * qg_lo * kg1;
                s_coarse_scores[j1][r_hi] = cs[n][3] * qg_hi * kg1;
            }
        }
        __syncthreads();

        if (tid < nb) {
            float acc = 0.0f;
            for (int r = 0; r < nq_valid; ++r) acc += s_coarse_scores[tid][r];
            s_blk_mean[tid] = acc / (float) nq_valid;
        }
        __syncthreads();

        for (int jj = 0; jj < nb; ++jj) {
            const int jb = jb0 + jj;
            const int blen = blk_len[jb];
            const bool is_diag = causal && ((jb + 1) * kBlockK > abs_q0);
            const bool is_sink = causal && (jb == 0);
            const bool selected = force_dense || is_diag || is_sink || (s_blk_mean[jj] > tau);

            if (tid == 0) {
                ++local_total;
                if (selected) ++local_selected;
            }

            const size_t bidx = kv_blk_base + (size_t) jb;
            const float s_tilde_lo = use_key_smoothing ? s_coarse_scores[jj][r_lo] : 0.0f;
            const float s_tilde_hi = use_key_smoothing ? s_coarse_scores[jj][r_hi] : 0.0f;

            if (!selected) {
                if (!use_approx || blen <= 0) continue;

                const float* vc_ptr = v_cent + bidx * (size_t) HD;
                for (int d = tid; d < HD; d += 128) s_vcent_tmp[d] = vc_ptr[d];
                __syncthreads();

                const float log_bk = logf((float) blen);
                const float z_lo = (s_coarse_scores[jj][r_lo] + log_bk) * kLog2E;
                const float z_hi = (s_coarse_scores[jj][r_hi] + log_bk) * kLog2E;

                const float m_lo_new = fmaxf(m_lo, z_lo);
                const float m_hi_new = fmaxf(m_hi, z_hi);
                const float sc_lo = (m_lo > -1e29f) ? exp2f(m_lo - m_lo_new) : 0.0f;
                const float sc_hi = (m_hi > -1e29f) ? exp2f(m_hi - m_hi_new) : 0.0f;
                const float w_lo = exp2f(z_lo - m_lo_new);
                const float w_hi = exp2f(z_hi - m_hi_new);

                m_lo = m_lo_new;
                m_hi = m_hi_new;
                l_lo = l_lo * sc_lo + w_lo;
                l_hi = l_hi * sc_hi + w_hi;

#pragma unroll
                for (int dt = 0; dt < ND_REG; ++dt) {
                    const float v0 = s_vcent_tmp[8 * dt + 2 * tig];
                    const float v1 = s_vcent_tmp[8 * dt + 2 * tig + 1];
                    o_acc[dt][0] = fmaf(w_lo, v0, o_acc[dt][0] * sc_lo);
                    o_acc[dt][1] = fmaf(w_lo, v1, o_acc[dt][1] * sc_lo);
                    o_acc[dt][2] = fmaf(w_hi, v0, o_acc[dt][2] * sc_hi);
                    o_acc[dt][3] = fmaf(w_hi, v1, o_acc[dt][3] * sc_hi);
                }
                if constexpr (HD == 256) {
#pragma unroll
                    for (int dt = 0; dt < 16; ++dt) {
                        const int c0 = 8 * dt + 2 * tig;
                        const float v0 = s_vcent_tmp[128 + c0];
                        const float v1 = s_vcent_tmp[128 + c0 + 1];
                        const float2 old_lo = __half22float2(*reinterpret_cast<const __half2*>(s_o_hi + r_lo * 128 + c0));
                        const float2 old_hi = __half22float2(*reinterpret_cast<const __half2*>(s_o_hi + r_hi * 128 + c0));
                        *reinterpret_cast<__half2*>(s_o_hi + r_lo * 128 + c0) =
                            __floats2half2_rn(fmaf(w_lo, v0, old_lo.x * sc_lo), fmaf(w_lo, v1, old_lo.y * sc_lo));
                        *reinterpret_cast<__half2*>(s_o_hi + r_hi * 128 + c0) =
                            __floats2half2_rn(fmaf(w_hi, v0, old_hi.x * sc_hi), fmaf(w_hi, v1, old_hi.y * sc_hi));
                    }
                }
                __syncthreads();
                continue;
            }

            // ---- Selected branch: 2-stage cp.async double-buffered 4-bit Q*dK^T ----
            float ds[8][4] = {};
            const size_t dk_tok0 = bidx * (size_t) kBlockK;

            ISSUE_DK_SLICE(dk_tok0, 0, 0);
#pragma unroll
            for (int sl = 0; sl < NS; ++sl) {
                const int buf = sl & 1;
                const int nxt = buf ^ 1;
                cp_wait0();
                __syncthreads();
                if (sl + 1 < NS) ISSUE_DK_SLICE(dk_tok0, sl + 1, nxt);

                uint32_t qa[4];
                uint32_t qsfa;
                load_q_slice(sl, qa, qsfa);
#pragma unroll
                for (int nt = 0; nt < 4; ++nt) {
                    uint32_t bq[4];
                    ldsm4(bq, s_b_qs[buf] + 16 * nt * kSmStride + b_off16);
                    const uint32_t sfb0 = s_b_sc[buf][16 * nt + g];
                    const uint32_t sfb1 = s_b_sc[buf][16 * nt + 8 + g];
                    mma_nvfp4_m16n8k64(ds[2 * nt + 0], qa, bq[0], bq[1], qsfa, sfb0);
                    mma_nvfp4_m16n8k64(ds[2 * nt + 1], qa, bq[2], bq[3], qsfa, sfb1);
                }
            }

            // Mask & per-16-key group peaks (s_b_g[0] holds dk_g from sl == 0)
            const int k_base = jb * kBlockK;
            const int qpos_lo = abs_q0 + r_lo;
            const int qpos_hi = abs_q0 + r_hi;
            float mg_lo[4], mg_hi[4];
            float m_blk_lo = -1e30f, m_blk_hi = -1e30f;

#pragma unroll
            for (int grp = 0; grp < 4; ++grp) {
                const int k0 = 16 * grp + 2 * tig;
                const int k1 = k0 + 1;
                const int k2 = 16 * grp + 8 + 2 * tig;
                const int k3 = k2 + 1;

                const float kg0 = s_b_g[0][k0] * scale;
                const float kg1 = s_b_g[0][k1] * scale;
                const float kg2 = s_b_g[0][k2] * scale;
                const float kg3 = s_b_g[0][k3] * scale;

                const bool v0_lo = (k0 < blen) && (!causal || (k_base + k0 <= qpos_lo));
                const bool v1_lo = (k1 < blen) && (!causal || (k_base + k1 <= qpos_lo));
                const bool v2_lo = (k2 < blen) && (!causal || (k_base + k2 <= qpos_lo));
                const bool v3_lo = (k3 < blen) && (!causal || (k_base + k3 <= qpos_lo));

                const bool v0_hi = (k0 < blen) && (!causal || (k_base + k0 <= qpos_hi));
                const bool v1_hi = (k1 < blen) && (!causal || (k_base + k1 <= qpos_hi));
                const bool v2_hi = (k2 < blen) && (!causal || (k_base + k2 <= qpos_hi));
                const bool v3_hi = (k3 < blen) && (!causal || (k_base + k3 <= qpos_hi));

                ds[2 * grp + 0][0] = v0_lo ? (ds[2 * grp + 0][0] * qg_lo * kg0) : -1e30f;
                ds[2 * grp + 0][1] = v1_lo ? (ds[2 * grp + 0][1] * qg_lo * kg1) : -1e30f;
                ds[2 * grp + 1][0] = v2_lo ? (ds[2 * grp + 1][0] * qg_lo * kg2) : -1e30f;
                ds[2 * grp + 1][1] = v3_lo ? (ds[2 * grp + 1][1] * qg_lo * kg3) : -1e30f;

                ds[2 * grp + 0][2] = v0_hi ? (ds[2 * grp + 0][2] * qg_hi * kg0) : -1e30f;
                ds[2 * grp + 0][3] = v1_hi ? (ds[2 * grp + 0][3] * qg_hi * kg1) : -1e30f;
                ds[2 * grp + 1][2] = v2_hi ? (ds[2 * grp + 1][2] * qg_hi * kg2) : -1e30f;
                ds[2 * grp + 1][3] = v3_hi ? (ds[2 * grp + 1][3] * qg_hi * kg3) : -1e30f;

                float ml = fmaxf(fmaxf(ds[2 * grp + 0][0], ds[2 * grp + 0][1]),
                                 fmaxf(ds[2 * grp + 1][0], ds[2 * grp + 1][1]));
                float mh = fmaxf(fmaxf(ds[2 * grp + 0][2], ds[2 * grp + 0][3]),
                                 fmaxf(ds[2 * grp + 1][2], ds[2 * grp + 1][3]));
                ml = fmaxf(ml, __shfl_xor_sync(0xffffffffu, ml, 1));
                ml = fmaxf(ml, __shfl_xor_sync(0xffffffffu, ml, 2));
                mh = fmaxf(mh, __shfl_xor_sync(0xffffffffu, mh, 1));
                mh = fmaxf(mh, __shfl_xor_sync(0xffffffffu, mh, 2));

                mg_lo[grp] = (ml > -1e29f) ? ((ml + s_tilde_lo) * kLog2E) : -1e30f;
                mg_hi[grp] = (mh > -1e29f) ? ((mh + s_tilde_hi) * kLog2E) : -1e30f;
                m_blk_lo = fmaxf(m_blk_lo, mg_lo[grp]);
                m_blk_hi = fmaxf(m_blk_hi, mg_hi[grp]);
            }

            // Issue first V^T tile cp.async BEFORE Sol-Exp so memory latency hides behind softmax!
            const size_t v_blk_row0 = bidx * (size_t) HD;
            __syncthreads();
            ISSUE_VT_TILE(v_blk_row0, 0, 0);

            const float m_lo_new = fmaxf(m_lo, m_blk_lo);
            const float m_hi_new = fmaxf(m_hi, m_blk_hi);
            const float sc_lo = (m_lo > -1e29f && m_lo_new > -1e29f) ? exp2f(m_lo - m_lo_new) : 0.0f;
            const float sc_hi = (m_hi > -1e29f && m_hi_new > -1e29f) ? exp2f(m_hi - m_hi_new) : 0.0f;
            m_lo = m_lo_new;
            m_hi = m_hi_new;
            l_lo *= sc_lo;
            l_hi *= sc_hi;
#pragma unroll
            for (int dt = 0; dt < ND_REG; ++dt) {
                o_acc[dt][0] *= sc_lo; o_acc[dt][1] *= sc_lo;
                o_acc[dt][2] *= sc_hi; o_acc[dt][3] *= sc_hi;
            }
            if constexpr (HD == 256) {
#pragma unroll
                for (int dt = 0; dt < 16; ++dt) {
                    const int c0 = 8 * dt + 2 * tig;
                    const float2 old_lo = __half22float2(*reinterpret_cast<const __half2*>(s_o_hi + r_lo * 128 + c0));
                    const float2 old_hi = __half22float2(*reinterpret_cast<const __half2*>(s_o_hi + r_hi * 128 + c0));
                    *reinterpret_cast<__half2*>(s_o_hi + r_lo * 128 + c0) = __floats2half2_rn(old_lo.x * sc_lo, old_lo.y * sc_lo);
                    *reinterpret_cast<__half2*>(s_o_hi + r_hi * 128 + c0) = __floats2half2_rn(old_hi.x * sc_hi, old_hi.y * sc_hi);
                }
            }

            const float b_lo = m_lo - 6.0f;
            const float b_hi = m_hi - 6.0f;
            const float a_slope_div512 = (alpha * kLog2E) * (1.0f / 512.0f);
            uint32_t p_sc_pack_lo = 0u;
            uint32_t p_sc_pack_hi = 0u;
            float blk_l_lo = 0.0f;
            float blk_l_hi = 0.0f;

#pragma unroll
            for (int grp = 0; grp < 4; ++grp) {
                uint8_t gam_lo = 0u, gam_hi = 0u;
                uint8_t b0_lo = 0u, b1_lo = 0u, b0_hi = 0u, b1_hi = 0u;

                if (use_sol_exp) {
                    const float d_lo = mg_lo[grp] - b_lo;
                    const float d_hi = mg_hi[grp] - b_hi;
                    const float mbar_lo = floorf(8.0f * d_lo) * 0.125f;
                    const float mbar_hi = floorf(8.0f * d_hi) * 0.125f;
                    const int sc_i_lo = (mg_lo[grp] > -1e29f && d_lo > -6.0f) ? min(max((int) (56.0f + 8.0f * mbar_lo), 8), 126) : 0;
                    const int sc_i_hi = (mg_hi[grp] > -1e29f && d_hi > -6.0f) ? min(max((int) (56.0f + 8.0f * mbar_hi), 8), 126) : 0;
                    gam_lo = (uint8_t) sc_i_lo;
                    gam_hi = (uint8_t) sc_i_hi;

                    const float beta_lo = (gam_lo != 0u)
                        ? (c0 + alpha * (s_tilde_lo * kLog2E - b_lo - mbar_lo)) * (1.0f / 512.0f) : -1.0f;
                    const float beta_hi = (gam_hi != 0u)
                        ? (c0 + alpha * (s_tilde_hi * kLog2E - b_hi - mbar_hi)) * (1.0f / 512.0f) : -1.0f;

                    b0_lo = sol_exp_pack2_e4m3_subnormal(
                        fmaf(a_slope_div512, ds[2 * grp + 0][0], beta_lo),
                        fmaf(a_slope_div512, ds[2 * grp + 0][1], beta_lo));
                    b1_lo = sol_exp_pack2_e4m3_subnormal(
                        fmaf(a_slope_div512, ds[2 * grp + 1][0], beta_lo),
                        fmaf(a_slope_div512, ds[2 * grp + 1][1], beta_lo));

                    b0_hi = sol_exp_pack2_e4m3_subnormal(
                        fmaf(a_slope_div512, ds[2 * grp + 0][2], beta_hi),
                        fmaf(a_slope_div512, ds[2 * grp + 0][3], beta_hi));
                    b1_hi = sol_exp_pack2_e4m3_subnormal(
                        fmaf(a_slope_div512, ds[2 * grp + 1][2], beta_hi),
                        fmaf(a_slope_div512, ds[2 * grp + 1][3], beta_hi));
                } else {
                    float s_dec_lo = 0.0f, s_dec_hi = 0.0f;
                    const float gmax_lo = (mg_lo[grp] > -1e29f) ? exp2f(mg_lo[grp] - b_lo) : 0.0f;
                    const float gmax_hi = (mg_hi[grp] > -1e29f) ? exp2f(mg_hi[grp] - b_hi) : 0.0f;
                    gam_lo = encode_ue4m3(gmax_lo, s_dec_lo);
                    gam_hi = encode_ue4m3(gmax_hi, s_dec_hi);
                    const float inv_lo = (s_dec_lo > 0.0f) ? (6.0f / s_dec_lo) : 0.0f;
                    const float inv_hi = (s_dec_hi > 0.0f) ? (6.0f / s_dec_hi) : 0.0f;

                    auto sf_w = [&](float d_s, float st, float b_off, float inv_s) -> float {
                        return (d_s > -1e29f && inv_s > 0.0f) ? (exp2f((d_s + st) * kLog2E - b_off) * inv_s) : 0.0f;
                    };
                    b0_lo = pack_e2m1x2(sf_w(ds[2 * grp + 0][0], s_tilde_lo, b_lo, inv_lo),
                                        sf_w(ds[2 * grp + 0][1], s_tilde_lo, b_lo, inv_lo));
                    b1_lo = pack_e2m1x2(sf_w(ds[2 * grp + 1][0], s_tilde_lo, b_lo, inv_lo),
                                        sf_w(ds[2 * grp + 1][1], s_tilde_lo, b_lo, inv_lo));
                    b0_hi = pack_e2m1x2(sf_w(ds[2 * grp + 0][2], s_tilde_hi, b_hi, inv_hi),
                                        sf_w(ds[2 * grp + 0][3], s_tilde_hi, b_hi, inv_hi));
                    b1_hi = pack_e2m1x2(sf_w(ds[2 * grp + 1][2], s_tilde_hi, b_hi, inv_hi),
                                        sf_w(ds[2 * grp + 1][3], s_tilde_hi, b_hi, inv_hi));
                }

                s_p_qs[r_lo * kSmStride + 8 * grp + tig] = b0_lo;
                s_p_qs[r_lo * kSmStride + 8 * grp + 4 + tig] = b1_lo;
                s_p_qs[r_hi * kSmStride + 8 * grp + tig] = b0_hi;
                s_p_qs[r_hi * kSmStride + 8 * grp + 4 + tig] = b1_hi;

                p_sc_pack_lo |= ((uint32_t) gam_lo << (8 * grp));
                p_sc_pack_hi |= ((uint32_t) gam_hi << (8 * grp));

                float gsum_lo = decode_e2m1_pos(b0_lo & 0x0Fu) + decode_e2m1_pos(b0_lo >> 4) +
                                decode_e2m1_pos(b1_lo & 0x0Fu) + decode_e2m1_pos(b1_lo >> 4);
                float gsum_hi = decode_e2m1_pos(b0_hi & 0x0Fu) + decode_e2m1_pos(b0_hi >> 4) +
                                decode_e2m1_pos(b1_hi & 0x0Fu) + decode_e2m1_pos(b1_hi >> 4);
                gsum_lo += __shfl_xor_sync(0xffffffffu, gsum_lo, 1);
                gsum_lo += __shfl_xor_sync(0xffffffffu, gsum_lo, 2);
                gsum_hi += __shfl_xor_sync(0xffffffffu, gsum_hi, 1);
                gsum_hi += __shfl_xor_sync(0xffffffffu, gsum_hi, 2);

                blk_l_lo = fmaf(gsum_lo, decode_ue4m3(gam_lo), blk_l_lo);
                blk_l_hi = fmaf(gsum_hi, decode_ue4m3(gam_hi), blk_l_hi);
            }

            if (tig == 0) {
                s_p_sc[r_lo] = p_sc_pack_lo;
                s_p_sc[r_hi] = p_sc_pack_hi;
            }
            l_lo += blk_l_lo * kInvSolExpNorm;
            l_hi += blk_l_hi * kInvSolExpNorm;

            // ---- 2-stage cp.async double-buffered 4-bit P * V^T ----
            uint32_t p_a[4];
            uint32_t sfa_p = 0u;
#pragma unroll
            for (int dt_blk = 0; dt_blk < NS; ++dt_blk) {
                const int d0 = dt_blk * 64;
                const int buf = dt_blk & 1;
                const int nxt = buf ^ 1;
                cp_wait0();
                __syncthreads();
                if (dt_blk == 0) {
                    ldsm4(p_a, s_p_qs + a_off);
                    sfa_p = s_p_sc[16 * warp + tidx_a];
                }
                if (dt_blk + 1 < NS) ISSUE_VT_TILE(v_blk_row0, d0 + 64, nxt);

#pragma unroll
                for (int nt = 0; nt < 4; ++nt) {
                    uint32_t bq[4];
                    ldsm4(bq, s_b_qs[buf] + 16 * nt * kSmStride + b_off16);
                    const uint32_t sfb0 = s_b_sc[buf][16 * nt + g];
                    const uint32_t sfb1 = s_b_sc[buf][16 * nt + 8 + g];

                    float pv0[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                    float pv1[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                    mma_nvfp4_m16n8k64(pv0, p_a, bq[0], bq[1], sfa_p, sfb0);
                    mma_nvfp4_m16n8k64(pv1, p_a, bq[2], bq[3], sfa_p, sfb1);

                    const int dt0 = (d0 / 8) + 2 * nt;
                    const int dt1 = dt0 + 1;
                    const float vg0_0 = s_b_g[buf][16 * nt + 2 * tig];
                    const float vg0_1 = s_b_g[buf][16 * nt + 2 * tig + 1];
                    const float vg1_0 = s_b_g[buf][16 * nt + 8 + 2 * tig];
                    const float vg1_1 = s_b_g[buf][16 * nt + 8 + 2 * tig + 1];

                    if (d0 < 128) {
                        o_acc[dt0][0] = fmaf(pv0[0], vg0_0, o_acc[dt0][0]);
                        o_acc[dt0][1] = fmaf(pv0[1], vg0_1, o_acc[dt0][1]);
                        o_acc[dt0][2] = fmaf(pv0[2], vg0_0, o_acc[dt0][2]);
                        o_acc[dt0][3] = fmaf(pv0[3], vg0_1, o_acc[dt0][3]);

                        o_acc[dt1][0] = fmaf(pv1[0], vg1_0, o_acc[dt1][0]);
                        o_acc[dt1][1] = fmaf(pv1[1], vg1_1, o_acc[dt1][1]);
                        o_acc[dt1][2] = fmaf(pv1[2], vg1_0, o_acc[dt1][2]);
                        o_acc[dt1][3] = fmaf(pv1[3], vg1_1, o_acc[dt1][3]);
                    } else if constexpr (HD == 256) {
                        const int c0 = (d0 - 128) + 16 * nt + 2 * tig;
                        const int c1 = c0 + 8;
                        const float2 ol0 = __half22float2(*reinterpret_cast<const __half2*>(s_o_hi + r_lo * 128 + c0));
                        const float2 oh0 = __half22float2(*reinterpret_cast<const __half2*>(s_o_hi + r_hi * 128 + c0));
                        *reinterpret_cast<__half2*>(s_o_hi + r_lo * 128 + c0) =
                            __floats2half2_rn(fmaf(pv0[0], vg0_0, ol0.x), fmaf(pv0[1], vg0_1, ol0.y));
                        *reinterpret_cast<__half2*>(s_o_hi + r_hi * 128 + c0) =
                            __floats2half2_rn(fmaf(pv0[2], vg0_0, oh0.x), fmaf(pv0[3], vg0_1, oh0.y));

                        const float2 ol1 = __half22float2(*reinterpret_cast<const __half2*>(s_o_hi + r_lo * 128 + c1));
                        const float2 oh1 = __half22float2(*reinterpret_cast<const __half2*>(s_o_hi + r_hi * 128 + c1));
                        *reinterpret_cast<__half2*>(s_o_hi + r_lo * 128 + c1) =
                            __floats2half2_rn(fmaf(pv1[0], vg1_0, ol1.x), fmaf(pv1[1], vg1_1, ol1.y));
                        *reinterpret_cast<__half2*>(s_o_hi + r_hi * 128 + c1) =
                            __floats2half2_rn(fmaf(pv1[2], vg1_0, oh1.x), fmaf(pv1[3], vg1_1, oh1.y));
                    }
                }
            }
            __syncthreads();
        }
    }

    // Epilogue: normalize O / l and write FP32 output (head-major or token-major).
    const float inv_l_lo = (l_lo > 0.0f) ? (1.0f / l_lo) : 0.0f;
    const float inv_l_hi = (l_hi > 0.0f) ? (1.0f / l_hi) : 0.0f;

    const int qidx_lo = q0 + r_lo;
    const int qidx_hi = q0 + r_hi;

    if (qidx_lo < L_q) {
        const size_t row_off = out_token_major
            ? (((size_t) qidx_lo * (size_t) H + (size_t) h) * (size_t) HD)
            : (((size_t) h * (size_t) L_q + (size_t) qidx_lo) * (size_t) HD);
        float* dst = out_f32 + row_off;
#pragma unroll
        for (int dt = 0; dt < ND_REG; ++dt) {
            dst[8 * dt + 2 * tig] = o_acc[dt][0] * inv_l_lo;
            dst[8 * dt + 2 * tig + 1] = o_acc[dt][1] * inv_l_lo;
        }
        if constexpr (HD == 256) {
#pragma unroll
            for (int dt = 0; dt < 16; ++dt) {
                const int c0 = 8 * dt + 2 * tig;
                const float2 v = __half22float2(*reinterpret_cast<const __half2*>(s_o_hi + r_lo * 128 + c0));
                dst[128 + c0] = v.x * inv_l_lo;
                dst[128 + c0 + 1] = v.y * inv_l_lo;
            }
        }
    }
    if (qidx_hi < L_q) {
        const size_t row_off = out_token_major
            ? (((size_t) qidx_hi * (size_t) H + (size_t) h) * (size_t) HD)
            : (((size_t) h * (size_t) L_q + (size_t) qidx_hi) * (size_t) HD);
        float* dst = out_f32 + row_off;
#pragma unroll
        for (int dt = 0; dt < ND_REG; ++dt) {
            dst[8 * dt + 2 * tig] = o_acc[dt][2] * inv_l_hi;
            dst[8 * dt + 2 * tig + 1] = o_acc[dt][3] * inv_l_hi;
        }
        if constexpr (HD == 256) {
#pragma unroll
            for (int dt = 0; dt < 16; ++dt) {
                const int c0 = 8 * dt + 2 * tig;
                const float2 v = __half22float2(*reinterpret_cast<const __half2*>(s_o_hi + r_hi * 128 + c0));
                dst[128 + c0] = v.x * inv_l_hi;
                dst[128 + c0 + 1] = v.y * inv_l_hi;
            }
        }
    }

    if (d_stats != nullptr && tid == 0) {
        atomicAdd(reinterpret_cast<unsigned long long*>(d_stats + 0), (unsigned long long) local_total);
        atomicAdd(reinterpret_cast<unsigned long long*>(d_stats + 1), (unsigned long long) local_selected);
    }
#undef ISSUE_DK_SLICE
#undef ISSUE_VT_TILE
#else
    (void) q_qs; (void) q_sc; (void) q_g; (void) q_blk_mean;
    (void) k_cent_qs; (void) k_cent_sc; (void) k_cent_g; (void) k_cent_f16;
    (void) dk_qs; (void) dk_sc; (void) dk_g; (void) v_cent; (void) v_qs; (void) v_sc; (void) v_g;
    (void) blk_len; (void) H; (void) H_kv; (void) L_q; (void) L_kv; (void) n_q_blocks; (void) n_blocks;
    (void) q_pos_offset; (void) scale; (void) beta; (void) causal; (void) use_approx; (void) use_key_smoothing;
    (void) use_sol_exp; (void) force_dense; (void) out_token_major; (void) alpha; (void) c0;
    (void) out_f32; (void) d_stats;
#endif
}

// -----------------------------------------------------------------------------
// Kernel 4: Dense FP16 Tensor Core (m16n8k16) FlashAttention Baseline
// -----------------------------------------------------------------------------
template <int HD>
__global__ void __launch_bounds__(128, 2) dense_fp16_tc_attn_kernel(
    const uint16_t* __restrict__ q_f16, const uint16_t* __restrict__ k_f16, const uint16_t* __restrict__ v_f16,
    int H, int H_kv, int L_q, int L_kv, float scale, bool causal, float* __restrict__ out_f32) {
#if defined(STRATA_SOL_ATTN2_DEV)
    static_assert(HD == 128 || HD == 256, "HD must be 128 or 256");
    constexpr int kQStride = HD + 8;
    constexpr int kKStride = HD + 8;
    constexpr int kPStride = 64 + 8;
    constexpr int kVStride = 64 + 8;

    const int qb = (int) blockIdx.x;
    const int h = (int) blockIdx.y;
    const int q0 = qb * kBlockQ;
    if (q0 >= L_q) return;

    const int hkv = h / (H / H_kv);
    const int tid = threadIdx.x;
    const int warp = tid >> 5;
    const int lane = tid & 31;
    const int g = lane >> 2;
    const int tig = lane & 3;
    const int lm = lane >> 3;
    const int l8 = lane & 7;

    const int nq_valid = min(kBlockQ, L_q - q0);
    const int max_q_pos = q0 + nq_valid - 1;
    const int n_blocks = (L_kv + kBlockK - 1) / kBlockK;
    const int n_valid_blks = causal ? min(n_blocks, (max_q_pos / kBlockK) + 1) : n_blocks;

    __shared__ alignas(16) uint16_t s_q[kBlockQ * kQStride];
    __shared__ alignas(16) uint16_t s_kv[kBlockK * kKStride];
    __shared__ alignas(16) uint16_t s_p[kBlockQ * kPStride];

    const size_t q_head_base = (size_t) h * (size_t) L_q * (size_t) HD;
    const size_t kv_head_base = (size_t) hkv * (size_t) L_kv * (size_t) HD;

    for (int idx = tid; idx < kBlockQ * (HD / 8); idx += 128) {
        const int r = idx / (HD / 8);
        const int c8 = (idx % (HD / 8)) * 8;
        uint4* dst = reinterpret_cast<uint4*>(s_q + r * kQStride + c8);
        if (q0 + r < L_q) {
            *dst = *reinterpret_cast<const uint4*>(q_f16 + q_head_base + (size_t) (q0 + r) * (size_t) HD + c8);
        } else {
            *dst = make_uint4(0u, 0u, 0u, 0u);
        }
    }
    __syncthreads();

    const int r_lo = 16 * warp + g;
    const int r_hi = r_lo + 8;
    const int qpos_lo = q0 + r_lo;
    const int qpos_hi = q0 + r_hi;

    float m_lo = -1e30f, l_lo = 0.0f;
    float m_hi = -1e30f, l_hi = 0.0f;
    constexpr int ND = HD / 8;
    float o_acc[ND][4];
#pragma unroll
    for (int dt = 0; dt < ND; ++dt) {
        o_acc[dt][0] = 0.0f; o_acc[dt][1] = 0.0f;
        o_acc[dt][2] = 0.0f; o_acc[dt][3] = 0.0f;
    }

    for (int jb = 0; jb < n_valid_blks; ++jb) {
        const int k_base = jb * kBlockK;
        const int blen = min(kBlockK, L_kv - k_base);

        for (int idx = tid; idx < kBlockK * (HD / 8); idx += 128) {
            const int r = idx / (HD / 8);
            const int c8 = (idx % (HD / 8)) * 8;
            uint4* dst = reinterpret_cast<uint4*>(s_kv + r * kKStride + c8);
            if (r < blen) {
                *dst = *reinterpret_cast<const uint4*>(k_f16 + kv_head_base + (size_t) (k_base + r) * (size_t) HD + c8);
            } else {
                *dst = make_uint4(0u, 0u, 0u, 0u);
            }
        }
        __syncthreads();

        float s_tile[8][4] = {};
        for (int d0 = 0; d0 < HD; d0 += 16) {
            uint32_t a[4];
            ldsm4(a, s_q + (16 * warp + 8 * (lm & 1) + l8) * kQStride + d0 + 8 * (lm >> 1));
#pragma unroll
            for (int nt = 0; nt < 4; ++nt) {
                uint32_t bq[4];
                ldsm4(bq, s_kv + (16 * nt + 8 * (lm >> 1) + l8) * kKStride + d0 + 8 * (lm & 1));
                mma_f16_m16n8k16(s_tile[2 * nt + 0], a, bq[0], bq[1]);
                mma_f16_m16n8k16(s_tile[2 * nt + 1], a, bq[2], bq[3]);
            }
        }

        float m_blk_lo = -1e30f, m_blk_hi = -1e30f;
#pragma unroll
        for (int nt = 0; nt < 8; ++nt) {
            const int k0 = 8 * nt + 2 * tig;
            const int k1 = k0 + 1;
            const bool v0_lo = (k0 < blen) && (!causal || (k_base + k0 <= qpos_lo));
            const bool v1_lo = (k1 < blen) && (!causal || (k_base + k1 <= qpos_lo));
            const bool v0_hi = (k0 < blen) && (!causal || (k_base + k0 <= qpos_hi));
            const bool v1_hi = (k1 < blen) && (!causal || (k_base + k1 <= qpos_hi));

            s_tile[nt][0] = v0_lo ? (s_tile[nt][0] * scale * kLog2E) : -1e30f;
            s_tile[nt][1] = v1_lo ? (s_tile[nt][1] * scale * kLog2E) : -1e30f;
            s_tile[nt][2] = v0_hi ? (s_tile[nt][2] * scale * kLog2E) : -1e30f;
            s_tile[nt][3] = v1_hi ? (s_tile[nt][3] * scale * kLog2E) : -1e30f;

            m_blk_lo = fmaxf(m_blk_lo, fmaxf(s_tile[nt][0], s_tile[nt][1]));
            m_blk_hi = fmaxf(m_blk_hi, fmaxf(s_tile[nt][2], s_tile[nt][3]));
        }
        m_blk_lo = fmaxf(m_blk_lo, __shfl_xor_sync(0xffffffffu, m_blk_lo, 1));
        m_blk_lo = fmaxf(m_blk_lo, __shfl_xor_sync(0xffffffffu, m_blk_lo, 2));
        m_blk_hi = fmaxf(m_blk_hi, __shfl_xor_sync(0xffffffffu, m_blk_hi, 1));
        m_blk_hi = fmaxf(m_blk_hi, __shfl_xor_sync(0xffffffffu, m_blk_hi, 2));

        const float m_lo_new = fmaxf(m_lo, m_blk_lo);
        const float m_hi_new = fmaxf(m_hi, m_blk_hi);
        const float sc_lo = (m_lo > -1e29f && m_lo_new > -1e29f) ? exp2f(m_lo - m_lo_new) : 0.0f;
        const float sc_hi = (m_hi > -1e29f && m_hi_new > -1e29f) ? exp2f(m_hi - m_hi_new) : 0.0f;
        m_lo = m_lo_new; m_hi = m_hi_new;
        l_lo *= sc_lo; l_hi *= sc_hi;
#pragma unroll
        for (int dt = 0; dt < ND; ++dt) {
            o_acc[dt][0] *= sc_lo; o_acc[dt][1] *= sc_lo;
            o_acc[dt][2] *= sc_hi; o_acc[dt][3] *= sc_hi;
        }

        float sum_lo = 0.0f, sum_hi = 0.0f;
#pragma unroll
        for (int nt = 0; nt < 8; ++nt) {
            const float p0 = (s_tile[nt][0] > -1e29f) ? exp2f(s_tile[nt][0] - m_lo) : 0.0f;
            const float p1 = (s_tile[nt][1] > -1e29f) ? exp2f(s_tile[nt][1] - m_lo) : 0.0f;
            const float p2 = (s_tile[nt][2] > -1e29f) ? exp2f(s_tile[nt][2] - m_hi) : 0.0f;
            const float p3 = (s_tile[nt][3] > -1e29f) ? exp2f(s_tile[nt][3] - m_hi) : 0.0f;
            sum_lo += p0 + p1;
            sum_hi += p2 + p3;
            const int k0 = 8 * nt + 2 * tig;
            *reinterpret_cast<__half2*>(s_p + r_lo * kPStride + k0) = __floats2half2_rn(p0, p1);
            *reinterpret_cast<__half2*>(s_p + r_hi * kPStride + k0) = __floats2half2_rn(p2, p3);
        }
        sum_lo += __shfl_xor_sync(0xffffffffu, sum_lo, 1);
        sum_lo += __shfl_xor_sync(0xffffffffu, sum_lo, 2);
        sum_hi += __shfl_xor_sync(0xffffffffu, sum_hi, 1);
        sum_hi += __shfl_xor_sync(0xffffffffu, sum_hi, 2);
        l_lo += sum_lo;
        l_hi += sum_hi;
        __syncthreads();

        for (int d0 = 0; d0 < HD; d0 += 64) {
            for (int idx = tid; idx < 64 * 64; idx += 128) {
                const int k = idx >> 6;
                const int d = idx & 63;
                const uint16_t val = (k < blen)
                    ? __ldg(v_f16 + kv_head_base + (size_t) (k_base + k) * (size_t) HD + (size_t) (d0 + d))
                    : (uint16_t) 0;
                s_kv[d * kVStride + k] = val;
            }
            __syncthreads();

            for (int k0 = 0; k0 < 64; k0 += 16) {
                uint32_t a[4];
                ldsm4(a, s_p + (16 * warp + 8 * (lm & 1) + l8) * kPStride + k0 + 8 * (lm >> 1));
#pragma unroll
                for (int nt = 0; nt < 4; ++nt) {
                    uint32_t bq[4];
                    ldsm4(bq, s_kv + (16 * nt + 8 * (lm >> 1) + l8) * kVStride + k0 + 8 * (lm & 1));
                    const int dt0 = (d0 / 8) + 2 * nt;
                    mma_f16_m16n8k16(o_acc[dt0 + 0], a, bq[0], bq[1]);
                    mma_f16_m16n8k16(o_acc[dt0 + 1], a, bq[2], bq[3]);
                }
            }
            __syncthreads();
        }
    }

    const float inv_l_lo = (l_lo > 0.0f) ? (1.0f / l_lo) : 0.0f;
    const float inv_l_hi = (l_hi > 0.0f) ? (1.0f / l_hi) : 0.0f;
    if (qpos_lo < L_q) {
        float* dst = out_f32 + ((size_t) h * (size_t) L_q + (size_t) qpos_lo) * (size_t) HD;
#pragma unroll
        for (int dt = 0; dt < ND; ++dt) {
            dst[8 * dt + 2 * tig] = o_acc[dt][0] * inv_l_lo;
            dst[8 * dt + 2 * tig + 1] = o_acc[dt][1] * inv_l_lo;
        }
    }
    if (qpos_hi < L_q) {
        float* dst = out_f32 + ((size_t) h * (size_t) L_q + (size_t) qpos_hi) * (size_t) HD;
#pragma unroll
        for (int dt = 0; dt < ND; ++dt) {
            dst[8 * dt + 2 * tig] = o_acc[dt][2] * inv_l_hi;
            dst[8 * dt + 2 * tig + 1] = o_acc[dt][3] * inv_l_hi;
        }
    }
#else
    (void) q_f16; (void) k_f16; (void) v_f16; (void) H; (void) H_kv; (void) L_q; (void) L_kv;
    (void) scale; (void) causal; (void) out_f32;
#endif
}

struct DevState {
    bool checked = false;
    bool ok = false;
    void* ws_buf = nullptr;
    size_t ws_cap = 0;
};

std::mutex g_mu;
DevState g_dev[32];

bool check_dev_ok(int dev) {
    if (dev < 0 || dev >= 32) return false;
    std::lock_guard<std::mutex> lk(g_mu);
    if (!g_dev[dev].checked) {
        int major = 0, minor = 0;
        bool ok = false;
        if (cudaDeviceGetAttribute(&major, cudaDevAttrComputeCapabilityMajor, dev) == cudaSuccess &&
            cudaDeviceGetAttribute(&minor, cudaDevAttrComputeCapabilityMinor, dev) == cudaSuccess) {
            const int mj = strata::cc_major_of(major);
            const int mn = strata::cc_minor_of(minor);
            if (mj == 12 && (mn == 0 || mn == 1)) {
                int occ = 0;
                if (cudaOccupancyMaxActiveBlocksPerMultiprocessor(&occ, sol_attn2_forward_kernel<128>, 128, 0) == cudaSuccess &&
                    occ > 0) {
                    ok = true;
                } else {
                    (void) cudaGetLastError();
                }
            }
        } else {
            (void) cudaGetLastError();
        }
        g_dev[dev].ok = ok;
        g_dev[dev].checked = true;
    }
    return g_dev[dev].ok;
}

void* ensure_workspace(int dev, size_t need) {
    std::lock_guard<std::mutex> lk(g_mu);
    auto& st = g_dev[dev];
    if (st.ws_cap >= need && st.ws_buf != nullptr) return st.ws_buf;
    if (st.ws_buf != nullptr) {
        cudaFree(st.ws_buf);
        st.ws_buf = nullptr;
        st.ws_cap = 0;
    }
    void* p = nullptr;
    if (cudaMalloc(&p, need) != cudaSuccess) {
        (void) cudaGetLastError();
        return nullptr;
    }
    st.ws_buf = p;
    st.ws_cap = need;
    return p;
}

}  // namespace

bool built() { return true; }

bool available() {
    int dev = 0;
    if (cudaGetDevice(&dev) != cudaSuccess) {
        (void) cudaGetLastError();
        return false;
    }
    return check_dev_ok(dev);
}

bool enabled() {
    static const bool env_on = [] {
        const char* v = std::getenv("STRATA_SOL_ATTN2");
        return v != nullptr && v[0] == '1' && v[1] == '\0';
    }();
    return env_on && available();
}

size_t prepared_kv_bytes(int H_kv, int L_kv, int D) {
    if (H_kv <= 0 || L_kv <= 0 || (D != 128 && D != 256)) return 0;
    const size_t n_blocks = (size_t) ((L_kv + kBlockK - 1) / kBlockK);
    const size_t hb = (size_t) H_kv * n_blocks;
    size_t off = 0;
    off = align256(off + hb * (size_t) (D / 2));                          // k_cent_qs
    off = align256(off + hb * (size_t) (D / 16));                         // k_cent_sc
    off = align256(off + hb * sizeof(float));                             // k_cent_g
    off = align256(off + hb * (size_t) D * sizeof(uint16_t));             // k_cent_f16
    off = align256(off + hb * (size_t) kBlockK * (size_t) (D / 2));       // dk_qs
    off = align256(off + hb * (size_t) kBlockK * (size_t) (D / 16));      // dk_sc
    off = align256(off + hb * (size_t) kBlockK * sizeof(float));          // dk_g
    off = align256(off + hb * (size_t) D * sizeof(float));                // v_cent
    off = align256(off + hb * (size_t) D * 32u);                          // v_qs
    off = align256(off + hb * (size_t) D * 4u);                           // v_sc
    off = align256(off + hb * (size_t) D * sizeof(float));                // v_g
    off = align256(off + n_blocks * sizeof(int32_t));                     // blk_len
    return off;
}

bool assign_prepared_kv(void* base, int H_kv, int L_kv, int D, SolAttn2PreparedKV& out) {
    if (!base || H_kv <= 0 || L_kv <= 0 || (D != 128 && D != 256)) return false;
    const size_t n_blocks = (size_t) ((L_kv + kBlockK - 1) / kBlockK);
    const size_t hb = (size_t) H_kv * n_blocks;
    uint8_t* p = static_cast<uint8_t*>(base);
    size_t off = 0;
    auto take = [&](size_t bytes) -> uint8_t* {
        uint8_t* cur = p + off;
        off = align256(off + bytes);
        return cur;
    };
    out = {};
    out.H_kv = H_kv;
    out.L_kv = L_kv;
    out.D = D;
    out.n_blocks = (int) n_blocks;
    out.k_cent_qs = take(hb * (size_t) (D / 2));
    out.k_cent_sc = take(hb * (size_t) (D / 16));
    out.k_cent_g = reinterpret_cast<float*>(take(hb * sizeof(float)));
    out.k_cent_f16 = reinterpret_cast<uint16_t*>(take(hb * (size_t) D * sizeof(uint16_t)));
    out.dk_qs = take(hb * (size_t) kBlockK * (size_t) (D / 2));
    out.dk_sc = take(hb * (size_t) kBlockK * (size_t) (D / 16));
    out.dk_g = reinterpret_cast<float*>(take(hb * (size_t) kBlockK * sizeof(float)));
    out.v_cent = reinterpret_cast<float*>(take(hb * (size_t) D * sizeof(float)));
    out.v_qs = take(hb * (size_t) D * 32u);
    out.v_sc = take(hb * (size_t) D * 4u);
    out.v_g = reinterpret_cast<float*>(take(hb * (size_t) D * sizeof(float)));
    out.blk_len = reinterpret_cast<int32_t*>(take(n_blocks * sizeof(int32_t)));
    return true;
}

size_t prepared_q_bytes(int H, int L_q, int D) {
    if (H <= 0 || L_q <= 0 || (D != 128 && D != 256)) return 0;
    const size_t hl = (size_t) H * (size_t) L_q;
    const size_t n_qb = (size_t) ((L_q + kBlockQ - 1) / kBlockQ);
    size_t off = 0;
    off = align256(off + hl * (size_t) (D / 2));
    off = align256(off + hl * (size_t) (D / 16));
    off = align256(off + hl * sizeof(float));
    off = align256(off + (size_t) H * n_qb * (size_t) D * sizeof(uint16_t));
    return off;
}

bool assign_prepared_q(void* base, int H, int L_q, int D, SolAttn2PreparedQ& out) {
    if (!base || H <= 0 || L_q <= 0 || (D != 128 && D != 256)) return false;
    const size_t hl = (size_t) H * (size_t) L_q;
    const size_t n_qb = (size_t) ((L_q + kBlockQ - 1) / kBlockQ);
    uint8_t* p = static_cast<uint8_t*>(base);
    size_t off = 0;
    auto take = [&](size_t bytes) -> uint8_t* {
        uint8_t* cur = p + off;
        off = align256(off + bytes);
        return cur;
    };
    out = {};
    out.H = H;
    out.L_q = L_q;
    out.D = D;
    out.n_q_blocks = (int) n_qb;
    out.q_qs = take(hl * (size_t) (D / 2));
    out.q_sc = take(hl * (size_t) (D / 16));
    out.q_g = reinterpret_cast<float*>(take(hl * sizeof(float)));
    out.q_blk_mean = reinterpret_cast<uint16_t*>(take((size_t) H * n_qb * (size_t) D * sizeof(uint16_t)));
    return true;
}

bool prepare_kv_f16(const uint16_t* k_f16, const uint16_t* v_f16, const SolAttn2Config& cfg,
                    const SolAttn2PreparedKV& out, void* stream) {
    if (!available() || !k_f16 || !v_f16 || !out.k_cent_qs || cfg.H_kv <= 0 || cfg.L_kv <= 0 ||
        (cfg.D != 128 && cfg.D != 256)) {
        return false;
    }
    const dim3 grid((unsigned) out.n_blocks, (unsigned) cfg.H_kv);
    sol_attn2_prepare_kv_kernel<<<grid, 128, 0, static_cast<cudaStream_t>(stream)>>>(
        k_f16, v_f16, cfg.L_kv, cfg.D, out.n_blocks, cfg.use_key_smoothing,
        out.k_cent_qs, out.k_cent_sc, out.k_cent_g, out.k_cent_f16,
        out.dk_qs, out.dk_sc, out.dk_g,
        out.v_cent, out.v_qs, out.v_sc, out.v_g, out.blk_len);
    return cudaGetLastError() == cudaSuccess;
}

bool quantize_q_f16(const uint16_t* q_f16, const SolAttn2Config& cfg,
                    const SolAttn2PreparedQ& out, void* stream) {
    if (!available() || !q_f16 || !out.q_qs || cfg.H <= 0 || cfg.L_q <= 0 ||
        (cfg.D != 128 && cfg.D != 256)) {
        return false;
    }
    const dim3 grid((unsigned) out.n_q_blocks, (unsigned) cfg.H);
    sol_attn2_quantize_q_f16_kernel<<<grid, 128, 0, static_cast<cudaStream_t>(stream)>>>(
        q_f16, cfg.L_q, cfg.D, out.n_q_blocks, out.q_qs, out.q_sc, out.q_g, out.q_blk_mean);
    return cudaGetLastError() == cudaSuccess;
}

bool forward(const SolAttn2PreparedQ& q, const SolAttn2PreparedKV& kv, const SolAttn2Config& cfg,
             float* out_f32, uint64_t* d_stats, void* stream) {
    if (!available() || !q.q_qs || !kv.k_cent_qs || !out_f32 || cfg.H <= 0 || cfg.H_kv <= 0 ||
        (cfg.H % cfg.H_kv) != 0 || cfg.L_q <= 0 || cfg.L_kv <= 0 || (cfg.D != 128 && cfg.D != 256)) {
        return false;
    }
    const float sc = (cfg.scale > 0.0f) ? cfg.scale : (1.0f / std::sqrt((float) cfg.D));
    const dim3 grid((unsigned) q.n_q_blocks, (unsigned) cfg.H);
    cudaStream_t st = static_cast<cudaStream_t>(stream);
    if (cfg.D == 128) {
        sol_attn2_forward_kernel<128><<<grid, 128, 0, st>>>(
            q.q_qs, q.q_sc, q.q_g, q.q_blk_mean,
            kv.k_cent_qs, kv.k_cent_sc, kv.k_cent_g, kv.k_cent_f16,
            kv.dk_qs, kv.dk_sc, kv.dk_g,
            kv.v_cent, kv.v_qs, kv.v_sc, kv.v_g, kv.blk_len,
            cfg.H, cfg.H_kv, cfg.L_q, cfg.L_kv, q.n_q_blocks, kv.n_blocks, cfg.q_pos_offset,
            sc, cfg.beta, cfg.causal, cfg.use_approx, cfg.use_key_smoothing, cfg.use_sol_exp, cfg.force_dense,
            cfg.out_token_major, cfg.sol_exp_alpha, cfg.sol_exp_c0, out_f32, d_stats);
    } else {
        sol_attn2_forward_kernel<256><<<grid, 128, 0, st>>>(
            q.q_qs, q.q_sc, q.q_g, q.q_blk_mean,
            kv.k_cent_qs, kv.k_cent_sc, kv.k_cent_g, kv.k_cent_f16,
            kv.dk_qs, kv.dk_sc, kv.dk_g,
            kv.v_cent, kv.v_qs, kv.v_sc, kv.v_g, kv.blk_len,
            cfg.H, cfg.H_kv, cfg.L_q, cfg.L_kv, q.n_q_blocks, kv.n_blocks, cfg.q_pos_offset,
            sc, cfg.beta, cfg.causal, cfg.use_approx, cfg.use_key_smoothing, cfg.use_sol_exp, cfg.force_dense,
            cfg.out_token_major, cfg.sol_exp_alpha, cfg.sol_exp_c0, out_f32, d_stats);
    }
    return cudaGetLastError() == cudaSuccess;
}

bool qsa_prompt_attn_sol2_f16(const float* q_f32_tm, const uint16_t* k_pool, const uint16_t* v_pool,
                              const int32_t* page_table, const int32_t* steps,
                              int H, int H_kv, int page_size, int n_q, float* attn_f32_tm, void* stream) {
    if (!enabled() || !q_f32_tm || !k_pool || !v_pool || !page_table || !steps || !attn_f32_tm) return false;
    if (H <= 0 || H_kv <= 0 || (H % H_kv) != 0 || page_size <= 0 || n_q < 64) return false;

    int dev = 0;
    if (cudaGetDevice(&dev) != cudaSuccess || dev < 0 || dev >= 32) {
        (void) cudaGetLastError();
        return false;
    }

    // Read first and last step metadata (kStepPos=0, kStepNKv=1) to verify contiguous causal prefill.
    int32_t first_step[2] = {}, last_step[2] = {};
    cudaStream_t st = static_cast<cudaStream_t>(stream);
    if (cudaMemcpyAsync(first_step, steps, sizeof(first_step), cudaMemcpyDeviceToHost, st) != cudaSuccess ||
        cudaMemcpyAsync(last_step, steps + (size_t) (n_q - 1) * 4u, sizeof(last_step), cudaMemcpyDeviceToHost, st) != cudaSuccess ||
        cudaStreamSynchronize(st) != cudaSuccess) {
        (void) cudaGetLastError();
        return false;
    }
    const int pos0 = first_step[0];
    const int pos_last = last_step[0];
    const int l_kv = last_step[1];
    if (pos0 < 0 || pos_last != pos0 + n_q - 1 || l_kv < pos_last + 1 || l_kv < 512) return false;

    constexpr int D = 256;
    const size_t kv_bytes = prepared_kv_bytes(H_kv, l_kv, D);
    const size_t q_bytes = prepared_q_bytes(H, n_q, D);
    const size_t total_ws = align256(kv_bytes) + align256(q_bytes);
    void* ws = ensure_workspace(dev, total_ws);
    if (!ws) return false;

    SolAttn2PreparedKV pkv;
    SolAttn2PreparedQ pq;
    if (!assign_prepared_kv(ws, H_kv, l_kv, D, pkv) ||
        !assign_prepared_q(static_cast<uint8_t*>(ws) + align256(kv_bytes), H, n_q, D, pq)) {
        return false;
    }

    static const float beta_env = [] {
        const char* v = std::getenv("STRATA_SOL_ATTN2_BETA");
        return (v && v[0]) ? std::strtof(v, nullptr) : 0.85f;
    }();

    SolAttn2Config cfg;
    cfg.H = H;
    cfg.H_kv = H_kv;
    cfg.L_q = n_q;
    cfg.L_kv = l_kv;
    cfg.D = D;
    cfg.q_pos_offset = pos0;
    cfg.beta = beta_env;
    cfg.causal = true;
    cfg.use_approx = true;
    cfg.use_key_smoothing = true;
    cfg.use_sol_exp = true;
    cfg.force_dense = false;
    cfg.out_token_major = true;

    const dim3 grid_q((unsigned) pq.n_q_blocks, (unsigned) H);
    sol_attn2_quantize_q_f32_tm_kernel<<<grid_q, 128, 0, st>>>(
        q_f32_tm, H, n_q, D, pq.n_q_blocks, pq.q_qs, pq.q_sc, pq.q_g, pq.q_blk_mean);

    const dim3 grid_kv((unsigned) pkv.n_blocks, (unsigned) H_kv);
    sol_attn2_prepare_paged_kv_f16_kernel<<<grid_kv, 128, 0, st>>>(
        k_pool, v_pool, page_table, H_kv, l_kv, D, page_size, pkv.n_blocks, cfg.use_key_smoothing,
        pkv.k_cent_qs, pkv.k_cent_sc, pkv.k_cent_g, pkv.k_cent_f16,
        pkv.dk_qs, pkv.dk_sc, pkv.dk_g,
        pkv.v_cent, pkv.v_qs, pkv.v_sc, pkv.v_g, pkv.blk_len);

    if (cudaGetLastError() != cudaSuccess) return false;
    return forward(pq, pkv, cfg, attn_f32_tm, nullptr, stream);
}

bool dense_fp16_tc_baseline(const uint16_t* q_f16, const uint16_t* k_f16, const uint16_t* v_f16,
                            const SolAttn2Config& cfg, float* out_f32, void* stream) {
    if (!available() || !q_f16 || !k_f16 || !v_f16 || !out_f32 || cfg.H <= 0 || cfg.H_kv <= 0 ||
        (cfg.H % cfg.H_kv) != 0 || cfg.L_q <= 0 || cfg.L_kv <= 0 || (cfg.D != 128 && cfg.D != 256)) {
        return false;
    }
    const float sc = (cfg.scale > 0.0f) ? cfg.scale : (1.0f / std::sqrt((float) cfg.D));
    const dim3 grid((unsigned) ((cfg.L_q + kBlockQ - 1) / kBlockQ), (unsigned) cfg.H);
    cudaStream_t st = static_cast<cudaStream_t>(stream);
    if (cfg.D == 128) {
        dense_fp16_tc_attn_kernel<128><<<grid, 128, 0, st>>>(
            q_f16, k_f16, v_f16, cfg.H, cfg.H_kv, cfg.L_q, cfg.L_kv, sc, cfg.causal, out_f32);
    } else {
        dense_fp16_tc_attn_kernel<256><<<grid, 128, 0, st>>>(
            q_f16, k_f16, v_f16, cfg.H, cfg.H_kv, cfg.L_q, cfg.L_kv, sc, cfg.causal, out_f32);
    }
    return cudaGetLastError() == cudaSuccess;
}

}  // namespace strata::kernels::sol_attn2
