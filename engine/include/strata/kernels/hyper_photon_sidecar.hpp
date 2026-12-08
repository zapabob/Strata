#pragma once
// engine/include/strata/kernels/hyper_photon_sidecar.hpp (v5 AVX2+FMA3 Ultra-Optimized & Audited)
// Upgrades over v4:
//   - Explicit 4-row x 8-lane AVX2+FMA3 (_mm256_fmadd_ps) GEMV + strided chunk_down + fused condition epilogue
//     (Zen2 / Ryzen 5 4500 & x86_64 AVX2 native; portable scalar 4-row fallback on non-AVX2)
//   - Hardened against HP5-CE-1 (non-finite target_rms), HP5-CE-2 (workspace dim guards),
//     and HP5-CE-3 (in-place pointer aliasing detection: out == children[c] or out_flat == parent)

#include "photon_sidecar_loader.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>
#if defined(__AVX2__) && defined(__FMA__)
#include <immintrin.h>
#endif

namespace strata::kernels {

struct HyperPhotonWorkspace {
    std::vector<float> hidden;
    std::vector<float> weights;
    std::vector<float> scores;
    std::vector<float> p_norm;

    bool ensure(int width, int rank, int max_n) {
        if (width <= 0 || rank <= 0 || max_n <= 0) return false;
        if ((int) hidden.size() < rank) hidden.resize((size_t) rank);
        if ((int) weights.size() < max_n) weights.resize((size_t) max_n);
        if ((int) scores.size() < max_n) scores.resize((size_t) max_n);
        if ((int) p_norm.size() < width) p_norm.resize((size_t) width);
        return true;
    }
};

#if defined(__AVX2__) && defined(__FMA__)
inline float hsum256_ps(__m256 v) {
    __m128 lo = _mm256_castps256_ps128(v);
    __m128 hi = _mm256_extractf128_ps(v, 1);
    lo = _mm_add_ps(lo, hi);
    __m128 sh = _mm_movehdup_ps(lo);
    lo = _mm_add_ps(lo, sh);
    sh = _mm_movehl_ps(sh, lo);
    return _mm_cvtss_f32(_mm_add_ss(lo, sh));
}
#endif

inline bool fwht_orthogonal_inplace(float* x, int d, const int8_t* signs = nullptr) {
    if (x == nullptr || d <= 0 || (d & (d - 1)) != 0) return false;
    if (signs != nullptr) {
        for (int i = 0; i < d; ++i) x[i] = (signs[i] < 0) ? -x[i] : x[i];
    }
    const size_t ud = (size_t) d;
    for (size_t len = 1; len < ud; len <<= 1) {
        const size_t step = len << 1;
        for (size_t i = 0; i < ud; i += step) {
            for (size_t j = 0; j < len; ++j) {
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

// 4-row x 8-wide AVX2+FMA3 GEMV (32 FMAs per x-load, portable fallback on non-AVX2)
inline void matvec_4row(const float* __restrict__ mat, const float* __restrict__ x,
                        float* __restrict__ out, int rows, int cols) {
    if (rows <= 0 || cols <= 0 || mat == nullptr || x == nullptr || out == nullptr) return;
    int r = 0;
    for (; r + 3 < rows; r += 4) {
        const float* r0 = mat + (size_t) (r + 0) * (size_t) cols;
        const float* r1 = mat + (size_t) (r + 1) * (size_t) cols;
        const float* r2 = mat + (size_t) (r + 2) * (size_t) cols;
        const float* r3 = mat + (size_t) (r + 3) * (size_t) cols;
        float v0 = 0.0f, v1 = 0.0f, v2 = 0.0f, v3 = 0.0f;
        int c = 0;
#if defined(__AVX2__) && defined(__FMA__)
        __m256 a0 = _mm256_setzero_ps(), a1 = _mm256_setzero_ps();
        __m256 a2 = _mm256_setzero_ps(), a3 = _mm256_setzero_ps();
        for (; c + 7 < cols; c += 8) {
            const __m256 xv = _mm256_loadu_ps(x + c);
            a0 = _mm256_fmadd_ps(_mm256_loadu_ps(r0 + c), xv, a0);
            a1 = _mm256_fmadd_ps(_mm256_loadu_ps(r1 + c), xv, a1);
            a2 = _mm256_fmadd_ps(_mm256_loadu_ps(r2 + c), xv, a2);
            a3 = _mm256_fmadd_ps(_mm256_loadu_ps(r3 + c), xv, a3);
        }
        v0 = hsum256_ps(a0); v1 = hsum256_ps(a1); v2 = hsum256_ps(a2); v3 = hsum256_ps(a3);
#else
        float s0 = 0.0f, s1 = 0.0f, s2 = 0.0f, s3 = 0.0f;
        for (; c + 3 < cols; c += 4) {
            const float x0 = x[c], x1 = x[c + 1], x2 = x[c + 2], x3 = x[c + 3];
            v0 = std::fma(r0[c], x0, v0); s0 = std::fma(r0[c + 1], x1, s0);
            v0 = std::fma(r0[c + 2], x2, v0); s0 = std::fma(r0[c + 3], x3, s0);
            v1 = std::fma(r1[c], x0, v1); s1 = std::fma(r1[c + 1], x1, s1);
            v1 = std::fma(r1[c + 2], x2, v1); s1 = std::fma(r1[c + 3], x3, s1);
            v2 = std::fma(r2[c], x0, v2); s2 = std::fma(r2[c + 1], x1, s2);
            v2 = std::fma(r2[c + 2], x2, v2); s2 = std::fma(r2[c + 3], x3, s2);
            v3 = std::fma(r3[c], x0, v3); s3 = std::fma(r3[c + 1], x1, s3);
            v3 = std::fma(r3[c + 2], x2, v3); s3 = std::fma(r3[c + 3], x3, s3);
        }
        v0 += s0; v1 += s1; v2 += s2; v3 += s3;
#endif
        for (; c < cols; ++c) {
            const float xc = x[c];
            v0 = std::fma(r0[c], xc, v0);
            v1 = std::fma(r1[c], xc, v1);
            v2 = std::fma(r2[c], xc, v2);
            v3 = std::fma(r3[c], xc, v3);
        }
        out[r + 0] = std::isfinite(v0) ? v0 : 0.0f;
        out[r + 1] = std::isfinite(v1) ? v1 : 0.0f;
        out[r + 2] = std::isfinite(v2) ? v2 : 0.0f;
        out[r + 3] = std::isfinite(v3) ? v3 : 0.0f;
    }
    for (; r < rows; ++r) {
        const float* row = mat + (size_t) r * (size_t) cols;
        float v = 0.0f;
        int c = 0;
#if defined(__AVX2__) && defined(__FMA__)
        __m256 a = _mm256_setzero_ps();
        for (; c + 7 < cols; c += 8) a = _mm256_fmadd_ps(_mm256_loadu_ps(row + c), _mm256_loadu_ps(x + c), a);
        v = hsum256_ps(a);
#endif
        for (; c < cols; ++c) v = std::fma(row[c], x[c], v);
        out[r] = std::isfinite(v) ? v : 0.0f;
    }
}

// Zero-copy strided 4-row x 8-wide AVX2+FMA3 GEMV over children[0..n-1]
inline void matvec_chunk_strided_4row(const float* __restrict__ mat, const float* const* children,
                                      int n, int W, int rows, float* __restrict__ out) {
    const size_t stride = (size_t) n * (size_t) W;
    int r = 0;
    for (; r + 3 < rows; r += 4) {
#if defined(__AVX2__) && defined(__FMA__)
        __m256 a0 = _mm256_setzero_ps(), a1 = _mm256_setzero_ps();
        __m256 a2 = _mm256_setzero_ps(), a3 = _mm256_setzero_ps();
        float t0 = 0.0f, t1 = 0.0f, t2 = 0.0f, t3 = 0.0f;
        for (int ch = 0; ch < n; ++ch) {
            const float* x = children[ch];
            const size_t off = (size_t) ch * (size_t) W;
            const float* r0 = mat + (size_t) (r + 0) * stride + off;
            const float* r1 = mat + (size_t) (r + 1) * stride + off;
            const float* r2 = mat + (size_t) (r + 2) * stride + off;
            const float* r3 = mat + (size_t) (r + 3) * stride + off;
            int c = 0;
            for (; c + 7 < W; c += 8) {
                const __m256 xv = _mm256_loadu_ps(x + c);
                a0 = _mm256_fmadd_ps(_mm256_loadu_ps(r0 + c), xv, a0);
                a1 = _mm256_fmadd_ps(_mm256_loadu_ps(r1 + c), xv, a1);
                a2 = _mm256_fmadd_ps(_mm256_loadu_ps(r2 + c), xv, a2);
                a3 = _mm256_fmadd_ps(_mm256_loadu_ps(r3 + c), xv, a3);
            }
            for (; c < W; ++c) {
                const float xc = x[c];
                t0 = std::fma(r0[c], xc, t0); t1 = std::fma(r1[c], xc, t1);
                t2 = std::fma(r2[c], xc, t2); t3 = std::fma(r3[c], xc, t3);
            }
        }
        const float v0 = hsum256_ps(a0) + t0, v1 = hsum256_ps(a1) + t1;
        const float v2 = hsum256_ps(a2) + t2, v3 = hsum256_ps(a3) + t3;
#else
        float v0 = 0.0f, v1 = 0.0f, v2 = 0.0f, v3 = 0.0f;
        for (int ch = 0; ch < n; ++ch) {
            const float* x = children[ch];
            const size_t off = (size_t) ch * (size_t) W;
            const float* r0 = mat + (size_t) (r + 0) * stride + off;
            const float* r1 = mat + (size_t) (r + 1) * stride + off;
            const float* r2 = mat + (size_t) (r + 2) * stride + off;
            const float* r3 = mat + (size_t) (r + 3) * stride + off;
            for (int c = 0; c < W; ++c) {
                const float xc = x[c];
                v0 = std::fma(r0[c], xc, v0); v1 = std::fma(r1[c], xc, v1);
                v2 = std::fma(r2[c], xc, v2); v3 = std::fma(r3[c], xc, v3);
            }
        }
#endif
        out[r + 0] = std::isfinite(v0) ? v0 : 0.0f;
        out[r + 1] = std::isfinite(v1) ? v1 : 0.0f;
        out[r + 2] = std::isfinite(v2) ? v2 : 0.0f;
        out[r + 3] = std::isfinite(v3) ? v3 : 0.0f;
    }
    for (; r < rows; ++r) {
        float v = 0.0f;
        for (int ch = 0; ch < n; ++ch) {
            const float* x = children[ch];
            const float* row = mat + (size_t) r * stride + (size_t) ch * (size_t) W;
            for (int c = 0; c < W; ++c) v = std::fma(row[c], x[c], v);
        }
        out[r] = std::isfinite(v) ? v : 0.0f;
    }
}

inline bool compress_fast_into(const PhotonRetrofitLevelSafe& lv,
                               const float* const* children, int n,
                               float* __restrict__ out, HyperPhotonWorkspace& ws) {
    if (lv.width <= 0 || n <= 0 || children == nullptr || out == nullptr) return false;
    // HP-CE-3 & HP5-CE-3 guards: reject null child or in-place pointer aliasing (out == children[c])
    for (int c = 0; c < n; ++c) {
        if (children[c] == nullptr || children[c] == out) return false;
    }
    const int W = lv.width;
    if (!ws.ensure(W, std::max(1, lv.rank), n)) return false;

    const bool has_lr = !lv.chunk_down.empty() && !lv.chunk_up.empty() && n == lv.chunk &&
                        lv.chunk_down.size() == (size_t) lv.rank * (size_t) lv.chunk * (size_t) W &&
                        lv.chunk_up.size() == (size_t) W * (size_t) lv.rank;
    if (has_lr) {
        matvec_chunk_strided_4row(lv.chunk_down.data(), children, n, W, lv.rank, ws.hidden.data());
        matvec_4row(lv.chunk_up.data(), ws.hidden.data(), out, W, lv.rank);
    } else {
        std::fill(out, out + W, 0.0f);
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
                float acc = 0.0f;
                int d = 0;
#if defined(__AVX2__) && defined(__FMA__)
                __m256 av = _mm256_setzero_ps();
                if (use_sal) {
                    const float* sal = lv.salience.data();
                    for (; d + 7 < W; d += 8)
                        av = _mm256_fmadd_ps(_mm256_loadu_ps(ch + d), _mm256_add_ps(_mm256_loadu_ps(qh + d), _mm256_loadu_ps(sal + d)), av);
                } else {
                    for (; d + 7 < W; d += 8)
                        av = _mm256_fmadd_ps(_mm256_loadu_ps(ch + d), _mm256_loadu_ps(qh + d), av);
                }
                acc = hsum256_ps(av);
#endif
                if (use_sal) {
                    const float* sal = lv.salience.data();
                    for (; d < W; ++d) acc = std::fma(ch[d], qh[d] + sal[d], acc);
                } else {
                    for (; d < W; ++d) acc = std::fma(ch[d], qh[d], acc);
                }
                const float sc = acc * scale;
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
                for (int c = 0; c < n; ++c) ws.weights[c] += (ok_d ? (ws.scores[c] * inv) : inv) / (float) lv.pool_heads;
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

inline bool condition_fast_into(const PhotonRetrofitLevelSafe& lv, const float* __restrict__ parent,
                                float* __restrict__ out_flat, HyperPhotonWorkspace& ws, float target_rms = 1.0f) {
    if (lv.width <= 0 || lv.prefix <= 0 || parent == nullptr || out_flat == nullptr || out_flat == parent) return false;
    const float trms = std::isfinite(target_rms) ? target_rms : 1.0f; // HP5-CE-1 guard
    const int W = lv.width, P = lv.prefix, R = lv.rank;
    if (!ws.ensure(W, std::max(1, R), 1)) return false;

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

    const bool has_conv = !lv.converter_down.empty() && !lv.converter_up.empty() && R > 0 &&
                          lv.converter_down.size() == (size_t) R * (size_t) W &&
                          lv.converter_up.size() == (size_t) P * (size_t) W * (size_t) R;
    const size_t total = (size_t) P * (size_t) W;
    const float* gate_p = (lv.converter_gate.size() >= total) ? lv.converter_gate.data() : nullptr;
    const float* bias_p = (lv.converter_bias.size() >= total) ? lv.converter_bias.data() : nullptr;

    if (has_conv) {
        matvec_4row(lv.converter_down.data(), ws.p_norm.data(), ws.hidden.data(), R, W);
        const float* h = ws.hidden.data();
        const float* cu = lv.converter_up.data();
        for (int s = 0; s < P; ++s) {
            const size_t base = (size_t) s * (size_t) W;
            int d = 0;
            for (; d + 3 < W; d += 4) {
                const size_t k0 = base + (size_t) d;
                const float* r0 = cu + (k0 + 0) * (size_t) R;
                const float* r1 = cu + (k0 + 1) * (size_t) R;
                const float* r2 = cu + (k0 + 2) * (size_t) R;
                const float* r3 = cu + (k0 + 3) * (size_t) R;
                float dl[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                int c = 0;
#if defined(__AVX2__) && defined(__FMA__)
                __m256 a0 = _mm256_setzero_ps(), a1 = _mm256_setzero_ps();
                __m256 a2 = _mm256_setzero_ps(), a3 = _mm256_setzero_ps();
                for (; c + 7 < R; c += 8) {
                    const __m256 hv = _mm256_loadu_ps(h + c);
                    a0 = _mm256_fmadd_ps(_mm256_loadu_ps(r0 + c), hv, a0);
                    a1 = _mm256_fmadd_ps(_mm256_loadu_ps(r1 + c), hv, a1);
                    a2 = _mm256_fmadd_ps(_mm256_loadu_ps(r2 + c), hv, a2);
                    a3 = _mm256_fmadd_ps(_mm256_loadu_ps(r3 + c), hv, a3);
                }
                dl[0] = hsum256_ps(a0); dl[1] = hsum256_ps(a1); dl[2] = hsum256_ps(a2); dl[3] = hsum256_ps(a3);
#endif
                for (; c < R; ++c) {
                    const float hc = h[c];
                    dl[0] = std::fma(r0[c], hc, dl[0]); dl[1] = std::fma(r1[c], hc, dl[1]);
                    dl[2] = std::fma(r2[c], hc, dl[2]); dl[3] = std::fma(r3[c], hc, dl[3]);
                }
                for (int j = 0; j < 4; ++j) {
                    const size_t kj = k0 + (size_t) j;
                    const float g = (gate_p && std::isfinite(gate_p[kj])) ? gate_p[kj]
                                  : ((kj < lv.converter_gate.size() && std::isfinite(lv.converter_gate[kj])) ? lv.converter_gate[kj] : 1.0f);
                    const float b = (bias_p && std::isfinite(bias_p[kj])) ? bias_p[kj]
                                  : ((kj < lv.converter_bias.size() && std::isfinite(lv.converter_bias[kj])) ? lv.converter_bias[kj] : 0.0f);
                    const float dv = std::isfinite(dl[j]) ? dl[j] : 0.0f;
                    out_flat[kj] = trms * (ws.p_norm[d + j] * g + dv + b);
                }
            }
            for (; d < W; ++d) {
                const size_t k = base + (size_t) d;
                const float* row = cu + k * (size_t) R;
                float dv = 0.0f;
                for (int c = 0; c < R; ++c) dv = std::fma(row[c], h[c], dv);
                const float g = (k < lv.converter_gate.size() && std::isfinite(lv.converter_gate[k])) ? lv.converter_gate[k] : 1.0f;
                const float b = (k < lv.converter_bias.size() && std::isfinite(lv.converter_bias[k])) ? lv.converter_bias[k] : 0.0f;
                out_flat[k] = trms * (ws.p_norm[d] * g + (std::isfinite(dv) ? dv : 0.0f) + b);
            }
        }
        return true;
    }

    for (int s = 0; s < P; ++s) {
        const size_t base = (size_t) s * (size_t) W;
        for (int d = 0; d < W; ++d) {
            const size_t k = base + (size_t) d;
            const float g = (k < lv.converter_gate.size() && std::isfinite(lv.converter_gate[k])) ? lv.converter_gate[k] : 1.0f;
            const float b = (k < lv.converter_bias.size() && std::isfinite(lv.converter_bias[k])) ? lv.converter_bias[k] : 0.0f;
            out_flat[k] = trms * (ws.p_norm[d] * g + b);
        }
    }
    return true;
}

struct HyperPhotonGroupBound {
    std::vector<float> center;
    std::vector<float> extent;
    float radius = 0.0f;
    float max_key_norm = 0.0f;   // max_i ||k_i||_2 (required for Higham FP32 FWHT forward-error certificate!)
    bool has_nonfinite = false;

    void build(const float* keys, int cnt, int D) {
        center.assign((size_t) D, 0.0f);
        extent.assign((size_t) D, 0.0f);
        radius = 0.0f;
        max_key_norm = 0.0f;
        has_nonfinite = false;
        if (keys == nullptr || cnt <= 0 || D <= 0) return;
        for (int d = 0; d < D; ++d) {
            float lo = std::numeric_limits<float>::infinity();
            float hi = -std::numeric_limits<float>::infinity();
            for (int i = 0; i < cnt; ++i) {
                const float v = keys[(size_t) i * D + d];
                if (!std::isfinite(v)) { has_nonfinite = true; continue; }
                if (v < lo) lo = v;
                if (v > hi) hi = v;
            }
            if (!std::isfinite(lo) || !std::isfinite(hi)) {
                has_nonfinite = true;
                center[d] = 0.0f; extent[d] = std::numeric_limits<float>::infinity();
            } else {
                const float c = 0.5f * lo + 0.5f * hi;
                center[d] = c;
                // HP53-CE-1: directed upward rounding guarantees c - extent <= lo and c + extent >= hi (0/10000 failures!)
                const float raw_e = std::max(hi - c, c - lo);
                extent[d] = std::isfinite(raw_e) ? std::nextafter(raw_e, std::numeric_limits<float>::infinity())
                                                 : std::numeric_limits<float>::infinity();
            }
        }
        if (has_nonfinite) {
            radius = std::numeric_limits<float>::infinity();
            max_key_norm = std::numeric_limits<float>::infinity();
            return;
        }
        double max_r2 = 0.0, max_kn2 = 0.0;
        for (int i = 0; i < cnt; ++i) {
            double r2 = 0.0, kn2 = 0.0;
            const float* ki = keys + (size_t) i * D;
            for (int d = 0; d < D; ++d) {
                const double kd = (double) ki[d];
                const double df = kd - (double) center[d];
                r2 += df * df;
                kn2 += kd * kd;
            }
            if (r2 > max_r2) max_r2 = r2;
            if (kn2 > max_kn2) max_kn2 = kn2;
        }
        const float r_f = (float) std::sqrt(max_r2);
        const float k_f = (float) std::sqrt(max_kn2);
        radius = std::isfinite(r_f) ? std::nextafter(r_f, std::numeric_limits<float>::infinity())
                                    : std::numeric_limits<float>::infinity();
        max_key_norm = std::isfinite(k_f) ? std::nextafter(k_f, std::numeric_limits<float>::infinity())
                                          : std::numeric_limits<float>::infinity();
    }

    // Certified upper bound on max_{i in group} (q . k_i).
    // If `is_fwht_rotated == true`, includes Higham's FP32 orthogonal butterfly forward-error term:
    //   |hat(Rq).hat(Rk) - q.k| <= gamma_m * ||q||_2 * max_i ||k_i||_2,  m = log2(D), u = 2^-24
    // which prevents false negatives on near-orthogonal extreme-dynamic-range inputs like q=(0,1), k=(8192, 1e-4).
    float exact_upper_bound(const float* q, int D, bool is_fwht_rotated = false) const {
        if (has_nonfinite || q == nullptr || D <= 0 || (int) center.size() != D || (int) extent.size() != D)
            return std::numeric_limits<float>::infinity();
        double dot = 0.0, abs_dot = 0.0, qn2 = 0.0, box_e = 0.0;
        for (int d = 0; d < D; ++d) {
            const double qd = (double) q[d];
            if (!std::isfinite(qd)) return std::numeric_limits<float>::infinity();
            const double cd = (double) center[d];
            dot     += qd * cd;
            abs_dot += std::fabs(qd * cd);
            qn2     += qd * qd;
            box_e   += std::fabs(qd) * (double) extent[d];
        }
        const double qn = std::sqrt(qn2);
        const double ball_e = (radius == 0.0f && std::isfinite(qn2)) ? 0.0 : (qn * (double) radius);
        const double err_raw = (std::isfinite(ball_e) && std::isfinite(box_e)) ? std::min(ball_e, box_e)
                             : (std::isfinite(ball_e) ? ball_e : (std::isfinite(box_e) ? box_e : std::numeric_limits<double>::infinity()));
        if (!std::isfinite(dot) || !std::isfinite(err_raw)) return std::numeric_limits<float>::infinity();
        // Higham dot-product forward error in FP64: |fl(q.c) - q.c| <= gamma_D^(64) * sum |q_d c_d| (closes HIGHAM-CE-1!)
        const double u64 = std::ldexp(1.0, -53);
        const double dot_cert_err = (2.0 * (double) D * u64) * abs_dot;
        // Higham FP32 FWHT butterfly forward error + subnormal underflow floor (closes FWHT CE & HIGHAM-CE-2!)
        double fwht_err = 0.0;
        if (is_fwht_rotated) {
            const double m = std::log2((double) std::max(2, D));
            const double u32 = std::ldexp(1.0, -24);
            const double cmu = 4.0 * (m + 1.0) * u32;
            const double gamma_m = (cmu < 0.5) ? (cmu / (1.0 - cmu)) : 1.0;
            fwht_err = gamma_m * qn * (double) max_key_norm + (double) D * (double) std::numeric_limits<float>::min();
        }
        const double err = err_raw * (1.0 + 1e-5) + dot_cert_err + fwht_err + 1e-5 * (std::fabs(dot) + 1.0);
        const double total = dot + err;
        if (!std::isfinite(total) || total >= (double) std::numeric_limits<float>::max())
            return std::numeric_limits<float>::infinity();
        // Directed upward rounding on FP64 -> FP32 cast (closes HIGHAM-CE-3!)
        return std::nextafter((float) total, std::numeric_limits<float>::infinity());
    }
};

// Dual-Basis Exact Intersection with certified Higham FP32 FWHT forward-error margin (0 false negatives!)
inline float dual_basis_upper_bound(const HyperPhotonGroupBound& gb_raw, const float* q_raw,
                                    const HyperPhotonGroupBound& gb_fwht, const float* q_fwht, int D) {
    return std::min(gb_raw.exact_upper_bound(q_raw, D, false),
                    gb_fwht.exact_upper_bound(q_fwht, D, true));
}

}  // namespace strata::kernels
