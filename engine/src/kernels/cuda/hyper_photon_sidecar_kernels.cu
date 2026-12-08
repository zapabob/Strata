// engine/src/kernels/cuda/hyper_photon_sidecar_kernels.cu (v3 Audited)
// In-register 128-dim Randomized FWHT in 1 warp (0 SMEM, 0 __syncthreads, HP-CE-2 alignment-safe!)
#include <cuda_runtime.h>
#include <cstdint>
#include <cmath>

namespace strata::kernels {

__global__ void __launch_bounds__(256) hyper_photon_fwht128_kernel(float* __restrict__ data,
                                                                   const int8_t* __restrict__ signs,
                                                                   int64_t n_vecs) {
    const int warp = threadIdx.x >> 5;
    const int lane = threadIdx.x & 31;
    const int64_t v = (int64_t) blockIdx.x * 8 + warp;
    if (v >= n_vecs) return;
    float* row = data + v * 128;
    const bool a16 = ((reinterpret_cast<uintptr_t>(row) & 15u) == 0u);
    float4 x;
    if (a16) {
        x = *reinterpret_cast<const float4*>(row + lane * 4);
    } else {
        const float* r = row + lane * 4;
        x = make_float4(r[0], r[1], r[2], r[3]);
    }
    if (signs != nullptr) {
        if ((reinterpret_cast<uintptr_t>(signs) & 3u) == 0u) {
            const char4 sg = *reinterpret_cast<const char4*>(signs + lane * 4);
            if (sg.x < 0) x.x = -x.x;
            if (sg.y < 0) x.y = -x.y;
            if (sg.z < 0) x.z = -x.z;
            if (sg.w < 0) x.w = -x.w;
        } else {
            const int8_t* sp = signs + lane * 4;
            if (sp[0] < 0) x.x = -x.x;
            if (sp[1] < 0) x.y = -x.y;
            if (sp[2] < 0) x.z = -x.z;
            if (sp[3] < 0) x.w = -x.w;
        }
    }
    {
        float a = x.x + x.y, b = x.x - x.y, c = x.z + x.w, d = x.z - x.w;
        x.x = a + c; x.y = b + d; x.z = a - c; x.w = b - d;
    }
#pragma unroll
    for (int off = 1; off < 32; off <<= 1) {
        const bool hi = (lane & off) != 0;
        const float ox = __shfl_xor_sync(0xffffffffu, x.x, off);
        const float oy = __shfl_xor_sync(0xffffffffu, x.y, off);
        const float oz = __shfl_xor_sync(0xffffffffu, x.z, off);
        const float ow = __shfl_xor_sync(0xffffffffu, x.w, off);
        x.x = hi ? (ox - x.x) : (x.x + ox);
        x.y = hi ? (oy - x.y) : (x.y + oy);
        x.z = hi ? (oz - x.z) : (x.z + oz);
        x.w = hi ? (ow - x.w) : (x.w + ow);
    }
    constexpr float kInvSqrt128 = 0.08838834764831844f;
    x.x *= kInvSqrt128; x.y *= kInvSqrt128; x.z *= kInvSqrt128; x.w *= kInvSqrt128;
    if (a16) {
        *reinterpret_cast<float4*>(row + lane * 4) = x;
    } else {
        float* r = row + lane * 4;
        r[0] = x.x; r[1] = x.y; r[2] = x.z; r[3] = x.w;
    }
}

bool hyper_photon_fwht128_cuda(float* data, const int8_t* signs, int64_t n_vecs, void* stream) {
    if (data == nullptr || n_vecs <= 0) return false;
    const unsigned grid = (unsigned) ((n_vecs + 7) / 8);
    hyper_photon_fwht128_kernel<<<grid, 256, 0, (cudaStream_t) stream>>>(data, signs, n_vecs);
    return cudaGetLastError() == cudaSuccess;
}

}  // namespace strata::kernels
