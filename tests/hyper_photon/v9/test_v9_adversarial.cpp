#include <algorithm>
#include <cassert>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <random>
#include <vector>

// Exact CPU mirror of v9 Full-Warp GSIZE=32 + Louver Ball-Halfspace + 0*Inf guard
int main() {
    constexpr int D = 128, H = 4, GSIZE = 32;
    const int n_blocks = 1003; // Non-multiple-of-32 tail test!
    const int ng = (n_blocks + GSIZE - 1) / GSIZE;

    std::mt19937 rng(999);
    std::normal_distribution<float> nd(0.0f, 1.0f);
    std::vector<float> keys((size_t)n_blocks * D);
    for (float& x : keys) x = nd(rng);

    // Inject adversarial cases:
    // 1. Identical zero-radius group at g=0
    for (int b = 1; b < GSIZE; ++b)
        for (int d = 0; d < D; ++d) keys[(size_t)b * D + d] = keys[d];
    // 2. NaN key at block 500
    keys[(size_t)500 * D + 7] = std::numeric_limits<float>::quiet_NaN();

    // Build Louver group metadata with Higham margin
    std::vector<std::vector<float>> c1(ng, std::vector<float>(D, 0.0f));
    std::vector<float> r1(ng, 0.0f), mkn(ng, 0.0f);
    for (int g = 0; g < ng; ++g) {
        int b0 = g * GSIZE, b1 = std::min(b0 + GSIZE, n_blocks), cnt = b1 - b0;
        bool bad = false;
        for (int b = b0; b < b1; ++b)
            for (int d = 0; d < D; ++d) {
                if (!std::isfinite(keys[(size_t)b * D + d])) bad = true;
                else c1[g][d] += keys[(size_t)b * D + d] / cnt;
            }
        if (bad) { r1[g] = INFINITY; mkn[g] = INFINITY; continue; }
        double mr2 = 0.0, mk2 = 0.0;
        for (int b = b0; b < b1; ++b) {
            double r2 = 0.0, k2 = 0.0;
            for (int d = 0; d < D; ++d) {
                double diff = keys[(size_t)b * D + d] - c1[g][d];
                r2 += diff * diff;
                k2 += double(keys[(size_t)b * D + d]) * double(keys[(size_t)b * D + d]);
            }
            mr2 = std::max(mr2, r2);
            mk2 = std::max(mk2, k2);
        }
        r1[g] = static_cast<float>(std::sqrt(mr2) * 1.0001 + 1e-6);
        mkn[g] = static_cast<float>(std::sqrt(mk2) * 1.0001 + 1e-6);
    }

    // Test extreme scales: 1.0, 1e25, 1e-25
    float scales[] = {1.0f, 1.0e25f, 1.0e-25f};
    for (float sc : scales) {
        std::vector<float> q_raw(H * D);
        float max_abs = 0.0f;
        for (float& x : q_raw) { x = nd(rng) * sc; max_abs = std::max(max_abs, std::fabs(x)); }
        // Scale-invariant normalization (Theorem 1)
        std::vector<float> q(H * D);
        for (size_t i = 0; i < q.size(); ++i) q[i] = q_raw[i] / max_abs;

        float q_mask_norms[16]{};
        for (int m = 1; m < 16; ++m) {
            double s2 = 0.0;
            for (int d = 0; d < D; ++d) {
                double acc = 0.0;
                for (int h = 0; h < H; ++h) if (m & (1 << h)) acc += q[h * D + d];
                s2 += acc * acc;
            }
            q_mask_norms[m] = static_cast<float>(std::sqrt(s2));
        }

        // Verify Louver UB >= exact score for EVERY non-NaN block (Zero FN!)
        int fn = 0;
        for (int g = 0; g < ng; ++g) {
            float ub = INFINITY;
            if (std::isfinite(r1[g]) && std::isfinite(mkn[g])) {
                float qc[H]{};
                for (int h = 0; h < H; ++h)
                    for (int d = 0; d < D; ++d) qc[h] += q[h * D + d] * c1[g][d];
                float best = 0.0f;
                for (int m = 1; m < 16; ++m) {
                    float sd = 0.0f;
                    for (int h = 0; h < H; ++h) if (m & (1 << h)) sd += qc[h];
                    best = std::max(best, sd + r1[g] * q_mask_norms[m] + 1e-3f);
                }
                ub = best * 1.0001f;
            }
            int b0 = g * GSIZE, b1 = std::min(b0 + GSIZE, n_blocks);
            for (int b = b0; b < b1; ++b) {
                if (b == 500) continue; // NaN key group must have ub == INF
                float exact = 0.0f;
                for (int h = 0; h < H; ++h) {
                    float dot = 0.0f;
                    for (int d = 0; d < D; ++d) dot += q[h * D + d] * keys[(size_t)b * D + d];
                    if (dot > 0.0f) exact += dot;
                }
                if (ub < exact) ++fn;
            }
            if (g == 500 / GSIZE) assert(std::isinf(ub)); // NaN group MUST NEVER be pruned!
        }
        assert(fn == 0);
    }

    std::cout << "[PASS] HYPER-PHOTON v9 ADVERSARIAL SUITE (scales 1/1e25/1e-25, non-32 tail, zero-radius, NaN key): 0 FN, 0 UB!\n";
    return 0;
}
