// engine/src/glimmer/glimmer_pseudo_p2p.cu
// Cleanroom Windows WDDM Pseudo-GPU P2P & Pseudo-SLI Asymmetric TP2 Synchronization Kernels.

#include "glimmer_pseudo_p2p.hpp"

#include <cuda_bf16.h>
#include <cuda_fp16.h>
#include <cmath>
#include <cstring>

namespace strata::glimmer::pseudo_p2p {

namespace {

struct Q81BlockRawLocal {
    __half2 ds;
    int8_t  qs[32];
};
static_assert(sizeof(Q81BlockRawLocal) == 36, "Q81BlockRawLocal must be 36 bytes");

__device__ __forceinline__ float p2p_q81_finite_clamp(float x) {
    if (!isfinite(x)) return 0.0f;
    return fminf(fmaxf(x, -65504.0f), 65504.0f);
}

__device__ __forceinline__ float p2p_q81_div_full(float a, float b) {
    return __fdiv_rn(a, b);
}

__device__ __forceinline__ void p2p_q81_quant_subwarp4_write(
    float4 v, int lane, Q81BlockRawLocal* dst_blk) {
    const int sublane = lane & 7;
    const int src_lane = lane & ~7;
    float amax = fmaxf(fmaxf(fabsf(v.x), fabsf(v.y)), fmaxf(fabsf(v.z), fabsf(v.w)));
    float sum = (v.x + v.y) + (v.z + v.w);
#pragma unroll
    for (int off = 4; off > 0; off >>= 1) {
        amax = fmaxf(amax, __shfl_xor_sync(0xffffffffu, amax, off));
        sum += __shfl_xor_sync(0xffffffffu, sum, off);
    }
    float d = 0.0f;
    float inv_d = 0.0f;
    if (sublane == 0) {
        d = p2p_q81_finite_clamp(p2p_q81_div_full(amax, 127.0f));
        inv_d = (amax != 0.0f && d != 0.0f) ? p2p_q81_div_full(1.0f, d) : 0.0f;
    }
    inv_d = __shfl_sync(0xffffffffu, inv_d, src_lane);
    uint32_t packed = 0u;
    if (amax != 0.0f) {
        const float q0 = roundf(v.x * inv_d);
        const float q1 = roundf(v.y * inv_d);
        const float q2 = roundf(v.z * inv_d);
        const float q3 = roundf(v.w * inv_d);
        const int8_t b0 = static_cast<int8_t>(q0 > 127.0f ? 127.0f : (q0 < -127.0f ? -127.0f : q0));
        const int8_t b1 = static_cast<int8_t>(q1 > 127.0f ? 127.0f : (q1 < -127.0f ? -127.0f : q1));
        const int8_t b2 = static_cast<int8_t>(q2 > 127.0f ? 127.0f : (q2 < -127.0f ? -127.0f : q2));
        const int8_t b3 = static_cast<int8_t>(q3 > 127.0f ? 127.0f : (q3 < -127.0f ? -127.0f : q3));
        packed = static_cast<uint32_t>(static_cast<uint8_t>(b0)) |
                 (static_cast<uint32_t>(static_cast<uint8_t>(b1)) << 8) |
                 (static_cast<uint32_t>(static_cast<uint8_t>(b2)) << 16) |
                 (static_cast<uint32_t>(static_cast<uint8_t>(b3)) << 24);
    }
    reinterpret_cast<uint32_t*>(dst_blk->qs)[sublane] = packed;
    if (sublane == 0) {
        dst_blk->ds = __halves2half2(__float2half(d), __float2half(p2p_q81_finite_clamp(sum)));
    }
}

__device__ __forceinline__ void spin_wait_u32(const uint32_t* flag_ptr, uint32_t target, uint32_t* err_flag);

template <bool kBf16, bool kSpin>
__global__ void __launch_bounds__(1024) k_fused_tp_reduce_residual_rmsnorm_vec4(
    float* __restrict__ res,
    const float* __restrict__ branch,
    const void* __restrict__ peer_y,
    const float* __restrict__ post_w,
    const float* __restrict__ next_w,
    float* __restrict__ out_norm,
    Q81BlockRawLocal* __restrict__ out_q8_1,
    int n_embd,
    float post_eps,
    float pre_eps,
    const uint32_t* dev_seq,
    const uint32_t* flag_done,
    uint32_t* err_flag) {
    constexpr int kBlock = 1024;
    constexpr int kWarps = kBlock >> 5;
    constexpr int kMaxV4 = 2;
    const int row = static_cast<int>(blockIdx.x);
    const int tid = static_cast<int>(threadIdx.x);
    const int warp = tid >> 5;
    const int lane = tid & 31;

    if constexpr (kSpin) {
        if (tid == 0) {
            spin_wait_u32(flag_done, *dev_seq, err_flag);
        }
        __syncthreads();
    }

    const int n4 = n_embd >> 2;
    const int n_blks = n_embd >> 5;
    const size_t row_off = static_cast<size_t>(row) * static_cast<size_t>(n_embd);
    float4* rr4 = reinterpret_cast<float4*>(res + row_off);
    const float4* br4 = reinterpret_cast<const float4*>(branch + row_off);
    const float4* pw4 = reinterpret_cast<const float4*>(post_w);
    const float4* nw4 = reinterpret_cast<const float4*>(next_w);
    float4* yr4 = (out_norm != nullptr) ? reinterpret_cast<float4*>(out_norm + row_off) : nullptr;
    Q81BlockRawLocal* q_row = (out_q8_1 != nullptr)
        ? (out_q8_1 + static_cast<size_t>(row) * static_cast<size_t>(n_blks))
        : nullptr;

    __shared__ float warp_sum_b[kWarps];
    __shared__ float warp_sum_r[kWarps];
    float4 reg[kMaxV4];

    // 1. Load local branch + peer partial (BF16 or FP32 over PCIe) and sum in registers + RMSNorm (post_eps)
    float bsum = 0.0f;
#pragma unroll
    for (int k = 0; k < kMaxV4; ++k) {
        const int idx = tid + k * kBlock;
        if (idx < n4) {
            float4 b = br4[idx];
            if constexpr (kBf16) {
                const uint2 packed = reinterpret_cast<const uint2*>(
                    static_cast<const __nv_bfloat16*>(peer_y) + row_off)[idx];
                const __nv_bfloat162 b0 = *reinterpret_cast<const __nv_bfloat162*>(&packed.x);
                const __nv_bfloat162 b1 = *reinterpret_cast<const __nv_bfloat162*>(&packed.y);
                const float2 f0 = __bfloat1622float2(b0);
                const float2 f1 = __bfloat1622float2(b1);
                b.x += f0.x; b.y += f0.y; b.z += f1.x; b.w += f1.y;
            } else {
                const float4 p = reinterpret_cast<const float4*>(
                    static_cast<const float*>(peer_y) + row_off)[idx];
                b.x += p.x; b.y += p.y; b.z += p.z; b.w += p.w;
            }
            reg[k] = b;
            bsum = fmaf(b.x, b.x, fmaf(b.y, b.y, fmaf(b.z, b.z, fmaf(b.w, b.w, bsum))));
        }
    }
#pragma unroll
    for (int d = 16; d > 0; d >>= 1) bsum += __shfl_xor_sync(0xffffffffu, bsum, d);
    if (lane == 0) warp_sum_b[warp] = bsum;
    __syncthreads();
    if (warp == 0) {
        float tot = (lane < kWarps) ? warp_sum_b[lane] : 0.0f;
#pragma unroll
        for (int d = (kWarps >> 1); d > 0; d >>= 1) tot += __shfl_xor_sync(0xffffffffu, tot, d);
        __syncwarp();
        if (lane == 0) warp_sum_b[0] = rsqrtf(tot / static_cast<float>(n_embd) + post_eps);
    }
    __syncthreads();
    const float binv = warp_sum_b[0];

    // 2. Update res in-place + accumulate pre-RMSNorm sum (pre_eps)
    float rsum = 0.0f;
#pragma unroll
    for (int k = 0; k < kMaxV4; ++k) {
        const int idx = tid + k * kBlock;
        if (idx < n4) {
            const float4 r = rr4[idx];
            const float4 pw = __ldg(pw4 + idx);
            const float4 b = reg[k];
            const float4 u = make_float4(fmaf(b.x * binv, pw.x, r.x),
                                         fmaf(b.y * binv, pw.y, r.y),
                                         fmaf(b.z * binv, pw.z, r.z),
                                         fmaf(b.w * binv, pw.w, r.w));
            rr4[idx] = u;
            reg[k] = u;
            rsum = fmaf(u.x, u.x, fmaf(u.y, u.y, fmaf(u.z, u.z, fmaf(u.w, u.w, rsum))));
        }
    }
#pragma unroll
    for (int d = 16; d > 0; d >>= 1) rsum += __shfl_xor_sync(0xffffffffu, rsum, d);
    if (lane == 0) warp_sum_r[warp] = rsum;
    __syncthreads();
    if (warp == 0) {
        float tot = (lane < kWarps) ? warp_sum_r[lane] : 0.0f;
#pragma unroll
        for (int d = (kWarps >> 1); d > 0; d >>= 1) tot += __shfl_xor_sync(0xffffffffu, tot, d);
        __syncwarp();
        if (lane == 0) warp_sum_r[0] = rsqrtf(tot / static_cast<float>(n_embd) + pre_eps);
    }
    __syncthreads();
    const float rinv = warp_sum_r[0];

    // 3. Emit out_norm + optional Q8_1
#pragma unroll
    for (int k = 0; k < kMaxV4; ++k) {
        const int idx = tid + k * kBlock;
        if (idx < n4) {
            const float4 nw = __ldg(nw4 + idx);
            const float4 u = reg[k];
            const float4 v = make_float4(u.x * rinv * nw.x, u.y * rinv * nw.y,
                                         u.z * rinv * nw.z, u.w * rinv * nw.w);
            if (yr4 != nullptr) yr4[idx] = v;
            if (q_row != nullptr) p2p_q81_quant_subwarp4_write(v, lane, q_row + (idx >> 3));
        }
    }
}

inline constexpr uint64_t kMaxSpinIters = 200000000ull; // bounded guard (NASA JPL Rule 2)

__device__ __forceinline__ uint32_t load_acquire_sys_u32(const uint32_t* ptr) {
#if defined(__CUDA_ARCH__) && __CUDA_ARCH__ >= 700
    uint32_t v;
    asm volatile("ld.acquire.sys.global.u32 %0, [%1];" : "=r"(v) : "l"(ptr) : "memory");
    return v;
#else
    const uint32_t v = *reinterpret_cast<const volatile uint32_t*>(ptr);
    __threadfence_system();
    return v;
#endif
}

__device__ __forceinline__ void store_release_sys_u32(uint32_t* ptr, uint32_t val) {
#if defined(__CUDA_ARCH__) && __CUDA_ARCH__ >= 700
    asm volatile("st.release.sys.global.u32 [%0], %1;" :: "l"(ptr), "r"(val) : "memory");
#else
    __threadfence_system();
    *reinterpret_cast<volatile uint32_t*>(ptr) = val;
    __threadfence_system();
#endif
}

__device__ __forceinline__ void spin_wait_u32(const uint32_t* flag_ptr, uint32_t target, uint32_t* err_flag) {
    for (uint64_t iter = 0; iter < kMaxSpinIters; ++iter) {
        if (load_acquire_sys_u32(flag_ptr) >= target) return;
#if defined(__CUDA_ARCH__) && __CUDA_ARCH__ >= 700
        if (iter >= 256ull) __nanosleep(32);
#endif
    }
    if (err_flag) {
        atomicAdd(err_flag, 1u);
    }
}

__global__ void k_wait_ack_before_pack(const uint32_t* ack_flag, const uint32_t* dev_seq, uint32_t* err_flag) {
    const uint32_t prev_seq = *dev_seq;
    if (prev_seq > 0u) {
        spin_wait_u32(ack_flag, prev_seq, err_flag);
    }
}

__global__ void k_pack_vec_bf16(const float* __restrict__ src, __nv_bfloat16* __restrict__ dst, int elems) {
    const int idx = (blockIdx.x * blockDim.x + threadIdx.x) * 4;
    if (idx + 3 < elems) {
        const float4 v = *reinterpret_cast<const float4*>(src + idx);
        __nv_bfloat162 b0 = __floats2bfloat162_rn(v.x, v.y);
        __nv_bfloat162 b1 = __floats2bfloat162_rn(v.z, v.w);
        uint2 packed;
        packed.x = *reinterpret_cast<const uint32_t*>(&b0);
        packed.y = *reinterpret_cast<const uint32_t*>(&b1);
        *reinterpret_cast<uint2*>(dst + idx) = packed;
    } else {
        for (int i = idx; i < elems && i < idx + 4; ++i) dst[i] = __float2bfloat16_rn(src[i]);
    }
}

__global__ void k_pack_vec_fp32(const float* __restrict__ src, float* __restrict__ dst, int elems) {
    const int idx = (blockIdx.x * blockDim.x + threadIdx.x) * 4;
    if (idx + 3 < elems) {
        *reinterpret_cast<float4*>(dst + idx) = *reinterpret_cast<const float4*>(src + idx);
    } else {
        for (int i = idx; i < elems && i < idx + 4; ++i) dst[i] = src[i];
    }
}

__global__ void k_unpack_vec_bf16(const __nv_bfloat16* __restrict__ src, float* __restrict__ dst, int elems) {
    const int idx = (blockIdx.x * blockDim.x + threadIdx.x) * 4;
    if (idx + 3 < elems) {
        const uint2 packed = *reinterpret_cast<const uint2*>(src + idx);
        const __nv_bfloat162 b0 = *reinterpret_cast<const __nv_bfloat162*>(&packed.x);
        const __nv_bfloat162 b1 = *reinterpret_cast<const __nv_bfloat162*>(&packed.y);
        const float2 f0 = __bfloat1622float2(b0);
        const float2 f1 = __bfloat1622float2(b1);
        *reinterpret_cast<float4*>(dst + idx) = make_float4(f0.x, f0.y, f1.x, f1.y);
    } else {
        for (int i = idx; i < elems && i < idx + 4; ++i) dst[i] = __bfloat162float(src[i]);
    }
}

__global__ void k_unpack_vec_fp32(const float* __restrict__ src, float* __restrict__ dst, int elems) {
    const int idx = (blockIdx.x * blockDim.x + threadIdx.x) * 4;
    if (idx + 3 < elems) {
        *reinterpret_cast<float4*>(dst + idx) = *reinterpret_cast<const float4*>(src + idx);
    } else {
        for (int i = idx; i < elems && i < idx + 4; ++i) dst[i] = src[i];
    }
}

__global__ void k_add_vec_bf16(float* __restrict__ dst, const __nv_bfloat16* __restrict__ src, int elems) {
    const int idx = (blockIdx.x * blockDim.x + threadIdx.x) * 4;
    if (idx + 3 < elems) {
        float4 a = *reinterpret_cast<const float4*>(dst + idx);
        const uint2 packed = *reinterpret_cast<const uint2*>(src + idx);
        const __nv_bfloat162 b0 = *reinterpret_cast<const __nv_bfloat162*>(&packed.x);
        const __nv_bfloat162 b1 = *reinterpret_cast<const __nv_bfloat162*>(&packed.y);
        const float2 f0 = __bfloat1622float2(b0);
        const float2 f1 = __bfloat1622float2(b1);
        a.x += f0.x; a.y += f0.y; a.z += f1.x; a.w += f1.y;
        *reinterpret_cast<float4*>(dst + idx) = a;
    } else {
        for (int i = idx; i < elems && i < idx + 4; ++i) dst[i] += __bfloat162float(src[i]);
    }
}

__global__ void k_add_vec_fp32(float* __restrict__ dst, const float* __restrict__ src, int elems) {
    const int idx = (blockIdx.x * blockDim.x + threadIdx.x) * 4;
    if (idx + 3 < elems) {
        float4 a = *reinterpret_cast<const float4*>(dst + idx);
        const float4 b = *reinterpret_cast<const float4*>(src + idx);
        a.x += b.x; a.y += b.y; a.z += b.z; a.w += b.w;
        *reinterpret_cast<float4*>(dst + idx) = a;
    } else {
        for (int i = idx; i < elems && i < idx + 4; ++i) dst[i] += src[i];
    }
}

// Single-block fused kernels for low-latency Pseudo-SLI TP2 (eliminates inter-kernel launch + L2 flush gaps!)
__global__ void k_fused_q8_send(const uint8_t* __restrict__ src, uint8_t* __restrict__ dst,
                                int nbytes, uint32_t* dev_seq, uint32_t* flag_req) {
    const int n16 = nbytes >> 4;
    const uint4* s16 = reinterpret_cast<const uint4*>(src);
    uint4* d16 = reinterpret_cast<uint4*>(dst);
    for (int i = threadIdx.x; i < n16; i += blockDim.x) {
        d16[i] = s16[i];
    }
    for (int b = (n16 << 4) + threadIdx.x; b < nbytes; b += blockDim.x) {
        dst[b] = src[b];
    }
    __syncthreads();
    if (threadIdx.x == 0) {
        const uint32_t next_seq = (*dev_seq) + 1u;
        *dev_seq = next_seq;
        // st.release.sys on SM70+ already enforces system-scope release ordering; avoid redundant __threadfence_system().
        store_release_sys_u32(flag_req, next_seq);
    }
}

__global__ void k_fused_q8_recv(const uint8_t* __restrict__ src, uint8_t* __restrict__ dst,
                                int nbytes, uint32_t* dev_seq, const uint32_t* flag_req, uint32_t* err_flag) {
    if (threadIdx.x == 0) {
        const uint32_t target = (*dev_seq) + 1u;
        *dev_seq = target;
        spin_wait_u32(flag_req, target, err_flag);
    }
    __syncthreads();
    const int n16 = nbytes >> 4;
    const uint4* s16 = reinterpret_cast<const uint4*>(src);
    uint4* d16 = reinterpret_cast<uint4*>(dst);
    for (int i = threadIdx.x; i < n16; i += blockDim.x) {
        d16[i] = s16[i];
    }
    for (int b = (n16 << 4) + threadIdx.x; b < nbytes; b += blockDim.x) {
        dst[b] = src[b];
    }
}

__global__ void k_fused_reduce_send_bf16(const float* __restrict__ src, __nv_bfloat16* __restrict__ dst,
                                         int elems, const uint32_t* dev_seq, uint32_t* flag_done) {
    const int n4 = elems >> 2;
    for (int i = threadIdx.x; i < n4; i += blockDim.x) {
        const float4 v = *reinterpret_cast<const float4*>(src + (i << 2));
        __nv_bfloat162 b0 = __floats2bfloat162_rn(v.x, v.y);
        __nv_bfloat162 b1 = __floats2bfloat162_rn(v.z, v.w);
        uint2 packed;
        packed.x = *reinterpret_cast<const uint32_t*>(&b0);
        packed.y = *reinterpret_cast<const uint32_t*>(&b1);
        *reinterpret_cast<uint2*>(dst + (i << 2)) = packed;
    }
    for (int i = (n4 << 2) + threadIdx.x; i < elems; i += blockDim.x) {
        dst[i] = __float2bfloat16_rn(src[i]);
    }
    __syncthreads();
    if (threadIdx.x == 0) {
        store_release_sys_u32(flag_done, *dev_seq);
    }
}

__global__ void k_fused_reduce_recv_add_bf16(float* __restrict__ dst, const __nv_bfloat16* __restrict__ src,
                                             int elems, const uint32_t* dev_seq, const uint32_t* flag_done,
                                             uint32_t* err_flag) {
    if (threadIdx.x == 0) {
        spin_wait_u32(flag_done, *dev_seq, err_flag);
    }
    __syncthreads();
    const int n4 = elems >> 2;
    for (int i = threadIdx.x; i < n4; i += blockDim.x) {
        float4 a = *reinterpret_cast<const float4*>(dst + (i << 2));
        const uint2 packed = *reinterpret_cast<const uint2*>(src + (i << 2));
        const __nv_bfloat162 b0 = *reinterpret_cast<const __nv_bfloat162*>(&packed.x);
        const __nv_bfloat162 b1 = *reinterpret_cast<const __nv_bfloat162*>(&packed.y);
        const float2 f0 = __bfloat1622float2(b0);
        const float2 f1 = __bfloat1622float2(b1);
        a.x += f0.x; a.y += f0.y; a.z += f1.x; a.w += f1.y;
        *reinterpret_cast<float4*>(dst + (i << 2)) = a;
    }
    for (int i = (n4 << 2) + threadIdx.x; i < elems; i += blockDim.x) {
        dst[i] += __bfloat162float(src[i]);
    }
}

__global__ void k_pack_split_bf16(const float* __restrict__ res,
                                  const float* __restrict__ taps_local,
                                  __nv_bfloat16* __restrict__ dst_res,
                                  __nv_bfloat16* __restrict__ dst_taps,
                                  int res_elems,
                                  int taps_elems) {
    const int idx = (blockIdx.x * blockDim.x + threadIdx.x) * 4;
    if (idx + 3 < res_elems) {
        const float4 v = *reinterpret_cast<const float4*>(res + idx);
        __nv_bfloat162 b0 = __floats2bfloat162_rn(v.x, v.y);
        __nv_bfloat162 b1 = __floats2bfloat162_rn(v.z, v.w);
        uint2 packed;
        packed.x = *reinterpret_cast<const uint32_t*>(&b0);
        packed.y = *reinterpret_cast<const uint32_t*>(&b1);
        *reinterpret_cast<uint2*>(dst_res + idx) = packed;
    } else {
        for (int i = idx; i < res_elems && i < idx + 4; ++i) dst_res[i] = __float2bfloat16_rn(res[i]);
    }
    if (taps_elems > 0 && taps_local != nullptr && dst_taps != nullptr) {
        const int total_threads = gridDim.x * blockDim.x;
        for (int t = (blockIdx.x * blockDim.x + threadIdx.x) * 4; t < taps_elems; t += total_threads * 4) {
            if (t + 3 < taps_elems) {
                const float4 v = *reinterpret_cast<const float4*>(taps_local + t);
                __nv_bfloat162 b0 = __floats2bfloat162_rn(v.x, v.y);
                __nv_bfloat162 b1 = __floats2bfloat162_rn(v.z, v.w);
                uint2 packed;
                packed.x = *reinterpret_cast<const uint32_t*>(&b0);
                packed.y = *reinterpret_cast<const uint32_t*>(&b1);
                *reinterpret_cast<uint2*>(dst_taps + t) = packed;
            } else {
                for (int i = t; i < taps_elems && i < t + 4; ++i) dst_taps[i] = __float2bfloat16_rn(taps_local[i]);
            }
        }
    }
}

__global__ void k_pack_split_fp32(const float* __restrict__ res,
                                  const float* __restrict__ taps_local,
                                  float* __restrict__ dst_res,
                                  float* __restrict__ dst_taps,
                                  int res_elems,
                                  int taps_elems) {
    const int idx = (blockIdx.x * blockDim.x + threadIdx.x) * 4;
    if (idx + 3 < res_elems) {
        *reinterpret_cast<float4*>(dst_res + idx) = *reinterpret_cast<const float4*>(res + idx);
    } else {
        for (int i = idx; i < res_elems && i < idx + 4; ++i) dst_res[i] = res[i];
    }
    if (taps_elems > 0 && taps_local != nullptr && dst_taps != nullptr) {
        const int total_threads = gridDim.x * blockDim.x;
        for (int t = (blockIdx.x * blockDim.x + threadIdx.x) * 4; t < taps_elems; t += total_threads * 4) {
            if (t + 3 < taps_elems) {
                *reinterpret_cast<float4*>(dst_taps + t) = *reinterpret_cast<const float4*>(taps_local + t);
            } else {
                for (int i = t; i < taps_elems && i < t + 4; ++i) dst_taps[i] = taps_local[i];
            }
        }
    }
}

__global__ void k_signal_seq(uint32_t* dev_seq, uint32_t* shared_flag) {
    const uint32_t next_seq = (*dev_seq) + 1u;
    *dev_seq = next_seq;
    store_release_sys_u32(shared_flag, next_seq);
}

__global__ void k_wait_seq(uint32_t* dev_expected, const uint32_t* shared_flag, uint32_t* err_flag) {
    const uint32_t target = (*dev_expected) + 1u;
    *dev_expected = target;
    spin_wait_u32(shared_flag, target, err_flag);
}

__global__ void k_wait_cur_seq(const uint32_t* dev_seq, const uint32_t* shared_flag, uint32_t* err_flag) {
    spin_wait_u32(shared_flag, *dev_seq, err_flag);
}

__global__ void k_signal_cur_seq(const uint32_t* dev_seq, uint32_t* shared_flag) {
    store_release_sys_u32(shared_flag, *dev_seq);
}

__global__ void k_unpack_split_bf16(const __nv_bfloat16* __restrict__ src_res,
                                    const __nv_bfloat16* __restrict__ src_taps,
                                    float* __restrict__ dst_res,
                                    float* __restrict__ dst_taps_strided,
                                    int T, int H, int n_taps) {
    const int res_elems = T * H;
    const int idx = (blockIdx.x * blockDim.x + threadIdx.x) * 4;
    if (idx + 3 < res_elems) {
        const uint2 packed = *reinterpret_cast<const uint2*>(src_res + idx);
        const __nv_bfloat162 b0 = *reinterpret_cast<const __nv_bfloat162*>(&packed.x);
        const __nv_bfloat162 b1 = *reinterpret_cast<const __nv_bfloat162*>(&packed.y);
        const float2 f0 = __bfloat1622float2(b0);
        const float2 f1 = __bfloat1622float2(b1);
        *reinterpret_cast<float4*>(dst_res + idx) = make_float4(f0.x, f0.y, f1.x, f1.y);
    } else {
        for (int i = idx; i < res_elems && i < idx + 4; ++i) dst_res[i] = __bfloat162float(src_res[i]);
    }
    if (n_taps > 0 && src_taps != nullptr && dst_taps_strided != nullptr) {
        const int taps_elems = n_taps * res_elems;
        const int total_threads = gridDim.x * blockDim.x;
        for (int e = (blockIdx.x * blockDim.x + threadIdx.x) * 4; e < taps_elems; e += total_threads * 4) {
            const int ti = e / res_elems;
            const int rem = e - ti * res_elems;
            const int row = rem / H;
            const int col = rem - row * H;
            float* out_row = dst_taps_strided +
                             (static_cast<size_t>(row) * 5u + static_cast<size_t>(ti)) * static_cast<size_t>(H) + col;
            if (col + 3 < H) {
                const uint2 packed = *reinterpret_cast<const uint2*>(src_taps + e);
                const __nv_bfloat162 b0 = *reinterpret_cast<const __nv_bfloat162*>(&packed.x);
                const __nv_bfloat162 b1 = *reinterpret_cast<const __nv_bfloat162*>(&packed.y);
                const float2 f0 = __bfloat1622float2(b0);
                const float2 f1 = __bfloat1622float2(b1);
                *reinterpret_cast<float4*>(out_row) = make_float4(f0.x, f0.y, f1.x, f1.y);
            } else {
                for (int c = 0; c < 4 && col + c < H; ++c) out_row[c] = __bfloat162float(src_taps[e + c]);
            }
        }
    }
}

__global__ void k_unpack_split_fp32(const float* __restrict__ src_res,
                                    const float* __restrict__ src_taps,
                                    float* __restrict__ dst_res,
                                    float* __restrict__ dst_taps_strided,
                                    int T, int H, int n_taps) {
    const int res_elems = T * H;
    const int idx = (blockIdx.x * blockDim.x + threadIdx.x) * 4;
    if (idx + 3 < res_elems) {
        *reinterpret_cast<float4*>(dst_res + idx) = *reinterpret_cast<const float4*>(src_res + idx);
    } else {
        for (int i = idx; i < res_elems && i < idx + 4; ++i) dst_res[i] = src_res[i];
    }
    if (n_taps > 0 && src_taps != nullptr && dst_taps_strided != nullptr) {
        const int taps_elems = n_taps * res_elems;
        const int total_threads = gridDim.x * blockDim.x;
        for (int e = (blockIdx.x * blockDim.x + threadIdx.x) * 4; e < taps_elems; e += total_threads * 4) {
            const int ti = e / res_elems;
            const int rem = e - ti * res_elems;
            const int row = rem / H;
            const int col = rem - row * H;
            float* out_row = dst_taps_strided +
                             (static_cast<size_t>(row) * 5u + static_cast<size_t>(ti)) * static_cast<size_t>(H) + col;
            if (col + 3 < H) {
                *reinterpret_cast<float4*>(out_row) = *reinterpret_cast<const float4*>(src_taps + e);
            } else {
                for (int c = 0; c < 4 && col + c < H; ++c) out_row[c] = src_taps[e + c];
            }
        }
    }
}

} // namespace

PseudoP2PChannel::~PseudoP2PChannel() { release(); }

bool PseudoP2PChannel::init(size_t res_elems, size_t taps_elems, bool bf16_compress) {
    release();
    int can0 = 0, can1 = 0;
    if (cudaDeviceGetAttribute(&can0, cudaDevAttrCanMapHostMemory, 0) != cudaSuccess || !can0 ||
        cudaDeviceGetAttribute(&can1, cudaDevAttrCanMapHostMemory, 1) != cudaSuccess || !can1) {
        (void)cudaGetLastError();
        return false;
    }
    use_bf16 = bf16_compress;
    max_res_elems = res_elems;
    max_taps_elems = taps_elems;
    const size_t elem_sz = use_bf16 ? sizeof(__nv_bfloat16) : sizeof(float);
    const size_t res_bytes = ((res_elems * elem_sz) + 255u) & ~size_t{255u};
    const size_t taps_bytes = ((taps_elems * elem_sz) + 255u) & ~size_t{255u};
    off_res = 512u;
    off_taps = off_res + res_bytes;
    off_tp_x = off_taps + taps_bytes;
    off_tp_y = off_tp_x + res_bytes;
    const size_t total_bytes = off_tp_y + res_bytes + 256u;

    if (cudaHostAlloc(&h_slab, total_bytes, cudaHostAllocMapped | cudaHostAllocPortable) != cudaSuccess ||
        h_slab == nullptr) {
        (void)cudaGetLastError();
        h_slab = nullptr;
        return false;
    }
    std::memset(h_slab, 0, total_bytes);

    for (int d = 0; d < 2; ++d) {
        if (cudaSetDevice(d) != cudaSuccess) { release(); return false; }
        void* dp = nullptr;
        if (cudaHostGetDevicePointer(&dp, h_slab, 0) != cudaSuccess || dp == nullptr) {
            (void)cudaGetLastError();
            release();
            return false;
        }
        d_slab[d] = static_cast<uint8_t*>(dp);
        if (cudaMalloc(&d_tp_seq[d], sizeof(uint32_t)) != cudaSuccess ||
            cudaMemset(d_tp_seq[d], 0, sizeof(uint32_t)) != cudaSuccess) {
            (void)cudaGetLastError();
            release();
            return false;
        }
    }

    if (cudaSetDevice(0) != cudaSuccess ||
        cudaMalloc(&d_seq_dev0, sizeof(uint32_t)) != cudaSuccess ||
        cudaMemset(d_seq_dev0, 0, sizeof(uint32_t)) != cudaSuccess) {
        (void)cudaGetLastError();
        release();
        return false;
    }
    if (cudaSetDevice(1) != cudaSuccess ||
        cudaMalloc(&d_exp_dev1, sizeof(uint32_t)) != cudaSuccess ||
        cudaMemset(d_exp_dev1, 0, sizeof(uint32_t)) != cudaSuccess) {
        (void)cudaGetLastError();
        release();
        return false;
    }
    (void)cudaSetDevice(0);
    active = true;
    return true;
}

void PseudoP2PChannel::release() {
    if (d_seq_dev0) { (void)cudaSetDevice(0); (void)cudaFree(d_seq_dev0); d_seq_dev0 = nullptr; }
    if (d_exp_dev1) { (void)cudaSetDevice(1); (void)cudaFree(d_exp_dev1); d_exp_dev1 = nullptr; }
    for (int d = 0; d < 2; ++d) {
        if (d_tp_seq[d]) { (void)cudaSetDevice(d); (void)cudaFree(d_tp_seq[d]); d_tp_seq[d] = nullptr; }
        d_slab[d] = nullptr;
    }
    if (h_slab) { (void)cudaFreeHost(h_slab); h_slab = nullptr; }
    active = false;
}

void PseudoP2PChannel::enqueue_dev0_send(const float* d_res, const float* d_taps_local,
                                         int T, int H, int n_taps, cudaStream_t stream0) const {
    const int res_elems = T * H;
    const int taps_elems = n_taps * res_elems;
    auto* flag_ready = reinterpret_cast<uint32_t*>(d_slab[0] + off_flag_ready);
    const auto* flag_ack = reinterpret_cast<const uint32_t*>(d_slab[0] + off_flag_ack);
    auto* err_ptr = reinterpret_cast<uint32_t*>(d_slab[0] + off_err);

    k_wait_ack_before_pack<<<1, 1, 0, stream0>>>(flag_ack, d_seq_dev0, err_ptr);
    const int blocks = (((res_elems + 3) / 4) + 255) / 256;
    if (use_bf16) {
        k_pack_split_bf16<<<blocks, 256, 0, stream0>>>(
            d_res, d_taps_local,
            reinterpret_cast<__nv_bfloat16*>(d_slab[0] + off_res),
            reinterpret_cast<__nv_bfloat16*>(d_slab[0] + off_taps),
            res_elems, taps_elems);
    } else {
        k_pack_split_fp32<<<blocks, 256, 0, stream0>>>(
            d_res, d_taps_local,
            reinterpret_cast<float*>(d_slab[0] + off_res),
            reinterpret_cast<float*>(d_slab[0] + off_taps),
            res_elems, taps_elems);
    }
    k_signal_seq<<<1, 1, 0, stream0>>>(d_seq_dev0, flag_ready);
}

void PseudoP2PChannel::enqueue_dev1_recv(float* d_res, float* d_taps_strided,
                                         int T, int H, int n_taps, cudaStream_t stream1) const {
    const int res_elems = T * H;
    const auto* flag_ready = reinterpret_cast<const uint32_t*>(d_slab[1] + off_flag_ready);
    auto* flag_ack = reinterpret_cast<uint32_t*>(d_slab[1] + off_flag_ack);
    auto* err_ptr = reinterpret_cast<uint32_t*>(d_slab[1] + off_err);

    k_wait_seq<<<1, 1, 0, stream1>>>(d_exp_dev1, flag_ready, err_ptr);
    const int blocks = (((res_elems + 3) / 4) + 255) / 256;
    if (use_bf16) {
        k_unpack_split_bf16<<<blocks, 256, 0, stream1>>>(
            reinterpret_cast<const __nv_bfloat16*>(d_slab[1] + off_res),
            reinterpret_cast<const __nv_bfloat16*>(d_slab[1] + off_taps),
            d_res, d_taps_strided, T, H, n_taps);
    } else {
        k_unpack_split_fp32<<<blocks, 256, 0, stream1>>>(
            reinterpret_cast<const float*>(d_slab[1] + off_res),
            reinterpret_cast<const float*>(d_slab[1] + off_taps),
            d_res, d_taps_strided, T, H, n_taps);
    }
    k_signal_cur_seq<<<1, 1, 0, stream1>>>(d_exp_dev1, flag_ack);
}

void PseudoP2PChannel::enqueue_tp_bcast_send(int owner_dev, const float* d_x_norm,
                                             int elems, cudaStream_t stream) const {
    auto* flag_req = reinterpret_cast<uint32_t*>(d_slab[owner_dev] + off_tp_req);
    const int blocks = (((elems + 3) / 4) + 255) / 256;
    if (use_bf16) {
        k_pack_vec_bf16<<<blocks, 256, 0, stream>>>(
            d_x_norm, reinterpret_cast<__nv_bfloat16*>(d_slab[owner_dev] + off_tp_x), elems);
    } else {
        k_pack_vec_fp32<<<blocks, 256, 0, stream>>>(
            d_x_norm, reinterpret_cast<float*>(d_slab[owner_dev] + off_tp_x), elems);
    }
    k_signal_seq<<<1, 1, 0, stream>>>(d_tp_seq[owner_dev], flag_req);
}

void PseudoP2PChannel::enqueue_tp_bcast_recv(int peer_dev, float* d_x_norm,
                                             int elems, cudaStream_t stream) const {
    const auto* flag_req = reinterpret_cast<const uint32_t*>(d_slab[peer_dev] + off_tp_req);
    auto* err_ptr = reinterpret_cast<uint32_t*>(d_slab[peer_dev] + off_err);
    k_wait_seq<<<1, 1, 0, stream>>>(d_tp_seq[peer_dev], flag_req, err_ptr);
    const int blocks = (((elems + 3) / 4) + 255) / 256;
    if (use_bf16) {
        k_unpack_vec_bf16<<<blocks, 256, 0, stream>>>(
            reinterpret_cast<const __nv_bfloat16*>(d_slab[peer_dev] + off_tp_x), d_x_norm, elems);
    } else {
        k_unpack_vec_fp32<<<blocks, 256, 0, stream>>>(
            reinterpret_cast<const float*>(d_slab[peer_dev] + off_tp_x), d_x_norm, elems);
    }
}

void PseudoP2PChannel::enqueue_tp_q8_bcast_send(int owner_dev, const uint8_t* d_q8_1,
                                                int nbytes, cudaStream_t stream) const {
    auto* flag_req = reinterpret_cast<uint32_t*>(d_slab[owner_dev] + off_tp_req);
    k_fused_q8_send<<<1, 1024, 0, stream>>>(
        d_q8_1, d_slab[owner_dev] + off_tp_x, nbytes, d_tp_seq[owner_dev], flag_req);
}

void PseudoP2PChannel::enqueue_tp_q8_bcast_recv(int peer_dev, uint8_t* d_q8_1,
                                                int nbytes, cudaStream_t stream) const {
    const auto* flag_req = reinterpret_cast<const uint32_t*>(d_slab[peer_dev] + off_tp_req);
    auto* err_ptr = reinterpret_cast<uint32_t*>(d_slab[peer_dev] + off_err);
    k_fused_q8_recv<<<1, 1024, 0, stream>>>(
        d_slab[peer_dev] + off_tp_x, d_q8_1, nbytes, d_tp_seq[peer_dev], flag_req, err_ptr);
}

void PseudoP2PChannel::enqueue_tp_reduce_send(int peer_dev, const float* d_branch,
                                              int elems, cudaStream_t stream) const {
    auto* flag_done = reinterpret_cast<uint32_t*>(d_slab[peer_dev] + off_tp_done);
    if (use_bf16 && elems <= 64 * 6656) {
        k_fused_reduce_send_bf16<<<1, 1024, 0, stream>>>(
            d_branch, reinterpret_cast<__nv_bfloat16*>(d_slab[peer_dev] + off_tp_y),
            elems, d_tp_seq[peer_dev], flag_done);
        return;
    }
    const int blocks = (((elems + 3) / 4) + 255) / 256;
    if (use_bf16) {
        k_pack_vec_bf16<<<blocks, 256, 0, stream>>>(
            d_branch, reinterpret_cast<__nv_bfloat16*>(d_slab[peer_dev] + off_tp_y), elems);
    } else {
        k_pack_vec_fp32<<<blocks, 256, 0, stream>>>(
            d_branch, reinterpret_cast<float*>(d_slab[peer_dev] + off_tp_y), elems);
    }
    k_signal_cur_seq<<<1, 1, 0, stream>>>(d_tp_seq[peer_dev], flag_done);
}

void PseudoP2PChannel::enqueue_tp_reduce_recv_add(int owner_dev, float* d_branch,
                                                  int elems, cudaStream_t stream) const {
    const auto* flag_done = reinterpret_cast<const uint32_t*>(d_slab[owner_dev] + off_tp_done);
    auto* err_ptr = reinterpret_cast<uint32_t*>(d_slab[owner_dev] + off_err);
    if (use_bf16 && elems <= 64 * 6656) {
        k_fused_reduce_recv_add_bf16<<<1, 1024, 0, stream>>>(
            d_branch, reinterpret_cast<const __nv_bfloat16*>(d_slab[owner_dev] + off_tp_y),
            elems, d_tp_seq[owner_dev], flag_done, err_ptr);
        return;
    }
    k_wait_cur_seq<<<1, 1, 0, stream>>>(d_tp_seq[owner_dev], flag_done, err_ptr);
    const int blocks = (((elems + 3) / 4) + 255) / 256;
    if (use_bf16) {
        k_add_vec_bf16<<<blocks, 256, 0, stream>>>(
            d_branch, reinterpret_cast<const __nv_bfloat16*>(d_slab[owner_dev] + off_tp_y), elems);
    } else {
        k_add_vec_fp32<<<blocks, 256, 0, stream>>>(
            d_branch, reinterpret_cast<const float*>(d_slab[owner_dev] + off_tp_y), elems);
    }
}

bool PseudoP2PChannel::enqueue_tp_reduce_residual_rmsnorm(
    int owner_dev, float* d_res, const float* d_branch,
    const float* d_post_w, const float* d_next_w,
    float* d_out_norm, void* d_out_q8_1,
    int T, int H, float post_eps, float pre_eps,
    cudaStream_t stream) const {
    if (T <= 0 || H <= 0 || H > 8192 || (H & 31) != 0) return false;
    const auto* flag_done = reinterpret_cast<const uint32_t*>(d_slab[owner_dev] + off_tp_done);
    auto* err_ptr = reinterpret_cast<uint32_t*>(d_slab[owner_dev] + off_err);
    auto* q8_dst = static_cast<Q81BlockRawLocal*>(d_out_q8_1);
    if (T == 1) {
        if (use_bf16) {
            k_fused_tp_reduce_residual_rmsnorm_vec4<true, true><<<1, 1024, 0, stream>>>(
                d_res, d_branch, d_slab[owner_dev] + off_tp_y, d_post_w, d_next_w,
                d_out_norm, q8_dst, H, post_eps, pre_eps, d_tp_seq[owner_dev], flag_done, err_ptr);
        } else {
            k_fused_tp_reduce_residual_rmsnorm_vec4<false, true><<<1, 1024, 0, stream>>>(
                d_res, d_branch, d_slab[owner_dev] + off_tp_y, d_post_w, d_next_w,
                d_out_norm, q8_dst, H, post_eps, pre_eps, d_tp_seq[owner_dev], flag_done, err_ptr);
        }
    } else {
        // Single-thread PCIe wait avoids T-CTA uncached polling contention while peer writes off_tp_y.
        k_wait_cur_seq<<<1, 1, 0, stream>>>(d_tp_seq[owner_dev], flag_done, err_ptr);
        if (use_bf16) {
            k_fused_tp_reduce_residual_rmsnorm_vec4<true, false><<<static_cast<unsigned>(T), 1024, 0, stream>>>(
                d_res, d_branch, d_slab[owner_dev] + off_tp_y, d_post_w, d_next_w,
                d_out_norm, q8_dst, H, post_eps, pre_eps, d_tp_seq[owner_dev], flag_done, err_ptr);
        } else {
            k_fused_tp_reduce_residual_rmsnorm_vec4<false, false><<<static_cast<unsigned>(T), 1024, 0, stream>>>(
                d_res, d_branch, d_slab[owner_dev] + off_tp_y, d_post_w, d_next_w,
                d_out_norm, q8_dst, H, post_eps, pre_eps, d_tp_seq[owner_dev], flag_done, err_ptr);
        }
    }
    return true;
}

} // namespace strata::glimmer::pseudo_p2p
