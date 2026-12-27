// Hakua / Strata Cleanroom C++20 Oracle Reference Header.
//
// Builds on the C11 golden scalar primitives (oracle_c11.h) and adds C++20
// strongly-typed references (std::span, concepts) for:
//   - Absorbed vs Unabsorbed MLA (DeepSeek-V4.1, GLM-5.4)
//   - Looped Transformer (glm-loop gated cycles & inkling2 entropy early-exit guard)
//   - DFlash-2 / MTP lossless greedy verification
//   - Gated DeltaNet (GDN) step recurrence
//   - mHC Sinkhorn-Knopp doubly-stochastic mixing
#pragma once

#include "oracle_c11.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <stdexcept>
#include <vector>

namespace strata::oracle {

inline double sigmoid(double x) noexcept {
    return 1.0 / (1.0 + std::exp(-x));
}

inline double shannon_entropy(std::span<const double> logits) {
    if (logits.empty()) return 0.0;
    double m = -std::numeric_limits<double>::infinity();
    for (double v : logits) m = std::max(m, v);
    double sum = 0.0;
    std::vector<double> p(logits.size());
    for (size_t i = 0; i < logits.size(); ++i) {
        p[i] = std::exp(logits[i] - m);
        sum += p[i];
    }
    double ent = 0.0;
    for (double v : p) {
        const double q = std::max(v / sum, 1e-12);
        ent -= q * std::log(q);
    }
    return ent;
}

// Absorbed MLA scores [H, T]: absorbs W_UK [H, D_nope, R_kv] into q_nope [H, D_nope].
inline std::vector<double> mla_absorbed_scores(
    std::span<const double> q_nope,  // [H * D_nope]
    std::span<const double> q_rope,  // [H * D_rope]
    std::span<const double> c_kv,    // [T * R_kv]
    std::span<const double> k_rope,  // [T * D_rope]
    std::span<const double> w_uk,    // [H * D_nope * R_kv]
    size_t H, size_t T, size_t D_nope, size_t D_rope, size_t R_kv) {
    const double inv_sqrt = 1.0 / std::sqrt(static_cast<double>(D_nope + D_rope));
    std::vector<double> q_abs(H * R_kv, 0.0);
    for (size_t h = 0; h < H; ++h) {
        for (size_t r = 0; r < R_kv; ++r) {
            double acc = 0.0;
            for (size_t d = 0; d < D_nope; ++d) {
                acc += q_nope[h * D_nope + d] * w_uk[(h * D_nope + d) * R_kv + r];
            }
            q_abs[h * R_kv + r] = acc;
        }
    }
    std::vector<double> scores(H * T, 0.0);
    for (size_t h = 0; h < H; ++h) {
        for (size_t t = 0; t < T; ++t) {
            double sn = 0.0, sr = 0.0;
            for (size_t r = 0; r < R_kv; ++r) sn += q_abs[h * R_kv + r] * c_kv[t * R_kv + r];
            for (size_t d = 0; d < D_rope; ++d) sr += q_rope[h * D_rope + d] * k_rope[t * D_rope + d];
            scores[h * T + t] = (sn + sr) * inv_sqrt;
        }
    }
    return scores;
}

// Unabsorbed MLA ground-truth scores [H, T] (expands k_nope = c_kv @ W_UK^T).
inline std::vector<double> mla_unabsorbed_scores(
    std::span<const double> q_nope,
    std::span<const double> q_rope,
    std::span<const double> c_kv,
    std::span<const double> k_rope,
    std::span<const double> w_uk,
    size_t H, size_t T, size_t D_nope, size_t D_rope, size_t R_kv) {
    const double inv_sqrt = 1.0 / std::sqrt(static_cast<double>(D_nope + D_rope));
    std::vector<double> scores(H * T, 0.0);
    std::vector<double> k_nope(D_nope);
    for (size_t h = 0; h < H; ++h) {
        for (size_t t = 0; t < T; ++t) {
            for (size_t d = 0; d < D_nope; ++d) {
                double acc = 0.0;
                for (size_t r = 0; r < R_kv; ++r) {
                    acc += c_kv[t * R_kv + r] * w_uk[(h * D_nope + d) * R_kv + r];
                }
                k_nope[d] = acc;
            }
            double sn = 0.0, sr = 0.0;
            for (size_t d = 0; d < D_nope; ++d) sn += q_nope[h * D_nope + d] * k_nope[d];
            for (size_t d = 0; d < D_rope; ++d) sr += q_rope[h * D_rope + d] * k_rope[t * D_rope + d];
            scores[h * T + t] = (sn + sr) * inv_sqrt;
        }
    }
    return scores;
}

struct DraftVerifyResult {
    size_t num_accepted = 0;
    int32_t bonus_token = -1;
};

// DFlash-2 / MTP lossless greedy verification: target_logits has shape [(K + 1) * V].
inline DraftVerifyResult verify_draft_greedy(
    std::span<const int32_t> draft_tokens,
    std::span<const double> target_logits,
    size_t vocab) {
    const size_t k = draft_tokens.size();
    auto argmax_row = [&](size_t row) -> int32_t {
        size_t best = 0;
        double best_v = target_logits[row * vocab];
        for (size_t v = 1; v < vocab; ++v) {
            if (target_logits[row * vocab + v] > best_v) {
                best_v = target_logits[row * vocab + v];
                best = v;
            }
        }
        return static_cast<int32_t>(best);
    };
    for (size_t i = 0; i < k; ++i) {
        const int32_t t_tok = argmax_row(i);
        if (t_tok != draft_tokens[i]) return {i, t_tok};
    }
    return {k, argmax_row(k)};
}

// Sinkhorn-Knopp doubly stochastic projection for DeepSeek-V4.1 mHC.
inline std::vector<double> sinkhorn_knopp(std::span<const double> log_m, size_t S, int iters = 20) {
    double max_v = -std::numeric_limits<double>::infinity();
    for (double v : log_m) max_v = std::max(max_v, v);
    std::vector<double> m(S * S);
    for (size_t i = 0; i < S * S; ++i) m[i] = std::exp(log_m[i] - max_v);
    for (int it = 0; it < iters; ++it) {
        for (size_t r = 0; r < S; ++r) {
            double s = 0.0;
            for (size_t c = 0; c < S; ++c) s += m[r * S + c];
            for (size_t c = 0; c < S; ++c) m[r * S + c] /= s;
        }
        for (size_t c = 0; c < S; ++c) {
            double s = 0.0;
            for (size_t r = 0; r < S; ++r) s += m[r * S + c];
            for (size_t r = 0; r < S; ++r) m[r * S + c] /= s;
        }
    }
    return m;
}

// Dual Abstention Gate for Total-O(1) Hierarchical KV Tier-D anchor recall.
struct DualAbstentionResult {
    bool abstained = true;
    int32_t matched_index = -1;
    double best_sim = -1.0;
    double margin = 0.0;
};

inline DualAbstentionResult dual_abstention_recall(
    std::span<const double> q,
    std::span<const double> keys,
    std::span<const uint8_t> active,
    size_t d,
    double sim_floor = 0.28,
    double margin_floor = 0.04) {
    const size_t n = active.size();
    double qn2 = 0.0;
    for (double x : q) qn2 += x * x;
    const double qn = std::sqrt(qn2) + 1e-12;
    double b1 = -2.0, b2 = -2.0;
    int32_t bi = -1;
    for (size_t i = 0; i < n; ++i) {
        if (!active[i]) continue;
        double dot = 0.0, kn2 = 0.0;
        for (size_t j = 0; j < d; ++j) {
            dot += q[j] * keys[i * d + j];
            kn2 += keys[i * d + j] * keys[i * d + j];
        }
        const double sim = dot / (qn * (std::sqrt(kn2) + 1e-12));
        if (sim > b1) { b2 = b1; b1 = sim; bi = static_cast<int32_t>(i); }
        else if (sim > b2) { b2 = sim; }
    }
    if (bi < 0) return {};
    const double margin = (b2 > -1.5) ? (b1 - b2) : b1;
    const bool abstained = !(b1 >= sim_floor && margin >= margin_floor);
    return {abstained, abstained ? -1 : bi, b1, margin};
}

} // namespace strata::oracle
