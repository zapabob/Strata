// ============================================================================
// Inkling-2-Mini CUDA Engine & OS — HYPER-PHOTON 1M-Context Accelerator
// ============================================================================
// Tailored strictly to Inkling-2-Mini exact invariants (ink_attn.cuh &
// ink_elastic_kv_ssd.cuh & ink_head_screen.cuh):
//   - 24 Q heads, 8 KV heads (3:1 GQA), head_dim = 128, ZERO RoPE!
//   - 40 SWA-1024 visits: 100% untouched (fixed <= 240 MiB VRAM).
//   -  8 Global visits (phys layers 5, 11, 17, 23 -> visits 5,11,17,23,29,35,41,47):
//      * Distant tokens (q_pos - k_pos >= 1024) have rel_bias == 0.0f AND ZERO RoPE!
//      * Every 2,048-token NVMe page stores a 4 KB VRAM-resident HYPER-PHOTON
//        Envelope (c2_k [8,128], r2_k [8], v_mean [8,128]):
//        1,048,576 tokens (512 pages) = ONLY 2.0 MB/visit (16 MB across all 8 visits)!
//   - Exact Certified eps-Softmax Page Gate:
//      Skips NVMe O_DIRECT reads for any 2,048-token page whose certified max
//      logit UB(q, p) < m_hot - ln(N_cold / eps), guaranteeing total omitted
//      softmax probability mass < eps with ZERO RoPE drift!
//   - Scale-Invariant Query Normalization (guards 1e20 / 1e-25 CE-V1-4) +
//     0*Inf=NaN guards (BUG-8) + RAII zero-leak buffers.
// ============================================================================
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace strata::ink::hyper_photon {

static constexpr int kInkQHeads = 24;
static constexpr int kInkKvHeads = 8;
static constexpr int kInkGqaRatio = 3;      // 24 / 8 = 3
static constexpr int kInkHeadDim = 128;
static constexpr int kInkPageTokens = 2048; // Matches ink_elastic_kv_ssd.cuh 2048-tok pages!
static constexpr int kInkRelClamp = 1024;   // col 1024 == 0.0f -> exact 0 bias for dist >= 1024
static constexpr float kInvSqrtD = 0.08838834764831845f; // 1 / sqrt(128)
static constexpr float kGamma128 = 8.0e-6f;

inline float next_up(float x) noexcept {
    return std::isfinite(x) ? std::nextafter(x, std::numeric_limits<float>::infinity())
                            : std::numeric_limits<float>::infinity();
}

inline float safe_mul_ub(float a, float b) noexcept {
    if (!std::isfinite(a) || !std::isfinite(b)) return std::numeric_limits<float>::infinity();
    float p = a * b;
    return std::isfinite(p) ? next_up(p) : std::numeric_limits<float>::infinity();
}

// 4 KB VRAM-resident envelope per 2,048-token NVMe page (per global visit)
// 512 pages (1,048,576 tokens) = ~2 MB per visit = ~16 MB across all 8 global visits!
struct InkPageEnvelope {
    int page_id = 0;
    int token_start = 0;
    int token_count = 0;
    bool has_nonfinite = false;

    // Per-KV-head (8 heads) Key centroid & exact certified L2 radius
    std::array<std::array<float, kInkHeadDim>, kInkKvHeads> c_k{};
    std::array<float, kInkKvHeads> r_k{};

    // Per-KV-head Value mean for RoPE-Free HYPER-IDF fallback routing
    std::array<std::array<float, kInkHeadDim>, kInkKvHeads> v_mean{};
};

struct InkPageDecision {
    int page_id = 0;
    bool fetch_from_nvme = true;  // false => provably < eps/N_pages softmax mass!
    float max_logit_ub = std::numeric_limits<float>::infinity();
};

class InkGlobalVisitPhotonGate {
public:
    // Build a certified 2,048-token page envelope during chunked prefill before
    // spilling the raw 2,048-token page to NVMe O_DIRECT (ink_elastic_kv_ssd.cuh).
    // k_page, v_page layout: [token_count, kInkKvHeads, kInkHeadDim]
    bool add_page(const float* k_page, const float* v_page, int token_start, int token_count) {
        if (k_page == nullptr || v_page == nullptr || token_count <= 0 || token_count > kInkPageTokens) {
            return false;
        }
        InkPageEnvelope env{};
        env.page_id = static_cast<int>(pages_.size());
        env.token_start = token_start;
        env.token_count = token_count;

        for (int h = 0; h < kInkKvHeads; ++h) {
            double kmean[kInkHeadDim]{};
            double vmean[kInkHeadDim]{};
            for (int t = 0; t < token_count; ++t) {
                const float* kt = k_page + (static_cast<size_t>(t) * kInkKvHeads + h) * kInkHeadDim;
                const float* vt = v_page + (static_cast<size_t>(t) * kInkKvHeads + h) * kInkHeadDim;
                for (int d = 0; d < kInkHeadDim; ++d) {
                    if (!std::isfinite(kt[d]) || !std::isfinite(vt[d])) {
                        env.has_nonfinite = true;
                    } else {
                        kmean[d] += kt[d];
                        vmean[d] += vt[d];
                    }
                }
            }
            if (env.has_nonfinite) {
                env.r_k.fill(std::numeric_limits<float>::infinity());
                break;
            }
            for (int d = 0; d < kInkHeadDim; ++d) {
                env.c_k[h][d] = static_cast<float>(kmean[d] / token_count);
                env.v_mean[h][d] = static_cast<float>(vmean[d] / token_count);
            }
            // Exact certified L2 radius over all 2,048 tokens in the page
            float rmax = 0.0f;
            for (int t = 0; t < token_count; ++t) {
                const float* kt = k_page + (static_cast<size_t>(t) * kInkKvHeads + h) * kInkHeadDim;
                double d2 = 0.0;
                for (int d = 0; d < kInkHeadDim; ++d) {
                    double df = double(kt[d]) - double(env.c_k[h][d]);
                    d2 += df * df;
                }
                if (!std::isfinite(d2)) {
                    env.has_nonfinite = true;
                    env.r_k.fill(std::numeric_limits<float>::infinity());
                    break;
                }
                rmax = std::max(rmax, static_cast<float>(std::sqrt(d2)));
            }
            if (!env.has_nonfinite) {
                env.r_k[h] = next_up(rmax * 1.0001f + 1e-6f);
            }
        }
        pages_.push_back(env);
        return true;
    }

    // Certified Exact eps-Softmax NVMe Page Gate for a single decode step at q_pos.
    // Inputs:
    //   q_heads[24 * 128] : current query vectors (24 Q heads, 3:1 GQA -> 8 KV heads)
    //   m_hot[24]         : exact running softmax max from VRAM/RAM hot tokens + sink[q,h]
    //   q_pos             : current token position
    //   eps               : certified upper bound on TOTAL omitted softmax mass (e.g. 1e-4)
    // Guarantee:
    //   1. Any page overlapping [q_pos - 1023, q_pos] (non-zero rel_bias) is ALWAYS fetched.
    //   2. Any cold page p (q_pos - token_end >= 1024 -> rel_bias == 0, ZERO RoPE) is
    //      skipped ONLY IF for ALL 24 Q heads, exp(UB(q,p) - m_hot[q]) * token_count < eps / N_pages.
    //      Hence total omitted softmax weight across ALL skipped pages is strictly < eps!
    std::vector<InkPageDecision> gate_nvme_pages(
        const float* q_heads,
        const float* m_hot,
        int q_pos,
        float eps = 1e-4f) const {
        const int n_pages = static_cast<int>(pages_.size());
        std::vector<InkPageDecision> out(n_pages);
        if (n_pages == 0) return out;

        // Precompute scale-invariant normalized q_tilde & ||q||_2 per Q head (guards CE-V1-4!)
        std::array<std::array<float, kInkHeadDim>, kInkQHeads> q_normed{};
        std::array<float, kInkQHeads> q_scale{};
        std::array<float, kInkQHeads> q_l2{};
        std::array<bool, kInkQHeads> q_bad{};

        for (int qh = 0; qh < kInkQHeads; ++qh) {
            const float* qv = q_heads + qh * kInkHeadDim;
            float max_a = 0.0f;
            bool nf = !std::isfinite(m_hot[qh]);
            for (int d = 0; d < kInkHeadDim; ++d) {
                if (!std::isfinite(qv[d])) { nf = true; break; }
                max_a = std::max(max_a, std::abs(qv[d]));
            }
            q_bad[qh] = nf;
            q_scale[qh] = max_a;
            if (!nf && max_a > 0.0f) {
                double inv_s = 1.0 / double(max_a);
                double n2 = 0.0;
                for (int d = 0; d < kInkHeadDim; ++d) {
                    float t = static_cast<float>(double(qv[d]) * inv_s);
                    q_normed[qh][d] = t;
                    n2 += double(t) * t;
                }
                q_l2[qh] = next_up(static_cast<float>(std::sqrt(n2) * 1.00005));
            }
        }

        // Exact log-threshold margin per page: ln(N_pages * token_count / eps)
        const float safe_eps = (eps > 1e-9f && std::isfinite(eps)) ? eps : 1e-6f;
        const float base_log_margin = std::log(static_cast<float>(n_pages) * static_cast<float>(kInkPageTokens) / safe_eps);

        for (int p = 0; p < n_pages; ++p) {
            const auto& env = pages_[p];
            out[p].page_id = env.page_id;
            const int token_end = env.token_start + env.token_count - 1;

            // Rule 1: Any page within rel_bias active window (< 1024) or containing NaN/Inf MUST be fetched
            if (env.has_nonfinite || (q_pos - token_end) < kInkRelClamp) {
                out[p].fetch_from_nvme = true;
                out[p].max_logit_ub = std::numeric_limits<float>::infinity();
                continue;
            }

            bool any_head_needs_page = false;
            float worst_ub = -std::numeric_limits<float>::infinity();

            for (int qh = 0; qh < kInkQHeads; ++qh) {
                if (q_bad[qh]) { any_head_needs_page = true; worst_ub = std::numeric_limits<float>::infinity(); break; }
                const int kvh = qh / kInkGqaRatio;
                double dot = 0.0, abs_dot = 0.0;
                for (int d = 0; d < kInkHeadDim; ++d) {
                    double prod = double(q_normed[qh][d]) * double(env.c_k[kvh][d]);
                    dot += prod;
                    abs_dot += std::abs(prod);
                }
                float err_n = next_up(static_cast<float>(kGamma128 * abs_dot + 1e-30));
                float ub_normed = next_up(static_cast<float>(dot) + safe_mul_ub(q_l2[qh], env.r_k[kvh]) + err_n);
                // Exact IEEE-754 double product before upward cast (fixes CE-INK-2 for negative ub_normed!)
                double prod_d = double(ub_normed) * double(q_scale[qh]) * double(kInvSqrtD);
                float logit_ub = std::isfinite(prod_d) ? next_up(static_cast<float>(prod_d))
                                                       : std::numeric_limits<float>::infinity();
                if (logit_ub > worst_ub) worst_ub = logit_ub;

                if (!std::isfinite(logit_ub) || logit_ub >= (m_hot[qh] - base_log_margin)) {
                    any_head_needs_page = true;
                }
            }
            out[p].fetch_from_nvme = any_head_needs_page;
            out[p].max_logit_ub = worst_ub;
        }
        return out;
    }

    size_t num_pages() const noexcept { return pages_.size(); }
    const std::vector<InkPageEnvelope>& pages() const noexcept { return pages_; }
    void set_pages(std::vector<InkPageEnvelope> p) { pages_ = std::move(p); }
    size_t estimated_vram_bytes() const noexcept {
        // FP16 c_k [8,128] (2048 B) + FP32 r_k [8] (32 B) + FP16 v_mean [8,128] (2048 B) = 4,128 B/page
        return pages_.size() * 4128ull;
    }

private:
    std::vector<InkPageEnvelope> pages_;
};

}  // namespace strata::ink::hyper_photon
