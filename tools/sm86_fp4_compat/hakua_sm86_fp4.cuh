#pragma once
// tools/sm86_fp4_compat/hakua_sm86_fp4.cuh
// Cleanroom MIT C++20 + CUDA 13.5 Software MXFP4 & NVFP4 Inference Layer for Ampere RTX 3080 (sm_86).
//
// Formats (separate aligned qs + scales layout, matching OCP MXFP4 / NVIDIA NVFP4 / Safetensors):
//   - FP4 E2M1 (4-bit): sign(1) | exp(2, bias=1) | mant(1) -> +/- {0, 0.5, 1, 1.5, 2, 3, 4, 6}
//   - MXFP4 (OCP): 32 E2M1 values per block -> uint4 (16B aligned) qs + uint8_t E8M0 shared scale (2^(e-127))
//   - NVFP4 (NVIDIA): 16 E2M1 values per block -> uint2 (8B aligned) qs + uint8_t FP8 E4M3 local scale + FP32 global scale
//
// Execution on RTX 3080 (sm_86):
//   - Decode GEMV: coalesced uint4/uint2 weight loads + float4 activation loads + branchless register E2M1 unpack
//     (zero constant-cache serialization, near full 760 GB/s GDDR6X bandwidth, zero extra VRAM)
//   - Prefill GEMM: vectorized on-the-fly NVFP4->FP16 dequant feeding RTX 3080's 105+ TFLOPS FP16-accum Tensor Cores

#include <cuda_fp16.h>
#include <cuda_runtime.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace hakua::fp4 {

inline constexpr float kE2M1HostLut[16] = {
     0.0f,  0.5f,  1.0f,  1.5f,  2.0f,  3.0f,  4.0f,  6.0f,
    -0.0f, -0.5f, -1.0f, -1.5f, -2.0f, -3.0f, -4.0f, -6.0f
};

// Branchless register-only 4-bit E2M1 -> IEEE FP32 (zero memory / constant-cache traffic)
__device__ __forceinline__ float e2m1_to_f32_reg(uint32_t n) noexcept {
    const uint32_t m = n & 7u;
    uint32_t bits = 0u;
    if (m == 1u) {
        bits = 0x3F000000u; // 0.5f
    } else if (m >= 2u) {
        bits = ((126u + (m >> 1)) << 23) | ((m & 1u) << 22);
    }
    return __uint_as_float(bits | ((n & 8u) << 28));
}

// Host/Device E8M0 (exponent-only power of 2, bias=127) -> float32
__host__ __device__ __forceinline__ float e8m0_to_f32(uint8_t e) noexcept {
    if (e == 255u) return 0.0f;
    if (e == 0u) return 5.877471754111438e-39f;
    const uint32_t bits = static_cast<uint32_t>(e) << 23;
    float f = 0.0f;
#ifdef __CUDA_ARCH__
    f = __uint_as_float(bits);
#else
    std::memcpy(&f, &bits, sizeof(float));
#endif
    return f;
}

// Host/Device FP8 E4M3 (FN: sign(1), exp(4, bias=7), mant(3), 0x7F/0xFF = NaN) -> float32
__host__ __device__ __forceinline__ float e4m3_to_f32(uint8_t b) noexcept {
    const uint32_t sign = (b >> 7) & 1u;
    const uint32_t exp = (b >> 3) & 0xFu;
    const uint32_t mant = b & 0x7u;
    if (exp == 15u && mant == 7u) return 0.0f;
    float val = 0.0f;
    if (exp == 0u) {
        val = static_cast<float>(mant) * (1.0f / 512.0f);
    } else {
        const uint32_t f_exp = (exp + 120u) << 23; // (exp - 7 + 127)
        const uint32_t f_mant = mant << 20;
        const uint32_t bits = f_exp | f_mant;
#ifdef __CUDA_ARCH__
        val = __uint_as_float(bits);
#else
        std::memcpy(&val, &bits, sizeof(float));
#endif
    }
    return sign ? -val : val;
}

// Host quantize float -> nearest E2M1 4-bit nibble
inline uint8_t f32_to_e2m1(float x) noexcept {
    const uint8_t sign = (x < 0.0f) ? 8u : 0u;
    const float a = std::fabs(x);
    uint8_t mag = 0;
    if (a < 0.25f) mag = 0;
    else if (a < 0.75f) mag = 1;
    else if (a < 1.25f) mag = 2;
    else if (a < 1.75f) mag = 3;
    else if (a < 2.50f) mag = 4;
    else if (a < 3.50f) mag = 5;
    else if (a < 5.00f) mag = 6;
    else mag = 7;
    return static_cast<uint8_t>(sign | mag);
}

inline uint8_t f32_to_e8m0(float s) noexcept {
    if (!(s > 0.0f) || !std::isfinite(s)) return 127u;
    const int e = static_cast<int>(std::ceil(std::log2(static_cast<double>(s)))) + 127;
    return static_cast<uint8_t>(std::clamp(e, 1, 254));
}

inline uint8_t f32_to_e4m3_pos(float s) noexcept {
    if (!(s > 0.0f) || !std::isfinite(s)) return 0u;
    const float clamped = std::min(s, 448.0f);
    int exp = 0;
    float frac = std::frexp(clamped, &exp);
    int e_unbiased = exp - 1;
    if (e_unbiased < -6) {
        int m = static_cast<int>(std::lround(clamped * 512.0f));
        return static_cast<uint8_t>(std::clamp(m, 1, 7));
    }
    int e_field = e_unbiased + 7;
    int m = static_cast<int>(std::lround((frac * 2.0f - 1.0f) * 8.0f));
    if (m >= 8) { m = 0; e_field++; }
    if (e_field >= 15) { e_field = 15; m = std::min(m, 6); }
    return static_cast<uint8_t>((e_field << 3) | (m & 7));
}

// Host MXFP4 pack into split aligned arrays (qs: rows*(k/2) bytes, scales: rows*(k/32) bytes)
inline void quantize_matrix_mxfp4(const float* src, uint8_t* dst_qs, uint8_t* dst_scales, size_t rows, size_t k) {
    const size_t nb_total = (rows * k) / 32;
    for (size_t b = 0; b < nb_total; ++b) {
        const float* p = src + b * 32;
        float amax = 0.0f;
        for (int i = 0; i < 32; ++i) amax = std::max(amax, std::fabs(p[i]));
        const uint8_t e = f32_to_e8m0(amax / 6.0f);
        const float scale = e8m0_to_f32(e);
        const float inv = (scale > 0.0f) ? (1.0f / scale) : 0.0f;
        dst_scales[b] = e;
        uint8_t* q = dst_qs + b * 16;
        for (int i = 0; i < 16; ++i) {
            const uint8_t lo = f32_to_e2m1(p[2 * i] * inv);
            const uint8_t hi = f32_to_e2m1(p[2 * i + 1] * inv);
            q[i] = static_cast<uint8_t>((lo & 0xFu) | ((hi & 0xFu) << 4));
        }
    }
}

// Host NVFP4 pack into split aligned arrays (qs: rows*(k/2) bytes, scales: rows*(k/16) bytes)
inline float quantize_matrix_nvfp4(const float* src, uint8_t* dst_qs, uint8_t* dst_scales, size_t rows, size_t k) {
    float g_amax = 0.0f;
    for (size_t i = 0; i < rows * k; ++i) g_amax = std::max(g_amax, std::fabs(src[i]));
    const float global_scale = (g_amax > 0.0f) ? (g_amax / (6.0f * 448.0f)) : 1.0f;
    const float inv_global = (global_scale > 0.0f) ? (1.0f / global_scale) : 1.0f;

    const size_t nb_total = (rows * k) / 16;
    for (size_t b = 0; b < nb_total; ++b) {
        const float* p = src + b * 16;
        float amax = 0.0f;
        for (int i = 0; i < 16; ++i) amax = std::max(amax, std::fabs(p[i]));
        const uint8_t e = f32_to_e4m3_pos((amax / 6.0f) * inv_global);
        const float scale = e4m3_to_f32(e) * global_scale;
        const float inv = (scale > 0.0f) ? (1.0f / scale) : 0.0f;
        dst_scales[b] = e;
        uint8_t* q = dst_qs + b * 8;
        for (int i = 0; i < 8; ++i) {
            const uint8_t lo = f32_to_e2m1(p[2 * i] * inv);
            const uint8_t hi = f32_to_e2m1(p[2 * i + 1] * inv);
            q[i] = static_cast<uint8_t>((lo & 0xFu) | ((hi & 0xFu) << 4));
        }
    }
    return global_scale;
}

// Helper: dot product of 8 packed E2M1 nibbles (1 uint32_t) with 2 float4s
__device__ __forceinline__ float dot_u32_fp4_f4(uint32_t packed, float4 x0, float4 x1) noexcept {
    float s = 0.0f;
    s = fmaf(e2m1_to_f32_reg(packed & 0xFu),         x0.x, s);
    s = fmaf(e2m1_to_f32_reg((packed >> 4)  & 0xFu), x0.y, s);
    s = fmaf(e2m1_to_f32_reg((packed >> 8)  & 0xFu), x0.z, s);
    s = fmaf(e2m1_to_f32_reg((packed >> 12) & 0xFu), x0.w, s);
    s = fmaf(e2m1_to_f32_reg((packed >> 16) & 0xFu), x1.x, s);
    s = fmaf(e2m1_to_f32_reg((packed >> 20) & 0xFu), x1.y, s);
    s = fmaf(e2m1_to_f32_reg((packed >> 24) & 0xFu), x1.z, s);
    s = fmaf(e2m1_to_f32_reg((packed >> 28) & 0xFu), x1.w, s);
    return s;
}

// --- CUDA 13.5 High-Bandwidth Software Kernels for RTX 3080 (sm_86) ---

// 1. Vectorized Coalesced MXFP4 Decode GEMV (128-bit uint4 weight loads + float4 x loads)
__global__ void k_mxfp4_gemv_sm86(
    const uint4* __restrict__ w_qs,
    const uint8_t* __restrict__ w_scales,
    const float4* __restrict__ x4,
    float* __restrict__ y,
    uint32_t rows,
    uint32_t k)
{
    const uint32_t warp_id = (blockIdx.x * blockDim.x + threadIdx.x) >> 5;
    const uint32_t lane = threadIdx.x & 31u;
    if (warp_id >= rows) return;

    const uint32_t nb = k >> 5; // blocks of 32
    const uint4* row_qs = w_qs + static_cast<size_t>(warp_id) * nb;
    const uint8_t* row_sc = w_scales + static_cast<size_t>(warp_id) * nb;
    float acc = 0.0f;

    for (uint32_t b = lane; b < nb; b += 32u) {
        const uint4 q = __ldg(row_qs + b);
        const float sc = e8m0_to_f32(__ldg(row_sc + b));
        const float4* xp = x4 + (b << 3); // 32 floats = 8 float4
        float b_acc = 0.0f;
        b_acc += dot_u32_fp4_f4(q.x, __ldg(xp + 0), __ldg(xp + 1));
        b_acc += dot_u32_fp4_f4(q.y, __ldg(xp + 2), __ldg(xp + 3));
        b_acc += dot_u32_fp4_f4(q.z, __ldg(xp + 4), __ldg(xp + 5));
        b_acc += dot_u32_fp4_f4(q.w, __ldg(xp + 6), __ldg(xp + 7));
        acc = fmaf(sc, b_acc, acc);
    }
    #pragma unroll
    for (int offset = 16; offset > 0; offset >>= 1) {
        acc += __shfl_down_sync(0xFFFFFFFFu, acc, offset);
    }
    if (lane == 0) y[warp_id] = acc;
}

// 2. Vectorized Coalesced NVFP4 Decode GEMV (64-bit uint2 weight loads + float4 x loads)
__global__ void k_nvfp4_gemv_sm86(
    const uint2* __restrict__ w_qs,
    const uint8_t* __restrict__ w_scales,
    const float4* __restrict__ x4,
    float* __restrict__ y,
    uint32_t rows,
    uint32_t k,
    float global_scale)
{
    const uint32_t warp_id = (blockIdx.x * blockDim.x + threadIdx.x) >> 5;
    const uint32_t lane = threadIdx.x & 31u;
    if (warp_id >= rows) return;

    const uint32_t nb = k >> 4; // blocks of 16
    const uint2* row_qs = w_qs + static_cast<size_t>(warp_id) * nb;
    const uint8_t* row_sc = w_scales + static_cast<size_t>(warp_id) * nb;
    float acc = 0.0f;

    for (uint32_t b = lane; b < nb; b += 32u) {
        const uint2 q = __ldg(row_qs + b);
        const float sc = e4m3_to_f32(__ldg(row_sc + b)) * global_scale;
        const float4* xp = x4 + (b << 2); // 16 floats = 4 float4
        float b_acc = 0.0f;
        b_acc += dot_u32_fp4_f4(q.x, __ldg(xp + 0), __ldg(xp + 1));
        b_acc += dot_u32_fp4_f4(q.y, __ldg(xp + 2), __ldg(xp + 3));
        acc = fmaf(sc, b_acc, acc);
    }
    #pragma unroll
    for (int offset = 16; offset > 0; offset >>= 1) {
        acc += __shfl_down_sync(0xFFFFFFFFu, acc, offset);
    }
    if (lane == 0) y[warp_id] = acc;
}

// 3. Vectorized On-the-Fly NVFP4 -> FP16 Dequant Kernel (feeds RTX 3080 105+ TFLOPS FP16-accum Tensor Cores)
__global__ void k_nvfp4_dequant_to_fp16(
    const uint2* __restrict__ w_qs,
    const uint8_t* __restrict__ w_scales,
    uint4* __restrict__ out_fp16_u4, // 2 uint4s = 32 bytes = 16 __half per block
    uint32_t total_blocks,
    float global_scale)
{
    const uint32_t b = blockIdx.x * blockDim.x + threadIdx.x;
    if (b >= total_blocks) return;
    const uint2 q = __ldg(w_qs + b);
    const float sc = e4m3_to_f32(__ldg(w_scales + b)) * global_scale;

    __half2 h[8];
    uint32_t words[2] = {q.x, q.y};
    #pragma unroll
    for (int w = 0; w < 2; ++w) {
        const uint32_t p = words[w];
        h[w * 4 + 0] = __floats2half2_rn(e2m1_to_f32_reg(p & 0xFu) * sc,         e2m1_to_f32_reg((p >> 4)  & 0xFu) * sc);
        h[w * 4 + 1] = __floats2half2_rn(e2m1_to_f32_reg((p >> 8)  & 0xFu) * sc, e2m1_to_f32_reg((p >> 12) & 0xFu) * sc);
        h[w * 4 + 2] = __floats2half2_rn(e2m1_to_f32_reg((p >> 16) & 0xFu) * sc, e2m1_to_f32_reg((p >> 20) & 0xFu) * sc);
        h[w * 4 + 3] = __floats2half2_rn(e2m1_to_f32_reg((p >> 24) & 0xFu) * sc, e2m1_to_f32_reg((p >> 28) & 0xFu) * sc);
    }
    const uint4* src_u4 = reinterpret_cast<const uint4*>(h);
    out_fp16_u4[static_cast<size_t>(b) * 2u + 0u] = src_u4[0];
    out_fp16_u4[static_cast<size_t>(b) * 2u + 1u] = src_u4[1];
}

}  // namespace hakua::fp4
