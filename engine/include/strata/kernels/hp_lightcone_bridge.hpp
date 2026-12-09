// include/strata/kernels/hp_lightcone_bridge.hpp - the host-side bridge between the QSA
// step decode (layer.cpp's qsa_index_step + topk_512_step) and the light-cone v2.3 exact
// sparse selection (hp_lightcone_qsa_decode_v23.hpp, a Lean-v30-proven scheme).
//
// The contract: when STRATA_HP_LIGHTCONE=1 and the shapes are the light-cone's
// (idx_n_head == 4, idx_dim == 128, idx_block == 4), `hp_lightcone_select` fills
// `ids_out` with the same ascending selected-cell ids `topk_512_step` would produce
// (the Lean v30 exact-top-K soundness: zero false negatives), while pruning the
// reads to the light-cone's survivors.  Everything else - the kv_gather, the
// attention - consumes `ids_out` unchanged.  The default path (the gate off, or any
// eligibility miss) is byte-identical to the release.
#pragma once
#include <string>
#include <cuda_runtime.h>

namespace strata::kernels {

struct QsaShapes;

/// The shapes the light-cone kernel family supports today (the Lean v30 model:
/// one 128-dim pooled key per block, four 128-dim query heads, four tokens a block).
bool hp_lightcone_eligible(const QsaShapes& s);

/// Allocate/extend the per-layer light-cone state and (re)build the L1 metadata from
/// `idx_pooled` when the block count grew.  `bias` is the WeightTable's QSA index bias
/// (device, [max_blocks], may be null: a null bias is the current no-bias behaviour) -
/// the state borrows it, and the L1 metadata gains each cluster's max_bias[c] so the
/// published bounds stay sound against the dense formula's biased scores
/// (BIAS_ALIGNMENT_NEXT.md).  `state` starts nullptr and is owned by the caller's
/// session; free it with hp_lightcone_state_free.  Returns false on a CUDA error with
/// `err` filled (the caller falls back to the dense selection).
bool hp_lightcone_state_ensure(void** state, const float* idx_pooled, int64_t max_blocks,
                               const float* bias, float radius_scale, cudaStream_t stream,
                               std::string& err);

/// One decode step: the light-cone seed + directional filter + exact scores + the
/// two-stage top-K, then `cap` ascending selected-cell ids into `ids_out` (the
/// topk_512_step contract).  Returns false on a CUDA error with `err` filled.
bool hp_lightcone_select(void* state, const float* idx_pooled, const float* q_idx,
                         const int32_t* step, int32_t* ids_out, int64_t cap,
                         cudaStream_t stream, std::string& err);

/// Free the device state (idempotent; safe on a null pointer).
void hp_lightcone_state_free(void** state);

}  // namespace strata::kernels
