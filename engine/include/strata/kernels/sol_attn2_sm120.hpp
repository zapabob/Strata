// include/strata/kernels/sol_attn2_sm120.hpp - Clean-room MIT Blackwell (sm_120a / sm_121a) Sol-Attn2 operator.
//
// MIT License
// Copyright (c) 2026 Niko1221 and the Strata contributors
//
// Implements the two core mechanisms of Sol-Attn2 (arXiv:2612.45446v1, Li et al., Dec 2026) for Strata's
// Blackwell SM120/SM121 attention pipeline:
//   1. Approximation as Smoothing (Sec. 4.1):
//      Each Bk=64 key block is centered by its NVFP4 quantized centroid K_tilde_j = psi(Mean(K_j)), and the
//      per-key residual dK_j = K_j - K_tilde_j is quantized to NVFP4 (E2M1 + 16-elem UE4M3 micro-scales).
//      Phase 1 computes fast pooled-query routing moments s_hat_ij = Q_bar_i * K_tilde_j^T (Eq. 2, 1/64 cost),
//      and Phase 2 reuses on-chip token-to-block scores S_tilde_ij = psi(Q_i) * K_tilde_j^T for (a) block
//      routing, (b) unselected-block centroid approximation (+ log(Bk) with V_tilde_j), and (c) per-block
//      key-smoothing offset restoration on selected blocks with zero extra HBM I/O and cp.async double-buffering.
//   2. Sol-Exp Direct NVFP4 Softmax (Sec. 4.2):
//      Eliminates SFU exp2f calls and FP16 staging by mapping group-shifted scores linearly to E2M1 codes
//      with (alpha, c0) = (1.5, 6.95), folding the per-block smoothing offset S_tilde_ij into each 16-key
//      group's affine intercept and UE4M3 inter-group scale, and bit-packing directly via E4M3 FP8 subnormals
//      (cvt.rn.satfinite.e4m3x2.f32 on u_n / 512) for native SM120 mxf4nvf4 Tensor Core P*V MMA.
//
// Opt-in via STRATA_SOL_ATTN2=1 (default OFF; existing Strata attention paths stay unchanged).
#pragma once

#include <cstddef>
#include <cstdint>

namespace strata::kernels::sol_attn2 {

inline constexpr int kBlockQ = 64;   // query tile rows (4 warps x 16 rows)
inline constexpr int kBlockK = 64;   // key/value block length (matches mxf4nvf4 K=64)
inline constexpr int kGroupK = 16;   // NVFP4 micro-scale group size

struct SolAttn2Config {
    int H = 16;                  // number of query heads
    int H_kv = 2;                // number of KV heads (GQA: H % H_kv == 0)
    int L_q = 0;                 // query sequence length
    int L_kv = 0;                // key/value sequence length
    int D = 128;                 // head dimension (128 or 256)
    int q_pos_offset = 0;        // absolute position of query index 0 (for chunked causal prefill)
    float scale = 0.0f;          // attention scale (default 1/sqrt(D) if <= 0)
    float beta = 0.5f;           // routing threshold tau_i = mu_i + beta * sigma_i
    bool causal = true;          // causal masking for autoregressive LLM prefill
    bool use_approx = true;      // unselected-block centroid approximation (Eq. 1, 6)
    bool use_key_smoothing = true; // quantized-centroid key centering & offset folding (Eq. 4, 5, 10)
    bool use_sol_exp = true;     // SFU-free Sol-Exp FP8-subnormal NVFP4 softmax (Eq. 7-11)
    bool force_dense = false;    // select all valid blocks (0% sparsity mode)
    bool out_token_major = false; // false: [H, L_q, D], true: [L_q, H, D] (Strata QSA layout)
    float sol_exp_alpha = 1.5f;  // Eq. 8 slope
    float sol_exp_c0 = 6.95f;    // Eq. 8 intercept
};

// Device buffers for NVFP4-prepared K/V blocks (allocated by caller using prepared_kv_bytes()).
struct SolAttn2PreparedKV {
    int H_kv = 0;
    int L_kv = 0;
    int D = 0;
    int n_blocks = 0;            // ceil(L_kv / kBlockK)

    // Quantized key centroids K_tilde_j: [H_kv, n_blocks, D/2] E2M1 + [H_kv, n_blocks, D/16] UE4M3 + [H_kv, n_blocks] float g
    uint8_t* k_cent_qs = nullptr;
    uint8_t* k_cent_sc = nullptr;
    float* k_cent_g = nullptr;
    // Dequantized FP16 key centroids K_tilde_j for ultra-fast Phase-1 Q_bar_i * K_tilde_j^T routing (Eq. 2)
    uint16_t* k_cent_f16 = nullptr;

    // Residual keys dK_j = K_j - K_tilde_j: [H_kv, n_blocks, kBlockK, D/2] E2M1 + [H_kv, n_blocks, kBlockK, D/16] UE4M3 + [H_kv, n_blocks, kBlockK] float g
    uint8_t* dk_qs = nullptr;
    uint8_t* dk_sc = nullptr;
    float* dk_g = nullptr;

    // Value centroids V_tilde_j (FP32 for high-accuracy unselected approximation): [H_kv, n_blocks, D]
    float* v_cent = nullptr;

    // Transposed NVFP4 values V_j^T for P*V MMA (K-axis = kBlockK=64 keys per block, N-axis = D):
    uint8_t* v_qs = nullptr;
    uint8_t* v_sc = nullptr;
    float* v_g = nullptr;

    // Actual token count in each block (kBlockK except possibly the tail block)
    int32_t* blk_len = nullptr;
};

// Device buffers for NVFP4-prepared Q rows + pooled block queries Q_bar_i.
struct SolAttn2PreparedQ {
    int H = 0;
    int L_q = 0;
    int D = 0;
    int n_q_blocks = 0;          // ceil(L_q / kBlockQ)
    uint8_t* q_qs = nullptr;     // [H, L_q, D/2] E2M1
    uint8_t* q_sc = nullptr;     // [H, L_q, D/16] UE4M3
    float* q_g = nullptr;        // [H, L_q] float row global scale
    uint16_t* q_blk_mean = nullptr; // [H, n_q_blocks, D] FP16 pooled query Q_bar_i (Eq. 2)
};

/// True if compiled with SM120a/SM121a NVFP4 Tensor Core support.
bool built();

/// True if the active CUDA device is Blackwell SM120/SM121 and the kernels are runnable.
bool available();

/// True if the user opted in via STRATA_SOL_ATTN2=1 and available() is true.
bool enabled();

/// Required device workspace bytes for SolAttn2PreparedKV (all sub-buffers 256-byte aligned).
size_t prepared_kv_bytes(int H_kv, int L_kv, int D);

/// Carve SolAttn2PreparedKV pointers from a device buffer of size >= prepared_kv_bytes().
bool assign_prepared_kv(void* base, int H_kv, int L_kv, int D, SolAttn2PreparedKV& out);

/// Required device workspace bytes for SolAttn2PreparedQ (all sub-buffers 256-byte aligned).
size_t prepared_q_bytes(int H, int L_q, int D);

/// Carve SolAttn2PreparedQ pointers from a device buffer of size >= prepared_q_bytes().
bool assign_prepared_q(void* base, int H, int L_q, int D, SolAttn2PreparedQ& out);

/// Prepare KV cache blocks from contiguous FP16 [H_kv, L_kv, D].
bool prepare_kv_f16(const uint16_t* k_f16, const uint16_t* v_f16, const SolAttn2Config& cfg,
                    const SolAttn2PreparedKV& out, void* stream);

/// Quantize contiguous FP16 queries Q [H, L_q, D] to NVFP4 + compute Q_bar_i.
bool quantize_q_f16(const uint16_t* q_f16, const SolAttn2Config& cfg,
                    const SolAttn2PreparedQ& out, void* stream);

/// Run single-pass Sol-Attn2 forward: writes FP32 output O ([H, L_q, D] or [L_q, H, D] if out_token_major).
bool forward(const SolAttn2PreparedQ& q, const SolAttn2PreparedKV& kv, const SolAttn2Config& cfg,
             float* out_f32, uint64_t* d_stats, void* stream);

/// Opt-in hook for Strata's QSA prompt attention (qsa_prompt_attn_batch) on FP16 paged KV caches.
/// Inputs:
///   q_f32_tm:   [n_q, H, 256] FP32 token-major queries
///   k_pool/v_pool: FP16 paged KV [page][H_kv][page_size][256]
///   page_table: int32 [ceil(L_kv / page_size)]
///   steps:      int32 [n_q, 4] (kStepPos=0, kStepNKv=1)
///   attn_f32_tm: [n_q, H, 256] FP32 token-major output
/// Uses cached per-device workspace (zero cudaMalloc on steady-state calls).
/// Returns false if preconditions are not met so caller falls back to existing kernel.
bool qsa_prompt_attn_sol2_f16(const float* q_f32_tm, const uint16_t* k_pool, const uint16_t* v_pool,
                              const int32_t* page_table, const int32_t* steps,
                              int H, int H_kv, int page_size, int n_q, float* attn_f32_tm, void* stream);

/// Dense FP16 Tensor Core (m16n8k16) FlashAttention baseline on [H, L, D] for ABBA benchmarking.
bool dense_fp16_tc_baseline(const uint16_t* q_f16, const uint16_t* k_f16, const uint16_t* v_f16,
                            const SolAttn2Config& cfg, float* out_f32, void* stream);

}  // namespace strata::kernels::sol_attn2
