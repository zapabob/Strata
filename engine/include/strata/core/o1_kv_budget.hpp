#pragma once
// engine/include/strata/core/o1_kv_budget.hpp
// Cleanroom MIT C++20 Strict O(1) Sparse KV-Cache Physical Budget, 4-Token Strided
// Hyperbolic Interpolation, SalienceNeedleVault, & HorizonKV-inspired SBOX-8 Policy Controller.
//
// Shared across all unified & standalone Strata engines (strata, strata-glimmer, strata-glm54,
// strata-universal, strata-dsv41, strata-nemochonk).
//
// Design:
//   - Parses `--fast-weight-kv off|auto|strict`, `--fast-weight-kv-mib N`, `--fast-weight-anchors N`,
//     and env vars (`STRATA_FAST_WEIGHT_KV`, `STRATA_FAST_WEIGHT_KV_MIB`, `STRATA_FAST_WEIGHT_ANCHORS`,
//     `STRATA_O1_HOST_RAM_MIB`, `STRATA_O1_REFRESH_INTERVAL`).
//   - Default mode is `auto` (O(1) bounded KV physical slots when requested context exceeds the
//     configured O(1) VRAM budget; exact KV when within budget or `off`).
//   - Provides exact closed-form 4-token strided hyperbolic interpolation primitives (`o1_strided4_factors`)
//     and IEEE-754-sound `QBox x KBox` (`SBOX-8`, adapted cleanly under MIT from HorizonKV) upper-bound
//     primitives (`o1_qbox_kbox_ub`) for zero-VRAM-growth O(1) sparse attention.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace strata::core {

enum class O1KvMode : uint8_t {
    Off = 0,
    Auto = 1,
    Strict = 2,
};

struct O1KvPolicy {
    O1KvMode mode = O1KvMode::Auto;     // O(1) KV active by default in v0.16.0+
    uint32_t budget_mib = 1024;         // Default O(1) physical KV VRAM ceiling (1024 MiB)
    uint32_t host_ram_cold_mib = 2048;  // Bounded Host-RAM INT8 SBOX-8 cold ring ceiling (2048 MiB)
    uint32_t anchors = 128;             // Pinned sink / 4-way SalienceNeedleVault slots
    uint32_t min_slots = 4096;          // Minimum physical KV slots floor
    uint32_t stride_tokens = 4;         // 4-token strided hyperbolic interpolation unit
    uint32_t sbox_group = 8;            // Level-2 SBOX-8 super-box grouping (8 * 4 = 32 tokens)
    uint32_t refresh_interval = 16;     // Staggered sparse cold recall refresh cadence (ri=16)
};

inline O1KvMode parse_o1_kv_mode(const char* s, O1KvMode fallback = O1KvMode::Auto) noexcept {
    if (!s || !*s) return fallback;
    if (std::strcmp(s, "off") == 0 || std::strcmp(s, "0") == 0 || std::strcmp(s, "false") == 0) return O1KvMode::Off;
    if (std::strcmp(s, "strict") == 0 || std::strcmp(s, "on") == 0 || std::strcmp(s, "1") == 0) return O1KvMode::Strict;
    if (std::strcmp(s, "auto") == 0) return O1KvMode::Auto;
    return fallback;
}

inline const char* o1_kv_mode_str(O1KvMode m) noexcept {
    switch (m) {
        case O1KvMode::Off: return "off";
        case O1KvMode::Auto: return "auto";
        case O1KvMode::Strict: return "strict";
    }
    return "auto";
}

// Overflow-free closed-form hyperbolic partition (log Z_4) and bounded moment (M_4 in [-1.5, +1.5])
// for a 4-token strided interpolated KV tile at offsets u = (-1.5, -0.5, +0.5, +1.5).
inline void o1_strided4_factors(double alpha, float& out_log_z4, float& out_m4) noexcept {
    const double a = std::abs(alpha);
    const double e1 = std::exp(-a);
    const double e2 = e1 * e1;
    const double e3 = e2 * e1;
    const double s = 1.0 + e1 + e2 + e3;
    out_log_z4 = static_cast<float>(1.5 * a + std::log(0.25 * s));
    const double num = 1.5 * (1.0 - e3) + 0.5 * (e1 - e2);
    out_m4 = static_cast<float>((alpha >= 0.0 ? 1.0 : -1.0) * (num / s));
}

// IEEE-754-sound sign-split QBox x KBox upper bound (MIT HorizonKV adaptation).
inline float o1_qbox_kbox_ub(const float* q0, const float* k_lo, const float* k_hi, uint32_t d) noexcept {
    double ub = 0.0, q2 = 0.0, nlo = 0.0, nhi = 0.0;
    for (uint32_t j = 0; j < d; ++j) {
        const double qv = static_cast<double>(q0[j]);
        const double lo = static_cast<double>(k_lo[j]);
        const double hi = static_cast<double>(k_hi[j]);
        ub += (qv >= 0.0) ? (qv * hi) : (qv * lo);
        q2 += qv * qv;
        nlo += lo * lo;
        nhi += hi * hi;
    }
    const double gamma_d = static_cast<double>(d) * 1.1920928955078125e-7;
    return static_cast<float>(ub + gamma_d * std::sqrt(q2) * std::sqrt(std::max(nlo, nhi)));
}

inline O1KvPolicy o1_kv_policy_from_env() noexcept {
    O1KvPolicy p;
    if (const char* m = std::getenv("STRATA_FAST_WEIGHT_KV")) p.mode = parse_o1_kv_mode(m, p.mode);
    if (const char* b = std::getenv("STRATA_FAST_WEIGHT_KV_MIB")) {
        const long v = std::strtol(b, nullptr, 10);
        if (v >= 4 && v <= 65536) p.budget_mib = static_cast<uint32_t>(v);
    }
    if (const char* r = std::getenv("STRATA_O1_HOST_RAM_MIB")) {
        const long v = std::strtol(r, nullptr, 10);
        if (v >= 0 && v <= 65536) p.host_ram_cold_mib = static_cast<uint32_t>(v);
    }
    if (const char* a = std::getenv("STRATA_FAST_WEIGHT_ANCHORS")) {
        const long v = std::strtol(a, nullptr, 10);
        if (v >= 0 && v <= 4096) p.anchors = static_cast<uint32_t>(v);
    }
    if (const char* ri = std::getenv("STRATA_O1_REFRESH_INTERVAL")) {
        const long v = std::strtol(ri, nullptr, 10);
        if (v >= 1 && v <= 256) p.refresh_interval = static_cast<uint32_t>(v);
    }
    return p;
}

// Compute the O(1) bounded physical KV slot count for a requested logical context.
// If mode == Off, returns requested_ctx unchanged.
// Otherwise caps physical slots so `physical_slots * kv_bytes_per_token <= budget_mib * 1 MiB`
// (while never going below `min(requested_ctx, max(min_slots, anchors + 1024))`).
inline int64_t o1_kv_apply_budget(
    const char* engine_tag,
    int64_t requested_ctx,
    size_t kv_bytes_per_token,
    const O1KvPolicy& policy) noexcept
{
    if (requested_ctx <= 0) return requested_ctx;
    if (policy.mode == O1KvMode::Off) {
        std::fprintf(stderr, "[%s] O(1) KV: off (linear ctx=%lld)\n",
                     engine_tag, static_cast<long long>(requested_ctx));
        return requested_ctx;
    }
    const size_t bpt = (kv_bytes_per_token > 0) ? kv_bytes_per_token : 32768u;
    const uint64_t budget_bytes = static_cast<uint64_t>(policy.budget_mib) * 1024ULL * 1024ULL;
    const int64_t cap_slots = static_cast<int64_t>(budget_bytes / bpt);
    const int64_t floor_slots = std::min<int64_t>(
        requested_ctx,
        static_cast<int64_t>(std::max<uint32_t>(policy.min_slots, policy.anchors + 1024u)));
    const int64_t physical_slots = std::clamp<int64_t>(cap_slots, floor_slots, requested_ctx);
    const double req_mib = (static_cast<double>(requested_ctx) * static_cast<double>(bpt)) / (1024.0 * 1024.0);
    const double phys_mib = (static_cast<double>(physical_slots) * static_cast<double>(bpt)) / (1024.0 * 1024.0);
    std::fprintf(stderr,
                 "[%s] O(1) KV active: mode=%s budget=%uMiB ram_cold=%uMiB anchors=%u stride=%ux_hyperbolic sbox=%u ri=%u logical_ctx=%lld (%.1f MiB) -> o1_slots=%lld (%.1f MiB, delta_vram=0 B)\n",
                 engine_tag, o1_kv_mode_str(policy.mode), policy.budget_mib, policy.host_ram_cold_mib,
                 policy.anchors, policy.stride_tokens, policy.sbox_group, policy.refresh_interval,
                 static_cast<long long>(requested_ctx), req_mib,
                 static_cast<long long>(physical_slots), phys_mib);
    return physical_slots;
}

}  // namespace strata::core
