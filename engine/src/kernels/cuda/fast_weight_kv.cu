// src/kernels/cuda/fast_weight_kv.cu
// Cleanroom MIT CUDA 13.5 / HIP kernels for O(1) Fast-Weight Associative KV-Cache.
// Compiled into strata_kernels and linked by all unified & standalone Strata engines.

#include "strata/kernels/fast_weight_kv.cuh"

#include <cmath>

namespace strata::kernels {
namespace {

__device__ __forceinline__ float fwkv_elu_plus_one(float x) {
    return (x > 0.0f) ? (x + 1.0f) : expf(fmaxf(x, -20.0f));
}

// One block per KV head; threads cooperate on phi(k), residual e = v - W*phi(k),
// trust-region norm clip, and rank-1 update W += scale * outer(e, phi(k)).
__global__ void fwkv_delta_update_f32_kernel(
    float* __restrict__ w,
    const float* __restrict__ k,
    const float* __restrict__ v,
    float* __restrict__ surprise_out,
    uint32_t head_dim,
    float eta,
    float trust_radius)
{
    extern __shared__ float smem[];
    float* s_phi = smem;               // [head_dim]
    float* s_err = smem + head_dim;    // [head_dim]
    float* s_red = s_err + head_dim;   // [blockDim.x]

    const uint32_t h = blockIdx.x;
    const uint32_t tid = threadIdx.x;
    const float* kh = k + static_cast<size_t>(h) * head_dim;
    const float* vh = v + static_cast<size_t>(h) * head_dim;
    float* wh = w + static_cast<size_t>(h) * head_dim * head_dim;

    // 1. Compute phi(k) and L2 norm
    float local_norm_sq = 0.0f;
    for (uint32_t i = tid; i < head_dim; i += blockDim.x) {
        const float f = fwkv_elu_plus_one(kh[i]);
        s_phi[i] = f;
        local_norm_sq += f * f;
    }
    s_red[tid] = local_norm_sq;
    __syncthreads();
    for (uint32_t s = blockDim.x >> 1; s > 0; s >>= 1) {
        if (tid < s) s_red[tid] += s_red[tid + s];
        __syncthreads();
    }
    const float inv_phi = rsqrtf(s_red[0] + 1e-12f);
    for (uint32_t i = tid; i < head_dim; i += blockDim.x) {
        s_phi[i] *= inv_phi;
    }
    __syncthreads();

    // 2. Predict W * phi(k) and compute residual e = v - pred
    float local_err_sq = 0.0f;
    float local_v_sq = 0.0f;
    for (uint32_t r = tid; r < head_dim; r += blockDim.x) {
        const float* row = wh + static_cast<size_t>(r) * head_dim;
        float pred = 0.0f;
        for (uint32_t c = 0; c < head_dim; ++c) {
            pred = fmaf(row[c], s_phi[c], pred);
        }
        const float vr = vh[r];
        const float er = vr - pred;
        s_err[r] = er;
        local_err_sq += er * er;
        local_v_sq += vr * vr;
    }

    // Reduce ||e||^2
    s_red[tid] = local_err_sq;
    __syncthreads();
    for (uint32_t s = blockDim.x >> 1; s > 0; s >>= 1) {
        if (tid < s) s_red[tid] += s_red[tid + s];
        __syncthreads();
    }
    const float err_norm = sqrtf(s_red[0]);

    // Reduce ||v||^2
    s_red[tid] = local_v_sq;
    __syncthreads();
    for (uint32_t s = blockDim.x >> 1; s > 0; s >>= 1) {
        if (tid < s) s_red[tid] += s_red[tid + s];
        __syncthreads();
    }
    const float v_norm = sqrtf(s_red[0]);

    if (tid == 0 && surprise_out != nullptr) {
        surprise_out[h] = err_norm / (v_norm + 1e-6f);
    }

    // 3. Trust-region Frobenius norm clip: ||dW||_F = eta * ||e||_2 * ||phi||_2 = eta * ||e||_2
    const float step_norm = eta * err_norm;
    const float scale = (step_norm > trust_radius && step_norm > 1e-8f)
                            ? (eta * (trust_radius / step_norm))
                            : eta;

    // 4. Rank-1 fast-weight update W += scale * outer(e, phi)
    for (uint32_t r = tid; r < head_dim; r += blockDim.x) {
        float* row = wh + static_cast<size_t>(r) * head_dim;
        const float er = scale * s_err[r];
        for (uint32_t c = 0; c < head_dim; ++c) {
            row[c] = fmaf(er, s_phi[c], row[c]);
        }
    }
}

__global__ void fwkv_query_f32_kernel(
    const float* __restrict__ w,
    const float* __restrict__ q,
    float* __restrict__ out,
    uint32_t head_dim)
{
    extern __shared__ float smem[];
    float* s_phi = smem;
    float* s_red = s_phi + head_dim;

    const uint32_t h = blockIdx.x;
    const uint32_t tid = threadIdx.x;
    const float* qh = q + static_cast<size_t>(h) * head_dim;
    const float* wh = w + static_cast<size_t>(h) * head_dim * head_dim;
    float* oh = out + static_cast<size_t>(h) * head_dim;

    float local_norm_sq = 0.0f;
    for (uint32_t i = tid; i < head_dim; i += blockDim.x) {
        const float f = fwkv_elu_plus_one(qh[i]);
        s_phi[i] = f;
        local_norm_sq += f * f;
    }
    s_red[tid] = local_norm_sq;
    __syncthreads();
    for (uint32_t s = blockDim.x >> 1; s > 0; s >>= 1) {
        if (tid < s) s_red[tid] += s_red[tid + s];
        __syncthreads();
    }
    const float inv_phi = rsqrtf(s_red[0] + 1e-12f);
    for (uint32_t i = tid; i < head_dim; i += blockDim.x) {
        s_phi[i] *= inv_phi;
    }
    __syncthreads();

    for (uint32_t r = tid; r < head_dim; r += blockDim.x) {
        const float* row = wh + static_cast<size_t>(r) * head_dim;
        float acc = 0.0f;
        for (uint32_t c = 0; c < head_dim; ++c) {
            acc = fmaf(row[c], s_phi[c], acc);
        }
        oh[r] = acc;
    }
}

}  // namespace

cudaError_t fwkv_delta_update_cuda(
    float* w,
    const float* k,
    const float* v,
    float* surprise_out,
    uint32_t kv_heads,
    uint32_t head_dim,
    float eta,
    float trust_radius,
    cudaStream_t stream)
{
    if (kv_heads == 0 || head_dim == 0) return cudaSuccess;
    constexpr uint32_t kThreads = 128;
    const size_t smem = (static_cast<size_t>(head_dim) * 2u + kThreads) * sizeof(float);
    fwkv_delta_update_f32_kernel<<<kv_heads, kThreads, smem, stream>>>(
        w, k, v, surprise_out, head_dim, eta, trust_radius);
    return cudaGetLastError();
}

cudaError_t fwkv_query_cuda(
    const float* w,
    const float* q,
    float* out,
    uint32_t kv_heads,
    uint32_t head_dim,
    cudaStream_t stream)
{
    if (kv_heads == 0 || head_dim == 0) return cudaSuccess;
    constexpr uint32_t kThreads = 128;
    const size_t smem = (static_cast<size_t>(head_dim) + kThreads) * sizeof(float);
    fwkv_query_f32_kernel<<<kv_heads, kThreads, smem, stream>>>(
        w, q, out, head_dim);
    return cudaGetLastError();
}

}  // namespace strata::kernels
