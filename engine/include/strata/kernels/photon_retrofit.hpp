#pragma once
// engine/include/strata/kernels/photon_retrofit.hpp
// PHOTON v3 Retrofit & IDF-Centered Pyramid Routing primitives for Strata.
// Synthesizes:
//   - kiyo2010/Fujitsu-Kozuchi-PHOTON-Rebuilt-Ver (Shino Engine):
//       Low-rank chunker/converter, multi-head split attention pooling, salience-weighted
//       chunk summarization, fine-skip gating, and bounded context support.
//   - kmizu/photon-plugin v0.4:
//       Distance-tiered pyramid compression ([Sink | Far L3 | Mid L2 | Recent Raw]) and
//       RoPE-free mean-centered (IDF-style) Value routing for Needle-in-a-Haystack accuracy.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <vector>

namespace strata::kernels {

struct PhotonBoundedContextBudget {
    int sink_tokens = 4;            // Always-raw BOS / system sink tokens (kmizu/photon-plugin)
    int local_window_tokens = 64;   // Always-raw recent sliding window
    int retrieval_tokens = 64;      // Restored high-salience Needle blocks (Shino Engine)
    int tool_context_tokens = 768;  // Bounded tool/agent context slot
    int active_turn_tokens = 512;   // Active user turn raw window
};

/// Low-rank PHOTON Retrofit Level (frozen base weights + lightweight FP32 sidecar adapters).
struct PhotonRetrofitLevel {
    int width = 0;
    int chunk = 4;
    int prefix = 2;
    int rank = 32;
    int pool_heads = 4;
    bool split_pooling = true;

    std::vector<float> chunk_down;      // [rank, chunk * width]
    std::vector<float> chunk_up;        // [width, rank]
    std::vector<float> converter_down;  // [rank, width]
    std::vector<float> converter_up;    // [prefix * width, rank]
    std::vector<float> converter_gate;  // [prefix * width]
    std::vector<float> converter_bias;  // [prefix * width]
    std::vector<float> pool_query;      // [pool_heads * width]
    std::vector<float> salience;        // [width] optional salience vector

    static std::vector<float> matvec(const std::vector<float>& mat, const std::vector<float>& x) {
        if (mat.empty() || x.empty()) return {};
        const size_t cols = x.size();
        if (cols == 0 || x.size() < cols) return {};
    const size_t rows = mat.size() / cols;
        std::vector<float> out(rows, 0.0f);
        for (size_t r = 0; r < rows; ++r) {
            const float* row = mat.data() + r * cols;
            float acc = 0.0f;
            for (size_t c = 0; c < cols; ++c) acc += row[c] * x[c];
            out[r] = acc;
        }
        return out;
    }

    static float rms(const std::vector<float>& v) {
        if (v.empty()) return 1.0f;
        float s = 0.0f;
        for (float x : v) s += x * x;
        return v.empty() ? 0.0f : std::sqrt(s / (float) v.size());
    }

    /// Compress `chunk` child latents into 1 parent latent via low-rank delta + multi-head split pooling.
    std::vector<float> compress(const std::vector<std::vector<float>>& children) const {
        const int n = (int) children.size();
        std::vector<float> result(width, 0.0f);
        if (n <= 0 || width <= 0) return result;

        if (!chunk_down.empty() && !chunk_up.empty() && n == chunk) {
            std::vector<float> concat;
            concat.reserve((size_t) chunk * width);
            for (const auto& ch : children) concat.insert(concat.end(), ch.begin(), ch.end());
            auto delta = matvec(chunk_up, matvec(chunk_down, concat));
            if ((int) delta.size() == width) result = std::move(delta);
        }

        if (!pool_query.empty() && pool_heads > 0 && (int) pool_query.size() == pool_heads * width) {
            const float scale = 1.0f / std::sqrt((float) width);
            std::vector<float> weights(n, 0.0f), scores(n, 0.0f);
            for (int h = 0; h < pool_heads; ++h) {
                const float* qh = pool_query.data() + (size_t) h * width;
                float mx = -1e30f;
                for (int c = 0; c < n; ++c) {
                    float s = 0.0f;
                    for (int d = 0; d < width; ++d) s += children[c][d] * qh[d];
                    if (!salience.empty()) {
                        float sal = 0.0f;
                        for (int d = 0; d < width; ++d) sal += children[c][d] * salience[d];
                        s += sal;
                    }
                    scores[c] = s * scale;
                    if (scores[c] > mx) mx = scores[c];
                }
                float denom = 0.0f;
                for (int c = 0; c < n; ++c) { scores[c] = std::exp(scores[c] - mx); denom += scores[c]; }
                const float inv = (denom > 1e-12f) ? (1.0f / denom) : (1.0f / (float) n);
                if (split_pooling && (width % pool_heads == 0)) {
                    if (pool_heads <= 0 || n <= 0) return {};
    const int sw = width / pool_heads;
                    for (int c = 0; c < n; ++c) {
                        const float w = scores[c] * inv;
                        for (int d = h * sw; d < (h + 1) * sw; ++d) result[d] += w * children[c][d];
                    }
                } else {
                    for (int c = 0; c < n; ++c) weights[c] += (scores[c] * inv) / (float) pool_heads;
                }
            }
            if (!(split_pooling && (width % pool_heads == 0))) {
                for (int c = 0; c < n; ++c)
                    for (int d = 0; d < width; ++d) result[d] += weights[c] * children[c][d];
            }
            return result;
        }

        // Fallback: uniform mean + low-rank delta
        const float inv_n = 1.0f / (float) n;
        for (int c = 0; c < n; ++c)
            for (int d = 0; d < width; ++d) result[d] += children[c][d] * inv_n;
        return result;
    }

    /// Expand 1 parent latent into `prefix` conditioning vectors via gated low-rank Context Converter.
    std::vector<std::vector<float>> condition(const std::vector<float>& parent, float target_rms = 1.0f) const {
        std::vector<std::vector<float>> out(prefix, std::vector<float>(width, 0.0f));
        if ((int) parent.size() != width || prefix <= 0) return out;
        const float inv_rms = 1.0f / std::max(rms(parent), 1e-6f);
        std::vector<float> p_norm(width);
        for (int d = 0; d < width; ++d) p_norm[d] = parent[d] * inv_rms;

        std::vector<float> delta;
        if (!converter_down.empty() && !converter_up.empty())
            delta = matvec(converter_up, matvec(converter_down, p_norm));

        for (int s = 0; s < prefix; ++s) {
            for (int d = 0; d < width; ++d) {
                const size_t k = (size_t) s * width + d;
                const float g = (k < converter_gate.size()) ? converter_gate[k] : 1.0f;
                const float b = (k < converter_bias.size()) ? converter_bias[k] : 0.0f;
                const float dl = (k < delta.size()) ? delta[k] : 0.0f;
                out[s][d] = target_rms * (p_norm[d] * g + dl + b);
            }
        }
        return out;
    }
};

/// RoPE-Free Mean-Centered (IDF-style) Value Router (kmizu/photon-plugin v0.4).
/// Subtracts the per-head, per-query mean similarity across all compressed L2 blocks so
/// ubiquitous high-frequency background directions cancel out and Needle blocks stand out.
inline std::vector<int> photon_idf_value_route(const float* v_blocks, int n_blocks,
                                               const float* v_query, int n_query,
                                               int n_heads, int head_dim, int top_k) {
    if (n_blocks <= 0 || n_query <= 0 || n_heads <= 0 || head_dim <= 0 || top_k <= 0) return {};
    auto norm_vec = [](const float* src, float* dst, int d) {
        float s = 0.0f;
        for (int i = 0; i < d; ++i) s += src[i] * src[i];
        const float inv = (s > 1e-12f) ? (1.0f / std::sqrt(s)) : 0.0f;
        for (int i = 0; i < d; ++i) dst[i] = src[i] * inv;
    };

    std::vector<float> vb_n((size_t) n_heads * n_blocks * head_dim);
    std::vector<float> vq_n((size_t) n_heads * n_query * head_dim);
    for (int h = 0; h < n_heads; ++h) {
        for (int b = 0; b < n_blocks; ++b) {
            const size_t off = ((size_t) h * n_blocks + b) * head_dim;
            norm_vec(v_blocks + off, vb_n.data() + off, head_dim);
        }
        for (int q = 0; q < n_query; ++q) {
            const size_t off = ((size_t) h * n_query + q) * head_dim;
            norm_vec(v_query + off, vq_n.data() + off, head_dim);
        }
    }

    std::vector<float> block_scores(n_blocks, 0.0f);
    std::vector<float> sim((size_t) n_blocks * n_query, 0.0f);
    for (int h = 0; h < n_heads; ++h) {
        for (int q = 0; q < n_query; ++q) {
            const float* qv = vq_n.data() + ((size_t) h * n_query + q) * head_dim;
            float mean_s = 0.0f;
            for (int b = 0; b < n_blocks; ++b) {
                const float* bv = vb_n.data() + ((size_t) h * n_blocks + b) * head_dim;
                float dot = 0.0f;
                for (int d = 0; d < head_dim; ++d) dot += bv[d] * qv[d];
                sim[(size_t) b * n_query + q] = dot;
                mean_s += dot;
            }
            mean_s /= (float) n_blocks;
            for (int b = 0; b < n_blocks; ++b) sim[(size_t) b * n_query + q] -= mean_s;
        }
        for (int b = 0; b < n_blocks; ++b) {
            float mx = -1e30f;
            for (int q = 0; q < n_query; ++q) {
                const float v = sim[(size_t) b * n_query + q];
                if (v > mx) mx = v;
            }
            block_scores[b] += mx / (float) n_heads;
        }
    }

    std::vector<int> idx(n_blocks);
    std::iota(idx.begin(), idx.end(), 0);
    const int keep = std::min(top_k, n_blocks);
    std::partial_sort(idx.begin(), idx.begin() + keep, idx.end(),
                      [&](int a, int b) {
                          return block_scores[a] != block_scores[b] ? (block_scores[a] > block_scores[b]) : (a < b);
                      });
    idx.resize(keep);
    return idx;
}

}  // namespace strata::kernels
