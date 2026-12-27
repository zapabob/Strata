/* Hakua / Strata Cleanroom C11 Golden Scalar Oracle Reference.
 *
 * Pure ISO C11 (zero C++, zero external dependencies). Matches the four-layer
 * orthogonal oracle contract in engine/src/universal_gguf/ORACLE_LAYERS.md:
 *   - Layer 1: GSQ-RCO (Walsh-Hadamard RCO + 4-bit grouped quant/dequant + fused vec_dot)
 *   - Layer 2: RMSNorm & residual contract
 *   - Layer 3: FlashAttention-4 online-softmax tiled attention, QSA top-k, DSA Lightning Indexer
 *   - CHiPS:   Rank-1 directional orthogonalization (abliteration invariant)
 */
#ifndef STRATA_ORACLE_C11_H
#define STRATA_ORACLE_C11_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Normalized Walsh-Hadamard orthogonal transform along a row of length n (multiple of block_size). */
int strata_oracle_rco_hadamard_f64(const double* in, double* out, size_t n, size_t block_size);

/* GSQ4_XS cleanroom 16-level symmetric non-linear codebook (values in [-1, 1]). */
extern const double STRATA_ORACLE_GSQ4_GRID[16];

/* Quantize row [n] into group_size blocks (optional RCO block rotation if rco_block > 0). */
int strata_oracle_gsq4_quantize_f64(
    const double* w, size_t n, size_t group_size, size_t rco_block,
    float* out_scales, uint8_t* out_codes);

/* Dequantize GSQ4_XS row back to FP64 (with inverse RCO if rco_block > 0). */
int strata_oracle_gsq4_dequantize_f64(
    const float* scales, const uint8_t* codes, size_t n, size_t group_size, size_t rco_block,
    double* out_w);

/* Fused RCO-domain dot product: rotates activation x once by H and dots in quantized domain. */
double strata_oracle_gsq4_vec_dot_fused_f64(
    const float* scales, const uint8_t* codes, const double* x,
    size_t n, size_t group_size, size_t rco_block);

/* RMSNorm in FP64. */
void strata_oracle_rmsnorm_f64(const double* x, const double* w, double* out, size_t n, double eps);

/* QSA top-k selection matching engine/include/strata/kernels/qsa_indexer.cuh:
 *   - NaN/non-finite guarded to -inf
 *   - ties prefer earlier index
 *   - output sorted in ascending chronological order
 */
size_t strata_oracle_qsa_topk_i32(
    const double* scores, size_t count, size_t budget, bool guard, int32_t* out_indices);

/* DSA Lightning Indexer: I_s = sum_{j=0}^{h_idx-1} w_idx[j] * max(0, dot(q_idx[j], k_idx[s])). */
void strata_oracle_dsa_lightning_f64(
    const double* q_idx, const double* k_idx, const double* w_idx,
    size_t h_idx, size_t t_len, size_t d_idx, double* out_scores);

/* FlashAttention-4 online-softmax tiled forward (single head: q [tq, d], k [tk, d], v [tk, dv]). */
void strata_oracle_fa4_tiled_f64(
    const double* q, const double* k, const double* v, double* out,
    size_t tq, size_t tk, size_t d, size_t dv,
    size_t block_q, size_t block_kv,
    bool causal, size_t sliding_window, double softcap);

/* Exact un-tiled FP64 attention ground truth (single head). */
void strata_oracle_attn_exact_f64(
    const double* q, const double* k, const double* v, double* out,
    size_t tq, size_t tk, size_t d, size_t dv,
    bool causal, size_t sliding_window, double softcap);

/* CHiPS rank-1 directional orthogonalization (axis=1: W' = W - (W r) r^T / ||r||^2). */
int strata_oracle_chips_orth_f64(
    const double* w, const double* r, double* out_w, size_t rows, size_t cols);

/* FP64 Cody-Waite modular RoPE (eliminates FP32 phase collapse at 500M horizons). */
void strata_oracle_cody_waite_rope_f64(
    const double* in_v, double* out_v, size_t d, int64_t pos, double theta, int sign);

/* Phase-aligned prototype attention with +log(m_r) denominator mass correction. */
void strata_oracle_mass_corrected_attn_f64(
    const double* q0, const double* k0, const double* v, const double* masses,
    double* out, size_t n_slots, size_t d);

/* Julietta orthogonal 2x2 Cayley transform step. */
void strata_oracle_cayley_rotate_f64(double* x0, double* x1, double t);

#ifdef __cplusplus
}
#endif

#endif /* STRATA_ORACLE_C11_H */
