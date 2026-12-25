#pragma once
// include/strata/kernels/fast_weight_kv.cuh
// Cleanroom MIT CUDA 13.5 / HIP kernels for O(1) Fast-Weight Associative KV-Cache
// (Trust-Region Delta-Rule update + intrinsic surprise norm + fast-weight readout).

#include <cuda_runtime.h>
#include <cstdint>

namespace strata::kernels {

/// Launch trust-region Delta-Rule fast-weight update on GPU:
///   w: [kv_heads, head_dim, head_dim] (float32, updated in-place)
///   k: [kv_heads, head_dim] (float32)
///   v: [kv_heads, head_dim] (float32)
///   surprise_out: [kv_heads] (float32, normalized residual ||v - W*phi(k)||_2 / (||v||_2 + eps))
cudaError_t fwkv_delta_update_cuda(
    float* w,
    const float* k,
    const float* v,
    float* surprise_out,
    uint32_t kv_heads,
    uint32_t head_dim,
    float eta,
    float trust_radius,
    cudaStream_t stream = nullptr);

/// Launch O(1) Fast-Weight associative readout on GPU:
///   w: [kv_heads, head_dim, head_dim] (float32)
///   q: [kv_heads, head_dim] (float32)
///   out: [kv_heads, head_dim] (float32)
cudaError_t fwkv_query_cuda(
    const float* w,
    const float* q,
    float* out,
    uint32_t kv_heads,
    uint32_t head_dim,
    cudaStream_t stream = nullptr);

}  // namespace strata::kernels
