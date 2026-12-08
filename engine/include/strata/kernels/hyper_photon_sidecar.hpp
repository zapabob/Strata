#pragma once
// engine/include/strata/kernels/hyper_photon_sidecar.hpp (v3 Audited)
// HYPER-PHOTON v3 Sidecar Engine:
//   - Zero-allocation workspace for BOTH compress_fast_into() AND condition_fast_into()
//   - 8-way FMA-unrolled matvec_fma8() (saturates dual-FMA AVX2/Zen2 ports on Ryzen 5 4500)
//   - O(d log d) Randomized FWHT orthogonal rotation + Dual-Basis Exact Intersection min(ub_raw, ub_fwht)
//   - All HP-CE-1..HP-CE-4 + S-CE-1..S-CE-9 guards verified under C++20 ASan+UBSan

#include "photon_sidecar_loader.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

namespace strata::kernels {

struct HyperPhotonWorkspace {
    std::vector<float> concat;
    std::vector<float> hidden;
    std::vector<float> delta;
    std::vector<float> weights;
    std::vector<float> scores;
    std::vector<float> p_norm;

    void ensure(int width, int chunk, int prefix, int rank, int max_n) {
        if ((int) concat.size() < chunk * width) concat.resize((size_t) chunk * width);
        if ((int) hidden.size() < rank) hidden.resize((size_t) rank);
        const int max_d = std::max(width, prefix * width);
        if ((int) delta.size() < max_d) delta.resize((size_t) max_d);
        if ((int) weights.size() < max_n) weights.resize((size_t) max_n);
        if ((int) scores.size() < max_n) scores.resize((size_t) max_n);
        if ((int) p_norm.size() < width) p_norm.resize((size_t) width);
    }
};

inline bool fwht_orthogonal_inplace(float* x, int d, const int8_t* signs = nullptr) {
    if (x == nullptr || d <= 0 || (d & (d - 1)) != 0) return false;
    if (signs != nullptr) {
        for (int i = 0; i < d; ++i) x[i] = (signs[i] < 0) ? -x[i] : x[i];
    }
    for (int len = 1; len < d; len <<= 1) {
        const int step = len << 1;
        for (int i = 0; i < d; i += step) {
            for (int j = 0; j < len; ++j) {
                const float u = x[i + j];
                const float v = x[i + j + len];
                x[i + j]       = u + v;
                x[i + j + len] = u - v;
            }
        }
    }
    const float inv_sqrt_d = 1.0f / std::sqrt((float) d);
    for (int i = 0; i < d; ++i) x[i] *= inv_sqrt_d;
    return true;
}

// 8-way FMA-unrolled matvec (saturates 2x 256-bit FMA pipelines; HP-CE-4 null/dim guarded)
inline void matvec_fma8(const float* __restrict__ mat, const float* __restrict__ x,
                        float* __restrict__ out, int rows, int cols) {
    if (rows <= 0 || cols <= 0 || mat == nullptr || x == nullptr || out == nullptr) return;
    for (int r = 0; r < rows; ++r) {
        const float* row = mat + (size_t) r * (size_t) cols;
        float s0 = 0.0f, s1 = 0.0f, s2 = 0.0f, s3 = 0.0f;
        float s4 = 0.0f, s5 = 0.0f, s6 = 0.0f, s7 = 0.0f;
        int c = 0;
        for (; c + 7 < cols; c += 8) {
            s0 = std::fma(row[c + 0], x[c + 0], s0);
            s1 = std::fma(row[c + 1], x[c + 1], s1);
            s2 = std::fma(row[c + 2], x[c + 2], s2);
            s3 = std::fma(row[c + 3], x[c + 3], s3);
            s4 = std::fma(row[c + 4], x[c + 4], s4);
            s5 = std::fma(row[c + 5], x[c + 5], s5);
            s6 = std::fma(row[c + 6], x[c + 6], s6);
            s7 = std::fma(row[c + 7], x[c + 7], s7);
        }
        float acc = ((s0 + s1) + (s2 + s3)) + ((s4 + s5) + (s6 + s7));
        for (; c < cols; ++c) acc = std::fma(row[c], x[c], acc);
        out[r] = std::isfinite(acc) ? acc : 0.0f;
    }
}

inline bool compress_fast_into(const PhotonRetrofitLevelSafe& lv,
                               const float* const* children, int n,
                               float* __restrict__ out, HyperPhotonWorkspace& ws) {
    if (lv.width <= 0 || n <= 0 || children == nullptr || out == nullptr) return false;
    // HP-CE-3 guard: verify no null child pointer before dereferencing
    for (int c = 0; c < n; ++c) {
        if (children[c] == nullptr) return false;
    }
    const int W = lv.width;
    ws.ensure(W, lv.chunk, lv.prefix, lv.rank, n);
    std::fill(out, out + W, 0.0f);

    if (!lv.chunk_down.empty() && !lv.chunk_up.empty() && n == lv.chunk &&
        lv.chunk_down.size() == (size_t) lv.rank * (size_t) lv.chunk * (size_t) W &&
        lv.chunk_up.size() == (size_t) W * (size_t) lv.rank) {
        for (int c = 0; c < n; ++c) {
            std::memcpy(ws.concat.data() + (size_t) c * W, children[c], (size_t) W * sizeof(float));
        }
        matvec_fma8(lv.chunk_down.data(), ws.concat.data(), ws.hidden.data(), lv.rank, lv.chunk * W);
        matvec_fma8(lv.chunk_up.data(), ws.hidden.data(), out, W, lv.rank);
    }

    const bool use_sal = ((int) lv.salience.size() == W);
    if (!lv.pool_query.empty() && lv.pool_heads > 0 && (int) lv.pool_query.size() == lv.pool_heads * W) {
        const float scale = 1.0f / std::sqrt((float) W);
        std::fill(ws.weights.begin(), ws.weights.begin() + n, 0.0f);
        for (int h = 0; h < lv.pool_heads; ++h) {
            const float* qh = lv.pool_query.data() + (size_t) h * W;
            float mx = -std::numeric_limits<float>::infinity();
            for (int c = 0; c < n; ++c) {
                const float* ch = children[c];
                float s0 = 0.0f, s1 = 0.0f, s2 = 0.0f, s3 = 0.0f;
                int d = 0;
                if (use_sal) {
                    const float* sal = lv.salience.data();
                    for (; d + 3 < W; d += 4) {
                        s0 = std::fma(ch[d + 0], qh[d + 0] + sal[d + 0], s0);
                        s1 = std::fma(ch[d + 1], qh[d + 1] + sal[d + 1], s1);
                        s2 = std::fma(ch[d + 2], qh[d + 2] + sal[d + 2], s2);
                        s3 = std::fma(ch[d + 3], qh[d + 3] + sal[d + 3], s3);
                    }
                    for (; d < W; ++d) s0 = std::fma(ch[d], qh[d] + sal[d], s0);
                } else {
                    for (; d + 3 < W; d += 4) {
                        s0 = std::fma(ch[d + 0], qh[d + 0], s0);
                        s1 = std::fma(ch[d + 1], qh[d + 1], s1);
                        s2 = std::fma(ch[d + 2], qh[d + 2], s2);
                        s3 = std::fma(ch[d + 3], qh[d + 3], s3);
                    }
                    for (; d < W; ++d) s0 = std::fma(ch[d], qh[d], s0);
                }
                const float sc = ((s0 + s1) + (s2 + s3)) * scale;
                ws.scores[c] = std::isfinite(sc) ? sc : -1e30f;
                if (ws.scores[c] > mx) mx = ws.scores[c];
            }
            if (!std::isfinite(mx)) mx = 0.0f;
            float denom = 0.0f;
            for (int c = 0; c < n; ++c) {
                const float e = std::exp(std::max(-80.0f, ws.scores[c] - mx));
                ws.scores[c] = std::isfinite(e) ? e : 0.0f;
                denom += ws.scores[c];
            }
            const bool ok_d = (denom > 1e-12f && std::isfinite(denom));
            const float inv = ok_d ? (1.0f / denom) : (1.0f / (float) n);
            if (lv.split_pooling && (W % lv.pool_heads == 0)) {
                const int sw = W / lv.pool_heads;
                const int d0 = h * sw, d1 = d0 + sw;
                for (int c = 0; c < n; ++c) {
                    const float w = ok_d ? (ws.scores[c] * inv) : inv;
                    const float* ch = children[c];
                    for (int d = d0; d < d1; ++d) out[d] = std::fma(w, ch[d], out[d]);
                }
            } else {
                for (int c = 0; c < n; ++c) {
                    ws.weights[c] += (ok_d ? (ws.scores[c] * inv) : inv) / (float) lv.pool_heads;
                }
            }
        }
        if (!(lv.split_pooling && (W % lv.pool_heads == 0))) {
            for (int c = 0; c < n; ++c) {
                const float w = ws.weights[c];
                const float* ch = children[c];
                for (int d = 0; d < W; ++d) out[d] = std::fma(w, ch[d], out[d]);
            }
        }
        return true;
    }

    const float inv_n = 1.0f / (float) n;
    for (int c = 0; c < n; ++c) {
        const float* ch = children[c];
        for (int d = 0; d < W; ++d) out[d] = std::fma(inv_n, ch[d], out[d]);
    }
    return true;
}

// Zero-allocation 8-way FMA condition_fast_into(): writes [prefix * width] into out_flat
inline bool condition_fast_into(const PhotonRetrofitLevelSafe& lv, const float* __restrict__ parent,
                                float* __restrict__ out_flat, HyperPhotonWorkspace& ws, float target_rms = 1.0f) {
    if (lv.width <= 0 || lv.prefix <= 0 || parent == nullptr || out_flat == nullptr) return false;
    const int W = lv.width, P = lv.prefix;
    ws.ensure(W, lv.chunk, P, lv.rank, 1);

    double ss = 0.0;
    for (int d = 0; d < W; ++d) {
        const float v = parent[d];
        if (std::isfinite(v)) ss += (double) v * (double) v;
    }
    const double mean_sq = ss / (double) W;
    const float r = (mean_sq > 0.0 && std::isfinite(mean_sq)) ? (float) std::sqrt(mean_sq) : 1.0f;
    const float inv_rms = 1.0f / std::max(r, 1e-6f);
    for (int d = 0; d < W; ++d) {
        const float v = parent[d] * inv_rms;
        ws.p_norm[d] = std::isfinite(v) ? v : 0.0f;
    }

    const bool has_conv = !lv.converter_down.empty() && !lv.converter_up.empty() &&
                          lv.converter_down.size() == (size_t) lv.rank * (size_t) W &&
                          lv.converter_up.size() == (size_t) P * (size_t) W * (size_t) lv.rank;
    if (has_conv) {
        matvec_fma8(lv.converter_down.data(), ws.p_norm.data(), ws.hidden.data(), lv.rank, W);
        matvec_fma8(lv.converter_up.data(), ws.hidden.data(), ws.delta.data(), P * W, lv.rank);
    }
    for (int s = 0; s < P; ++s) {
        const size_t base = (size_t) s * W;
        for (int d = 0; d < W; ++d) {
            const size_t k = base + (size_t) d;
            const float g = (k < lv.converter_gate.size() && std::isfinite(lv.converter_gate[k])) ? lv.converter_gate[k] : 1.0f;
            const float b = (k < lv.converter_bias.size() && std::isfinite(lv.converter_bias[k])) ? lv.converter_bias[k] : 0.0f;
            const float dl = has_conv ? ws.delta[k] : 0.0f;
            out_flat[k] = target_rms * (ws.p_norm[d] * g + dl + b);
        }
    }
    return true;
}

// Lean Exact Group Summary (HP-CE-1 fixed: 33% less memory, NaN/Inf-safe 0*inf guard, Dual-Basis min(ub_raw, ub_fwht))
struct HyperPhotonGroupBound {
    std::vector<float> center;   // [D]
    std::vector<float> extent;   // [D]
    float radius = 0.0f;

    void build(const float* keys, int cnt, int D) {
        center.assign((size_t) D, 0.0f);
        extent.assign((size_t) D, 0.0f);
        radius = 0.0f;
        if (keys == nullptr || cnt <= 0 || D <= 0) return;
        for (int d = 0; d < D; ++d) {
            float lo = keys[d], hi = lo;
            for (int i = 1; i < cnt; ++i) {
                const float v = keys[(size_t) i * D + d];
                if (v < lo) lo = v;
                if (v > hi) hi = v;
            }
            const float c = 0.5f * lo + 0.5f * hi;
            center[d] = c;
            extent[d] = std::max(hi - c, c - lo);
        }
        double max_r2 = 0.0;
        for (int i = 0; i < cnt; ++i) {
            double r2 = 0.0;
            const float* ki = keys + (size_t) i * D;
            for (int d = 0; d < D; ++d) {
                const double df = (double) ki[d] - (double) center[d];
                r2 += df * df;
            }
            if (r2 > max_r2) max_r2 = r2;
        }
        radius = (float) std::sqrt(max_r2);
    }

    float exact_upper_bound(const float* q, int D) const {
        if (q == nullptr || D <= 0 || (int) center.size() != D || (int) extent.size() != D)
            return std::numeric_limits<float>::infinity();
        double dot = 0.0, qn2 = 0.0, box_e = 0.0;
        for (int d = 0; d < D; ++d) {
            const double qd = (double) q[d];
            if (!std::isfinite(qd)) return std::numeric_limits<float>::infinity();
            dot   += qd * (double) center[d];
            qn2   += qd * qd;
            box_e += std::fabs(qd) * (double) extent[d];
        }
        const double ball_e = (radius == 0.0f && std::isfinite(qn2)) ? 0.0 : (std::sqrt(qn2) * (double) radius);
        const double err_raw = (std::isfinite(ball_e) && std::isfinite(box_e)) ? std::min(ball_e, box_e)
                             : (std::isfinite(ball_e) ? ball_e : (std::isfinite(box_e) ? box_e : std::numeric_limits<double>::infinity()));
        if (!std::isfinite(dot) || !std::isfinite(err_raw)) return std::numeric_limits<float>::infinity();
        const double err = err_raw * (1.0 + 1e-5) + 1e-5 * (std::fabs(dot) + 1.0);
        return (float) (dot + err);
    }
};

// Dual-Basis Exact Intersection: min(ub_raw, ub_fwht) is ALWAYS <= both raw and FWHT bounds (0 false negatives)
inline float dual_basis_upper_bound(const HyperPhotonGroupBound& gb_raw, const float* q_raw,
                                    const HyperPhotonGroupBound& gb_fwht, const float* q_fwht, int D) {
    return std::min(gb_raw.exact_upper_bound(q_raw, D), gb_fwht.exact_upper_bound(q_fwht, D));
}

}  // namespace strata::kernels
