// src/core/fast_weight_kv.cpp
// Cleanroom MIT implementation of O(1) Fast-Weight Associative KV-Cache with
// Intrinsic-Salience Anchor Retention, Incremental Diff Prefill, and Fail-Closed SPILL.

#include "strata/core/fast_weight_kv.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace strata::core {
namespace {

std::string env_lower(const char* name) {
    const char* raw = std::getenv(name);
    if (raw == nullptr || raw[0] == '\0') return {};
    std::string out(raw);
    for (char& ch : out) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

uint32_t env_u32(const char* name, uint32_t fallback, uint32_t lo, uint32_t hi) {
    const char* raw = std::getenv(name);
    if (raw == nullptr || raw[0] == '\0') return fallback;
    const long long v = std::atoll(raw);
    if (v < static_cast<long long>(lo)) return lo;
    if (v > static_cast<long long>(hi)) return hi;
    return static_cast<uint32_t>(v);
}

float env_f32(const char* name, float fallback, float lo, float hi) {
    const char* raw = std::getenv(name);
    if (raw == nullptr || raw[0] == '\0') return fallback;
    char* end = nullptr;
    const float v = std::strtof(raw, &end);
    if (end == raw || !std::isfinite(v)) return fallback;
    return std::clamp(v, lo, hi);
}

}  // namespace

FastWeightKvConfig fast_weight_kv_from_env() {
    FastWeightKvConfig cfg{};
    const std::string mode = env_lower("STRATA_FAST_WEIGHT_KV");
    if (mode == "1" || mode == "true" || mode == "on" || mode == "auto") {
        cfg.mode = FastWeightKvMode::Auto;
    } else if (mode == "strict" || mode == "2") {
        cfg.mode = FastWeightKvMode::Strict;
    } else {
        cfg.mode = FastWeightKvMode::Off;
    }
    cfg.budget_mib = env_u32("STRATA_FAST_WEIGHT_KV_MIB", cfg.budget_mib, 4u, 4096u);
    cfg.anchor_budget = env_u32("STRATA_FAST_WEIGHT_ANCHORS", cfg.anchor_budget, 32u, 16384u);
    cfg.sink_tokens = env_u32("STRATA_FAST_WEIGHT_SINKS", cfg.sink_tokens, 0u, cfg.anchor_budget / 2u);
    cfg.chunk_tokens = env_u32("STRATA_FAST_WEIGHT_CHUNK", cfg.chunk_tokens, 32u, 4096u);
    cfg.eta_base = env_f32("STRATA_FAST_WEIGHT_ETA", cfg.eta_base, 1e-4f, 1.0f);
    cfg.trust_radius = env_f32("STRATA_FAST_WEIGHT_TRUST", cfg.trust_radius, 0.05f, 16.0f);
    cfg.spill_error_floor = env_f32("STRATA_FAST_WEIGHT_SPILL_ERR", cfg.spill_error_floor, 0.10f, 2.0f);
    const std::string spill = env_lower("STRATA_FAST_WEIGHT_SPILL");
    if (spill == "0" || spill == "false" || spill == "off") {
        cfg.fail_closed_spill = false;
    }
    return cfg;
}

const char* fast_weight_kv_mode_name(FastWeightKvMode mode) {
    switch (mode) {
        case FastWeightKvMode::Auto:   return "auto";
        case FastWeightKvMode::Strict: return "strict";
        case FastWeightKvMode::Off:
        default:                       return "off";
    }
}

const char* fast_weight_kv_decision_name(FastWeightKvDecision decision) {
    switch (decision) {
        case FastWeightKvDecision::ServeO1:    return "serve_o1";
        case FastWeightKvDecision::SpillExact: return "spill_exact";
        case FastWeightKvDecision::Disabled:
        default:                               return "disabled";
    }
}

uint64_t fast_weight_chunk_hash(const int32_t* tokens, size_t count) {
    uint64_t h = 14695981039346656037ull;
    for (size_t i = 0; i < count; ++i) {
        const uint32_t v = static_cast<uint32_t>(tokens[i]);
        h ^= static_cast<uint64_t>(v & 0xffu);         h *= 1099511628211ull;
        h ^= static_cast<uint64_t>((v >> 8) & 0xffu);  h *= 1099511628211ull;
        h ^= static_cast<uint64_t>((v >> 16) & 0xffu); h *= 1099511628211ull;
        h ^= static_cast<uint64_t>((v >> 24) & 0xffu); h *= 1099511628211ull;
    }
    return h;
}

FastWeightKvLayer::FastWeightKvLayer(uint32_t kv_heads, uint32_t head_dim, const FastWeightKvConfig& cfg)
    : kv_heads_(kv_heads), head_dim_(head_dim), cfg_(cfg) {
    reset();
}

void FastWeightKvLayer::reset() {
    const size_t w_elems = static_cast<size_t>(kv_heads_) * head_dim_ * head_dim_;
    w_.assign(w_elems, 0.0f);
    anchors_.clear();
    anchors_.reserve(cfg_.anchor_budget);
    chunk_hashes_.clear();
    residual_accum_ = 0.0;
    stats_ = FastWeightKvStats{};
    stats_.state_bytes = static_cast<uint64_t>(w_elems) * sizeof(float);
    stats_.decision = (cfg_.mode == FastWeightKvMode::Off)
                          ? FastWeightKvDecision::Disabled
                          : FastWeightKvDecision::ServeO1;
}

size_t FastWeightKvLayer::plan_diff_prefix(const std::vector<int32_t>& tokens) {
    if (cfg_.chunk_tokens == 0 || tokens.empty() || chunk_hashes_.empty()) {
        return 0;
    }
    const size_t full_chunks = tokens.size() / cfg_.chunk_tokens;
    const size_t check = std::min(full_chunks, chunk_hashes_.size());
    size_t matched = 0;
    for (; matched < check; ++matched) {
        const uint64_t h = fast_weight_chunk_hash(
            tokens.data() + matched * cfg_.chunk_tokens, cfg_.chunk_tokens);
        if (h != chunk_hashes_[matched]) break;
    }
    stats_.chunks_reused += matched;
    return matched * cfg_.chunk_tokens;
}

void FastWeightKvLayer::commit_chunk_hashes(const std::vector<int32_t>& tokens, size_t start_offset) {
    if (cfg_.chunk_tokens == 0) return;
    const size_t full_chunks = tokens.size() / cfg_.chunk_tokens;
    const size_t start_chunk = start_offset / cfg_.chunk_tokens;
    chunk_hashes_.resize(full_chunks);
    for (size_t c = start_chunk; c < full_chunks; ++c) {
        chunk_hashes_[c] = fast_weight_chunk_hash(
            tokens.data() + c * cfg_.chunk_tokens, cfg_.chunk_tokens);
    }
    if (full_chunks > start_chunk) {
        stats_.chunks_recomputed += (full_chunks - start_chunk);
    }
}

void FastWeightKvLayer::feature_map(const float* x, float* phi, uint32_t d) {
    double norm_sq = 0.0;
    for (uint32_t i = 0; i < d; ++i) {
        const float v = x[i];
        const float f = (v > 0.0f) ? (v + 1.0f) : std::exp(std::max(v, -20.0f));
        phi[i] = f;
        norm_sq += static_cast<double>(f) * static_cast<double>(f);
    }
    const float inv = static_cast<float>(1.0 / (std::sqrt(norm_sq) + 1e-6));
    for (uint32_t i = 0; i < d; ++i) phi[i] *= inv;
}

void FastWeightKvLayer::update_capacity_decision(float surprise) {
    if (cfg_.mode == FastWeightKvMode::Off) {
        stats_.decision = FastWeightKvDecision::Disabled;
        return;
    }
    const uint64_t anchor_bytes = static_cast<uint64_t>(anchors_.size()) *
                                  static_cast<uint64_t>(kv_heads_) * head_dim_ * 2ull * sizeof(float);
    stats_.state_bytes = static_cast<uint64_t>(w_.size()) * sizeof(float) + anchor_bytes;
    const uint64_t budget_bytes = static_cast<uint64_t>(cfg_.budget_mib) << 20;
    const double bits_ratio = budget_bytes > 0
                                  ? static_cast<double>(stats_.state_bytes) / static_cast<double>(budget_bytes)
                                  : 1.0;

    if (cfg_.fail_closed_spill) {
        const bool over_budget = bits_ratio >= static_cast<double>(cfg_.spill_bits_ratio);
        const bool over_error = (stats_.anchors_evicted > 0) &&
                                (surprise > cfg_.spill_error_floor) &&
                                (stats_.mean_residual > cfg_.spill_error_floor * 0.85f);
        if (over_budget || over_error) {
            stats_.decision = FastWeightKvDecision::SpillExact;
            stats_.spill_events++;
            return;
        }
    }
    stats_.decision = FastWeightKvDecision::ServeO1;
}

FastWeightKvDecision FastWeightKvLayer::ingest_token(uint32_t position, const float* k, const float* v) {
    if (cfg_.mode == FastWeightKvMode::Off || kv_heads_ == 0 || head_dim_ == 0) {
        return FastWeightKvDecision::Disabled;
    }
    std::vector<float> phi(head_dim_, 0.0f);
    std::vector<float> err(head_dim_, 0.0f);
    double total_err_sq = 0.0;
    double total_v_sq = 0.0;

    // Habituation scaling: dampen learning rate if a very similar anchor already exists
    uint32_t matched_hits = 0;
    for (auto& a : anchors_) {
        if (a.position == position) {
            a.hits++;
            matched_hits = a.hits;
            break;
        }
    }
    const float eta = cfg_.eta_base / (1.0f + cfg_.habituation_gamma * static_cast<float>(matched_hits));

    for (uint32_t h = 0; h < kv_heads_; ++h) {
        const float* kh = k + static_cast<size_t>(h) * head_dim_;
        const float* vh = v + static_cast<size_t>(h) * head_dim_;
        float* wh = w_.data() + static_cast<size_t>(h) * head_dim_ * head_dim_;

        feature_map(kh, phi.data(), head_dim_);

        double head_err_sq = 0.0;
        for (uint32_t r = 0; r < head_dim_; ++r) {
            const float* row = wh + static_cast<size_t>(r) * head_dim_;
            double pred = 0.0;
            for (uint32_t c = 0; c < head_dim_; ++c) {
                pred += static_cast<double>(row[c]) * static_cast<double>(phi[c]);
            }
            const float e = vh[r] - static_cast<float>(pred);
            err[r] = e;
            head_err_sq += static_cast<double>(e) * static_cast<double>(e);
            total_v_sq += static_cast<double>(vh[r]) * static_cast<double>(vh[r]);
        }
        total_err_sq += head_err_sq;

        // Trust-region Frobenius clip: ||eta * outer(err, phi)||_F = eta * ||err||_2 * ||phi||_2
        // Since ||phi||_2 == 1, ||dW||_F == eta * ||err||_2.
        const float err_norm = static_cast<float>(std::sqrt(head_err_sq));
        const float step_norm = eta * err_norm;
        const float scale = (step_norm > cfg_.trust_radius && step_norm > 1e-8f)
                                ? (eta * (cfg_.trust_radius / step_norm))
                                : eta;

        for (uint32_t r = 0; r < head_dim_; ++r) {
            float* row = wh + static_cast<size_t>(r) * head_dim_;
            const float er = scale * err[r];
            for (uint32_t c = 0; c < head_dim_; ++c) {
                row[c] += er * phi[c];
            }
        }
    }

    const float surprise = static_cast<float>(std::sqrt(total_err_sq) / (std::sqrt(total_v_sq) + 1e-6));
    stats_.tokens_ingested++;
    stats_.last_surprise = surprise;
    residual_accum_ += static_cast<double>(surprise);
    stats_.mean_residual = static_cast<float>(residual_accum_ / static_cast<double>(stats_.tokens_ingested));

    // Intrinsic-salience anchor admission (attention-sink prefix + high-surprise tokens)
    const size_t kv_len = static_cast<size_t>(kv_heads_) * head_dim_;
    const bool is_sink = position < cfg_.sink_tokens;
    const float salience = is_sink ? std::numeric_limits<float>::max() : surprise;

    if (anchors_.size() < cfg_.anchor_budget) {
        FastWeightAnchor a;
        a.position = position;
        a.salience = salience;
        a.hits = 1;
        a.key.assign(k, k + kv_len);
        a.value.assign(v, v + kv_len);
        anchors_.push_back(std::move(a));
        stats_.anchors_stored = anchors_.size();
    } else if (cfg_.anchor_budget > cfg_.sink_tokens) {
        size_t victim = anchors_.size();
        float min_sal = salience;
        for (size_t i = 0; i < anchors_.size(); ++i) {
            if (anchors_[i].position < cfg_.sink_tokens) continue;
            if (anchors_[i].salience < min_sal) {
                min_sal = anchors_[i].salience;
                victim = i;
            }
        }
        if (victim < anchors_.size()) {
            anchors_[victim].position = position;
            anchors_[victim].salience = salience;
            anchors_[victim].hits = 1;
            anchors_[victim].key.assign(k, k + kv_len);
            anchors_[victim].value.assign(v, v + kv_len);
            stats_.anchors_evicted++;
        }
    }

    update_capacity_decision(surprise);
    return stats_.decision;
}

void FastWeightKvLayer::query(const float* q, float* out) const {
    const size_t kv_len = static_cast<size_t>(kv_heads_) * head_dim_;
    std::memset(out, 0, kv_len * sizeof(float));
    if (kv_heads_ == 0 || head_dim_ == 0) return;

    std::vector<float> phi(head_dim_, 0.0f);
    std::vector<float> fw_out(head_dim_, 0.0f);
    const float inv_sqrt_d = 1.0f / std::sqrt(static_cast<float>(head_dim_));

    for (uint32_t h = 0; h < kv_heads_; ++h) {
        const float* qh = q + static_cast<size_t>(h) * head_dim_;
        const float* wh = w_.data() + static_cast<size_t>(h) * head_dim_ * head_dim_;
        float* oh = out + static_cast<size_t>(h) * head_dim_;

        // 1. O(1) Fast-Weight associative readout: W * phi(q)
        feature_map(qh, phi.data(), head_dim_);
        for (uint32_t r = 0; r < head_dim_; ++r) {
            const float* row = wh + static_cast<size_t>(r) * head_dim_;
            double acc = 0.0;
            for (uint32_t c = 0; c < head_dim_; ++c) {
                acc += static_cast<double>(row[c]) * static_cast<double>(phi[c]);
            }
            fw_out[r] = static_cast<float>(acc);
        }

        // 2. Exact attention over retained salience anchors (if any)
        if (anchors_.empty()) {
            std::memcpy(oh, fw_out.data(), head_dim_ * sizeof(float));
            continue;
        }

        std::vector<float> logits(anchors_.size(), 0.0f);
        float max_l = -1e30f;
        for (size_t a = 0; a < anchors_.size(); ++a) {
            const float* ka = anchors_[a].key.data() + static_cast<size_t>(h) * head_dim_;
            double dot = 0.0;
            for (uint32_t c = 0; c < head_dim_; ++c) {
                dot += static_cast<double>(qh[c]) * static_cast<double>(ka[c]);
            }
            const float s = static_cast<float>(dot) * inv_sqrt_d;
            logits[a] = s;
            if (s > max_l) max_l = s;
        }

        double denom = 0.0;
        for (size_t a = 0; a < anchors_.size(); ++a) {
            logits[a] = std::exp(std::max(logits[a] - max_l, -40.0f));
            denom += static_cast<double>(logits[a]);
        }
        const float inv_denom = static_cast<float>(1.0 / (denom + 1e-8));

        // Blend exact anchor attention with O(1) fast-weight residual
        for (uint32_t r = 0; r < head_dim_; ++r) {
            double attn_v = 0.0;
            for (size_t a = 0; a < anchors_.size(); ++a) {
                const float* va = anchors_[a].value.data() + static_cast<size_t>(h) * head_dim_;
                attn_v += static_cast<double>(logits[a] * inv_denom) * static_cast<double>(va[r]);
            }
            oh[r] = 0.7f * static_cast<float>(attn_v) + 0.3f * fw_out[r];
        }
    }
}

}  // namespace strata::core
