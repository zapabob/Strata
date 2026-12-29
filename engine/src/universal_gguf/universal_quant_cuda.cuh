// engine/src/universal_gguf/universal_quant_cuda.cuh
// Pure-native CUDA 13.5 (sm_86;sm_120, C++20) universal quantization & neural-net kernel API.
// Low-level APIs consume the stored basis. Model-specific transforms remain the caller's responsibility.
#pragma once

#include <cstdint>
#include <cuda_fp16.h>
#include <cuda_runtime.h>

namespace strata::universal::cuda {

// Caller owns the device buffers and stream. A true result means the layout
// was accepted. Check launch and stream completion separately. Non-whole
// blocks, empty buffers and unsupported types return false without a launch.
bool dequant_f32(int qtype, const void* src, float* dst, int64_t n_elems, cudaStream_t stream);
bool dequant_f16(int qtype, const void* src, __half* dst, int64_t n_elems, cudaStream_t stream);

// Fused warp-per-row quantized GEMV: y[r] = dot(W[r, :], x[:]) (+ bias[r] if non-null)
// Each row must consist of a whole number of blocks of the selected type.
bool gemv_f32(int qtype, const void* W_raw, const float* x, float* y,
              int64_t rows, int64_t cols, const float* bias, cudaStream_t stream);

// Validate the byte count of the exact matrix slice before enqueueing a kernel.
bool gemv_checked_f32(int qtype, const void* raw, size_t raw_bytes, const float* x, float* y,
                      int64_t rows, int64_t cols, const float* bias, cudaStream_t stream);

// Sliced batched GEMV for per-head 3-D weights (one launch instead of n_slices):
//   y[s * y_stride + r] = dot(W_bytes[s * slice_bytes + r*row : +row], x[s * x_stride : +cols])
// for every slice s < n_slices. Unsupported layouts return false for the
// caller to dispatch a per-slice gemv_f32 instead.
bool gemv_sliced_f32(int qtype, const void* W_raw, int64_t slice_bytes,
                     const float* x, int64_t x_stride, float* y, int64_t y_stride,
                     int64_t rows, int64_t cols, int64_t n_slices, cudaStream_t stream);

// Neural network primitives on GPU (FP32 exact).
void rmsnorm_f32(const float* x, const float* w, float* y, int64_t n, float eps, int add_one, cudaStream_t stream, int batch = 1);
void rmsnorm_heads_f32(float* x, const float* w, int n_heads, int head_dim, float eps, int add_one, cudaStream_t stream);
void layernorm_f32(const float* x, const float* w, const float* b, float* y, int64_t n, float eps, cudaStream_t stream);
void silu_mul_f32(const float* gate, const float* up, float* out, int64_t n, cudaStream_t stream);
void gelu_mul_f32(const float* gate, const float* up, float* out, int64_t n, cudaStream_t stream);
void gelu_plain_f32(const float* x, float* out, int64_t n, cudaStream_t stream);
void add_residual_f32(float* y, const float* x, float scale, int64_t n, cudaStream_t stream);
void scale_f32(float* x, float scale, int64_t n, cudaStream_t stream);
void softcap_f32(float* x, float cap, int64_t n, cudaStream_t stream);
void sigmoid_mul_f32(float* y, const float* gate, int64_t n, cudaStream_t stream);

void rope_f32(float* vec, int n_heads, int head_dim, int rope_dim,
              int pos, float freq_base, float freq_scale, int neox,
              const float* freq_factors,
              float yarn_attn_factor, float yarn_beta_fast,
              float yarn_beta_slow, int yarn_orig_ctx, cudaStream_t stream, int batch = 1,
              const int* device_pos = nullptr);

// Store new K and V into FP16 KV cache at position `pos` (layout: [n_kv_head, max_ctx, head_dim]).
void kv_store_f16(const float* k_in, const float* v_in,
                  __half* k_cache, __half* v_cache,
                  int n_kv_head, int head_dim_k, int head_dim_v,
                  int max_ctx, int pos, cudaStream_t stream);

// GQA single-token decode attention over FP16 KV cache.
// Supports dense causal, sliding window (`win_start`), attention logit softcap, AND QSA sparse
// selected cell list (`sel_indices` != nullptr with `n_sel` entries).
void gqa_attn_decode_f32(const float* q, const __half* k_cache, const __half* v_cache,
                         float* out, float* scratch_scores,
                         int n_head, int n_kv_head, int head_dim_k, int head_dim_v,
                         int max_ctx, int start_pos, int end_pos,
                         float attn_scale, float logit_softcap,
                         const int32_t* sel_indices, int n_sel, cudaStream_t stream);

// Exact Mamba-2 (SSD) single-token recurrent step on GPU:
// conv1d + SiLU -> split x/B/C -> softplus(dt+bias) -> S = dA*S + dt*B*x -> y = S*C + D*x -> gated group RMSNorm.
void mamba2_step_ex_f32(const float* zxbcdt,
                        float* xbc_scratch,      // [d_inner + 2*n_groups*d_state]
                        float* conv_state,       // [d_conv - 1, conv_dim]
                        const float* conv_w,     // [conv_dim, d_conv] (row-major per channel)
                        const float* conv_b,     // [conv_dim] or nullptr
                        const float* ssm_a,      // [n_heads]
                        const float* ssm_d,      // [n_heads] or nullptr
                        const float* dt_bias,    // [n_heads] or nullptr
                        const float* ssm_norm_w, // [d_inner] or nullptr
                        float* ssm_state,        // [n_heads, head_dim, d_state]
                        float* y_out,            // [d_inner]
                        int d_inner, int d_state, int d_conv,
                        int n_heads, int head_dim, int n_groups,
                        float norm_eps, cudaStream_t stream);

}  // namespace strata::universal::cuda
