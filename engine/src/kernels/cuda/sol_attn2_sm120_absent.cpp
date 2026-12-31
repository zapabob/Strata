// src/kernels/cuda/sol_attn2_sm120_absent.cpp - Stub when compiled without Blackwell SM120a NVFP4 support.
//
// MIT License
// Copyright (c) 2026 Niko1221 and the Strata contributors
#include "strata/kernels/sol_attn2_sm120.hpp"

namespace strata::kernels::sol_attn2 {

bool built() { return false; }
bool available() { return false; }
bool enabled() { return false; }

size_t prepared_kv_bytes(int, int, int) { return 0; }
bool assign_prepared_kv(void*, int, int, int, SolAttn2PreparedKV&) { return false; }
size_t prepared_q_bytes(int, int, int) { return 0; }
bool assign_prepared_q(void*, int, int, int, SolAttn2PreparedQ&) { return false; }

bool prepare_kv_f16(const uint16_t*, const uint16_t*, const SolAttn2Config&, const SolAttn2PreparedKV&, void*) {
    return false;
}
bool quantize_q_f16(const uint16_t*, const SolAttn2Config&, const SolAttn2PreparedQ&, void*) {
    return false;
}
bool forward(const SolAttn2PreparedQ&, const SolAttn2PreparedKV&, const SolAttn2Config&, float*, uint64_t*, void*) {
    return false;
}
bool qsa_prompt_attn_sol2_f16(const float*, const uint16_t*, const uint16_t*, const int32_t*, const int32_t*,
                              int, int, int, int, float*, void*) {
    return false;
}
bool dense_fp16_tc_baseline(const uint16_t*, const uint16_t*, const uint16_t*, const SolAttn2Config&, float*, void*) {
    return false;
}

}  // namespace strata::kernels::sol_attn2
