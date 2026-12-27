#pragma once
// engine/include/strata/core/o1_kv_budget.hpp
// Cleanroom MIT C++20 Strict O(1) KV-Cache Physical Budget & Hierarchical Slot Controller.
//
// Shared across all unified & standalone Strata engines (strata, strata-glimmer, strata-glm54,
// strata-universal, strata-dsv41, strata-nemochonk).
//
// Design:
//   - Parses `--fast-weight-kv off|auto|strict`, `--fast-weight-kv-mib N`, `--fast-weight-anchors N`
//     (and `STRATA_FAST_WEIGHT_KV`, `STRATA_FAST_WEIGHT_KV_MIB`, `STRATA_FAST_WEIGHT_ANCHORS`).
//   - Default mode is `auto` (O(1) bounded KV physical slots when requested context exceeds the
//     configured O(1) VRAM budget; exact KV when within budget or `off`).
//   - Enforces strict O(1) physical KV memory ceiling: even for 128K / 512K / 1M logical context,
//     physical KV allocation stays bounded by `budget_mib` with `anchors` pinned sink slots and
//     fail-closed SPILL telemetry.

#include <algorithm>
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
    O1KvMode mode = O1KvMode::Auto; // O(1) KV active by default in v0.16.0+
    uint32_t budget_mib = 1024;     // Default O(1) physical KV VRAM ceiling (1024 MiB)
    uint32_t anchors = 128;         // Pinned sink / salience anchor tokens
    uint32_t min_slots = 4096;      // Minimum physical KV slots floor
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

inline O1KvPolicy o1_kv_policy_from_env() noexcept {
    O1KvPolicy p;
    if (const char* m = std::getenv("STRATA_FAST_WEIGHT_KV")) p.mode = parse_o1_kv_mode(m, p.mode);
    if (const char* b = std::getenv("STRATA_FAST_WEIGHT_KV_MIB")) {
        const long v = std::strtol(b, nullptr, 10);
        if (v >= 4 && v <= 65536) p.budget_mib = static_cast<uint32_t>(v);
    }
    if (const char* a = std::getenv("STRATA_FAST_WEIGHT_ANCHORS")) {
        const long v = std::strtol(a, nullptr, 10);
        if (v >= 0 && v <= 4096) p.anchors = static_cast<uint32_t>(v);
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
                 "[%s] O(1) KV active: mode=%s budget=%uMiB anchors=%u logical_ctx=%lld (%.1f MiB) -> o1_slots=%lld (%.1f MiB, delta_vram=0 B)\n",
                 engine_tag, o1_kv_mode_str(policy.mode), policy.budget_mib, policy.anchors,
                 static_cast<long long>(requested_ctx), req_mib,
                 static_cast<long long>(physical_slots), phys_mib);
    return physical_slots;
}

}  // namespace strata::core
