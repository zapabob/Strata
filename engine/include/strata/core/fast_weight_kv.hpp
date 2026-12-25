#pragma once
// include/strata/core/fast_weight_kv.hpp
// Cleanroom MIT implementation of O(1) Fast-Weight Associative KV-Cache with
// Intrinsic-Salience Anchor Retention, Incremental Diff Prefill, and Fail-Closed SPILL.
//
// Shared across all Strata engine families (flash_next, q4_lite, glimmer, dsv41,
// glm54, nemochonk, inkling2, ling32, hy4, ergo, universal) via strata_core.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace strata::core {

enum class FastWeightKvMode : uint8_t {
    Off = 0,
    Auto = 1,
    Strict = 2,
};

enum class FastWeightKvDecision : uint8_t {
    Disabled = 0,
    ServeO1 = 1,
    SpillExact = 2,
};

struct FastWeightKvConfig {
    FastWeightKvMode mode = FastWeightKvMode::Off;
    uint32_t budget_mib = 32;         // Target O(1) state memory budget (MiB)
    uint32_t anchor_budget = 512;     // Max deterministic salience-anchor slots
    uint32_t sink_tokens = 16;        // Protected prefix attention-sink tokens
    uint32_t chunk_tokens = 256;      // Chunk granularity for incremental diff prefill
    float eta_base = 0.08f;           // Base online Delta-Rule learning rate
    float habituation_gamma = 0.25f;  // Habituation decay on repeated keys
    float trust_radius = 1.0f;        // Trust-region Frobenius norm clip per update
    float spill_error_floor = 0.65f;  // Fail-closed normalized residual threshold
    float spill_bits_ratio = 0.92f;   // Fail-closed Shannon budget utilization cap
    bool fail_closed_spill = true;    // Escalate to exact O(L) KV on overflow
};

struct FastWeightKvStats {
    uint64_t tokens_ingested = 0;
    uint64_t chunks_reused = 0;
    uint64_t chunks_recomputed = 0;
    uint64_t anchors_stored = 0;
    uint64_t anchors_evicted = 0;
    uint64_t spill_events = 0;
    uint64_t state_bytes = 0;
    float last_surprise = 0.0f;
    float mean_residual = 0.0f;
    FastWeightKvDecision decision = FastWeightKvDecision::Disabled;
};

struct FastWeightAnchor {
    uint32_t position = 0;
    float salience = 0.0f;
    uint32_t hits = 0;
    std::vector<float> key;
    std::vector<float> value;
};

/// Parse shared Fast-Weight KV settings from process environment:
///   STRATA_FAST_WEIGHT_KV=off|auto|strict|0|1
///   STRATA_FAST_WEIGHT_KV_MIB=<uint>
///   STRATA_FAST_WEIGHT_ANCHORS=<uint>
///   STRATA_FAST_WEIGHT_SPILL=0|1
///   STRATA_FAST_WEIGHT_ETA=<float>
///   STRATA_FAST_WEIGHT_TRUST=<float>
FastWeightKvConfig fast_weight_kv_from_env();

/// Human-readable mode tag ("off", "auto", "strict").
const char* fast_weight_kv_mode_name(FastWeightKvMode mode);

/// Human-readable decision tag ("disabled", "serve_o1", "spill_exact").
const char* fast_weight_kv_decision_name(FastWeightKvDecision decision);

/// Deterministic 64-bit FNV-1a hash of a token chunk for O(delta L) incremental diff prefill.
uint64_t fast_weight_chunk_hash(const int32_t* tokens, size_t count);

/// Cleanroom O(1) Fast-Weight + Intrinsic-Salience Anchor KV layer with fail-closed SPILL.
///
/// Mathematical formulation:
///   1. Feature map: phi(k) = (elu(k) + 1) / (||elu(k) + 1||_2 + eps)
///   2. Prediction:  v_hat = W * phi(k)
///   3. Surprise:    e = v - v_hat, s = ||e||_2 / (||v||_2 + eps)
///   4. Habituation: eta_t = eta_base / (1 + gamma * hit_count)
///   5. Trust-region Delta-Rule update:
///      dW = eta_t * outer(e, phi(k))
///      if ||dW||_F > trust_radius: dW *= trust_radius / ||dW||_F
///      W <- W + dW
///   6. Intrinsic-salience anchor admission (zero-regex, language/code agnostic):
///      Always keep prefix sink_tokens; admit tokens with high surprise s into the
///      bounded anchor ring (evicting lowest-salience non-sink anchor when full).
///   7. Fail-closed SPILL:
///      If anchor overflow + residual error exceeds spill_error_floor, or estimated
///      stored entropy exceeds spill_bits_ratio * budget_bits, return SpillExact.
class FastWeightKvLayer {
public:
    FastWeightKvLayer() = default;
    FastWeightKvLayer(uint32_t kv_heads, uint32_t head_dim, const FastWeightKvConfig& cfg);

    void reset();

    /// Compute common prefix chunk count for incremental diff prefill.
    /// Returns the token offset from which prefill must resume.
    size_t plan_diff_prefix(const std::vector<int32_t>& tokens);

    /// Commit chunk hashes after prefilling tokens[start_offset .. tokens.size()).
    void commit_chunk_hashes(const std::vector<int32_t>& tokens, size_t start_offset);

    /// Ingest a single token's K/V vectors (layout: [kv_heads * head_dim]) at `position`.
    /// Updates the O(1) fast-weight matrix, salience anchor ring, and fail-closed decision.
    FastWeightKvDecision ingest_token(uint32_t position, const float* k, const float* v);

    /// Read out fused value vector [kv_heads * head_dim] for query q [kv_heads * head_dim],
    /// combining the O(1) fast-weight associative state with exact attention over retained anchors.
    void query(const float* q, float* out) const;

    /// Current fail-closed routing decision.
    FastWeightKvDecision decision() const { return stats_.decision; }

    const FastWeightKvConfig& config() const { return cfg_; }
    const FastWeightKvStats& stats() const { return stats_; }
    uint32_t kv_heads() const { return kv_heads_; }
    uint32_t head_dim() const { return head_dim_; }
    const std::vector<float>& weights() const { return w_; }
    const std::vector<FastWeightAnchor>& anchors() const { return anchors_; }

private:
    uint32_t kv_heads_ = 0;
    uint32_t head_dim_ = 0;
    FastWeightKvConfig cfg_{};
    FastWeightKvStats stats_{};
    std::vector<float> w_;  // [kv_heads, head_dim, head_dim]
    std::vector<FastWeightAnchor> anchors_;
    std::vector<uint64_t> chunk_hashes_;
    double residual_accum_ = 0.0;

    static void feature_map(const float* x, float* phi, uint32_t d);
    void update_capacity_decision(float surprise);
};

}  // namespace strata::core
