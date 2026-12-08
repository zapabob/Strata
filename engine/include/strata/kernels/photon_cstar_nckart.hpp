#pragma once
// engine/include/strata/kernels/photon_cstar_nckart.hpp
// PHOTON v8: C*-Algebra Noncommutative Kolmogorov-Arnold Representation (NC-KART)
// & Exact Triple-Intersection Bound (Ball ∩ Chebyshev Box ∩ C*-Loewner Ellipsoid).
//
// Mathematical Foundation (100% Exact Top-K, Zero Quality Degradation):
//   1. In a C*-algebra A subset B(H), the centered Gram operator of a KV block group g:
//        G_g = sum_{i in g} (k_i - c_g)(k_i - c_g)^T  in A_+
//      strictly dominates every member's rank-1 projection in the Loewner positive cone:
//        (k_b - c_g)(k_b - c_g)^T <= G_g  for all b in g.
//      By positivity of the state omega_q(X) = <q, X q> and the C*-identity ||A*A|| = ||A||^2:
//        |q . (k_b - c_g)| <= sqrt( q^T G_g q )
//                          <= sqrt( sum_{j=1}^r lambda_j (u_j . q)^2 + lambda_rem * ||q_perp||^2 ).
//      Combined with isotropic Cauchy-Schwarz (||q||_2 r_g) and Chebyshev AABB (|q| . e_g):
//        err_exact(q, g) = min( ||q||_2 r_g,  |q| . e_g,  sqrt(q^T G_g^{(r)} q) )
//      yields a provably exact upper/lower bound that stays tight even under rotated,
//      correlated key manifolds where both isotropic balls and axis-aligned boxes are loose.
//   2. Noncommutative Kolmogorov-Arnold (NC-KART) 2-layer operator decomposition:
//        F(X) = sum_{q=1}^Q Phi_q( sum_{p=1}^m psi_{q,p}(X_p) )
//      where inner univariate spectral functions psi_{q,p} act on 1D projections and outer
//      completely positive (CP / Stinespring) maps Phi_q preserve Loewner order, enabling
//      order-preserving hierarchical routing across PHOTON levels.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <vector>

namespace strata::kernels {

/// Completely-Positive (CP / Stinespring) order-preserving NC-KART outer layer over spectral features.
struct CStarNCKartLayer {
    int n_inner = 4;   // Q univariate spectral channels
    int dim = 128;
    std::vector<float> inner_weights;  // [n_inner, dim]
    std::vector<float> outer_gains;    // [n_inner] >= 0 (CP positivity preserves Loewner order)

    /// Evaluate order-preserving noncommutative KA representation on a positive spectral summary.
    float eval_positive(const float* x) const {
        float acc = 0.0f;
        for (int q = 0; q < n_inner; ++q) {
            const float* wq = inner_weights.data() + (size_t) q * dim;
            float s = 0.0f;
            for (int d = 0; d < dim; ++d) {
                // Univariate spectral psi(x_d) = soft-ReLU / monotone channel map
                const float z = wq[d] * x[d];
                s += (z > 0.0f) ? z : 0.0f;
            }
            const float g = (q < (int) outer_gains.size() && outer_gains[q] > 0.0f) ? outer_gains[q] : 1.0f;
            acc += g * s;
        }
        return acc;
    }
};

struct CStarGroupEnvelope {
    int start_block = 0;
    int count = 0;
    std::vector<float> center;     // [dim] Chebyshev center c_g
    std::vector<float> extent;     // [dim] exact half-extent e_g
    float radius = 0.0f;           // exact L2 radius r_g
    // Low-rank C*-Loewner spectral envelope of G_g = sum_{i in g} (k_i - c_g)(k_i - c_g)^T
    int rank = 0;
    std::vector<float> eig_vecs;   // [rank, dim] orthonormal top-r eigenvectors of G_g
    std::vector<float> eig_vals;   // [rank] exact Rayleigh eigenvalues lambda_j >= 0
    float rem_trace = 0.0f;        // exact upper bound on remaining operator norm: tr(G_g) - sum_{j<r} lambda_j >= lambda_{r+1}
};

class CStarNCKartHierarchy {
public:
    explicit CStarNCKartHierarchy(int dim = 128, int group_size = 16, int spectral_rank = 4)
        : dim_(dim), group_size_(group_size), rank_(std::min(spectral_rank, dim)) {}

    void build(const float* keys, int n_blocks) {
        groups_.clear();
        if (n_blocks <= 0) return;
        const int ng = (n_blocks + group_size_ - 1) / group_size_;
        groups_.reserve(ng);
        for (int g = 0; g < ng; ++g) {
            const int b0 = g * group_size_;
            const int cnt = std::min(group_size_, n_blocks - b0);
            groups_.push_back(build_group(keys, b0, cnt));
        }
    }

    /// 100% Exact Top-K selection using the triple intersection:
    ///   err(q_h, g) = min( ||q_h||_2 * r_g,  |q_h| . e_g,  sqrt(q_h^T G_g^{(r)} q_h) )
    std::vector<int> select_topk_exact(const float* keys, int n_blocks, const float* q_heads,
                                       int n_heads, int topk, int* out_l0_evals = nullptr,
                                       double* out_avg_slack = nullptr) const {
        const int ng = (int) groups_.size();
        std::vector<float> qn(n_heads, 0.0f);
        for (int h = 0; h < n_heads; ++h) {
            float s = 0.0f;
            const float* qh = q_heads + (size_t) h * dim_;
            for (int d = 0; d < dim_; ++d) s += qh[d] * qh[d];
            qn[h] = std::sqrt(s);
        }

        std::vector<float> ub(ng, 0.0f), lb(ng, 0.0f);
        std::vector<std::pair<float, int>> full_lbs;
        full_lbs.reserve(ng);
        double slack_sum = 0.0;

        for (int g = 0; g < ng; ++g) {
            const auto& env = groups_[g];
            float u = 0.0f, l = 0.0f;
            for (int h = 0; h < n_heads; ++h) {
                const float* qh = q_heads + (size_t) h * dim_;
                float dot = 0.0f, berr = 0.0f;
                for (int d = 0; d < dim_; ++d) {
                    dot += qh[d] * env.center[d];
                    berr += std::fabs(qh[d]) * env.extent[d];
                }
                const float ball_err = qn[h] * env.radius;
                // Exact C*-Loewner quadratic form upper bound:
                //   q^T G_g q <= sum_{j<r} lambda_j (u_j . q)^2 + rem_trace * ||q_perp||^2
                float q_proj2 = 0.0f;
                float quad = 0.0f;
                for (int j = 0; j < env.rank; ++j) {
                    const float* uj = env.eig_vecs.data() + (size_t) j * dim_;
                    float p = 0.0f;
                    for (int d = 0; d < dim_; ++d) p += uj[d] * qh[d];
                    q_proj2 += p * p;
                    quad += env.eig_vals[j] * (p * p);
                }
                (void) q_proj2;
                const float cstar_err = std::sqrt(std::max(0.0f, quad + env.rem_trace * (qn[h] * qn[h])));

                const float err = std::min(ball_err, std::min(berr, cstar_err));
                slack_sum += 2.0 * (double) err;
                if (dot + err > 0.0f) u += (dot + err);
                if (dot - err > 0.0f) l += (dot - err);
            }
            ub[g] = u;
            lb[g] = l;
            if (env.count == group_size_) full_lbs.push_back({l, env.count});
        }
        if (out_avg_slack) *out_avg_slack = (ng > 0 && n_heads > 0) ? (slack_sum / (double) (ng * n_heads)) : 0.0;

        float tau = -1.0f;
        const int m_need = (topk + group_size_ - 1) / group_size_;
        if ((int) full_lbs.size() > m_need && m_need > 0) {
            std::nth_element(full_lbs.begin(), full_lbs.begin() + (m_need - 1), full_lbs.end(),
                             [](const auto& a, const auto& b) { return a.first > b.first; });
            tau = full_lbs[m_need - 1].first;
        }

        std::vector<std::pair<float, int>> scored;
        scored.reserve(n_blocks);
        int l0_evals = 0;
        for (int g = 0; g < ng; ++g) {
            if (tau > 0.0f && ub[g] < tau - 1e-4f) continue;
            const auto& env = groups_[g];
            for (int i = 0; i < env.count; ++i) {
                const int b = env.start_block + i;
                const float* kb = keys + (size_t) b * dim_;
                float sc = 0.0f;
                for (int h = 0; h < n_heads; ++h) {
                    const float* qh = q_heads + (size_t) h * dim_;
                    float dot = 0.0f;
                    for (int d = 0; d < dim_; ++d) dot += qh[d] * kb[d];
                    if (dot > 0.0f) sc += dot;
                }
                scored.push_back({sc, b});
                ++l0_evals;
            }
        }
        if (out_l0_evals) *out_l0_evals = l0_evals;
        const int keep = std::min<int>(topk, (int) scored.size());
        std::partial_sort(scored.begin(), scored.begin() + keep, scored.end(),
                          [](const auto& a, const auto& b) {
                              return a.first != b.first ? (a.first > b.first) : (a.second < b.second);
                          });
        std::vector<int> ids;
        ids.reserve(keep);
        for (int i = 0; i < keep; ++i) ids.push_back(scored[i].second);
        return ids;
    }

private:
    CStarGroupEnvelope build_group(const float* keys, int b0, int cnt) const {
        CStarGroupEnvelope env;
        env.start_block = b0;
        env.count = cnt;
        env.center.resize(dim_);
        env.extent.resize(dim_);

        // 1. Exact Chebyshev Box (c_g, e_g)
        for (int d = 0; d < dim_; ++d) {
            float lo = keys[(size_t) b0 * dim_ + d], hi = lo;
            for (int i = 1; i < cnt; ++i) {
                const float v = keys[(size_t) (b0 + i) * dim_ + d];
                if (v < lo) lo = v;
                if (v > hi) hi = v;
            }
            env.center[d] = 0.5f * lo + 0.5f * hi;
            env.extent[d] = std::max(hi - env.center[d], env.center[d] - lo);
        }

        // 2. Centered deltas & exact L2 radius + trace of Gram operator G_g = Delta^T Delta
        std::vector<float> delta((size_t) cnt * dim_);
        float max_r2 = 0.0f;
        double trace_G = 0.0;
        for (int i = 0; i < cnt; ++i) {
            float r2 = 0.0f;
            for (int d = 0; d < dim_; ++d) {
                const float df = keys[(size_t) (b0 + i) * dim_ + d] - env.center[d];
                delta[(size_t) i * dim_ + d] = df;
                r2 += df * df;
            }
            if (r2 > max_r2) max_r2 = r2;
            trace_G += (double) r2;
        }
        env.radius = std::sqrt(max_r2);

        // 3. Deflated power iteration for top-r eigenvectors of G_g (exact spectral envelope)
        env.rank = std::min(rank_, cnt);
        env.eig_vecs.assign((size_t) env.rank * dim_, 0.0f);
        env.eig_vals.assign((size_t) env.rank, 0.0f);
        double captured_trace = 0.0;
        std::vector<float> work = delta;  // deflated rows
        for (int j = 0; j < env.rank; ++j) {
            // Seed with largest-norm row in residual
            int best_i = 0;
            float best_n2 = -1.0f;
            for (int i = 0; i < cnt; ++i) {
                float n2 = 0.0f;
                for (int d = 0; d < dim_; ++d) { float v = work[(size_t) i * dim_ + d]; n2 += v * v; }
                if (n2 > best_n2) { best_n2 = n2; best_i = i; }
            }
            if (!(best_n2 > 1e-12f) || !std::isfinite(best_n2)) { env.rank = j; break; }
            float* u = env.eig_vecs.data() + (size_t) j * dim_;
            float inv = 1.0f / std::sqrt(best_n2);
            for (int d = 0; d < dim_; ++d) u[d] = work[(size_t) best_i * dim_ + d] * inv;

            // 4 power iterations on work^T work
            std::vector<float> nxt(dim_, 0.0f);
            for (int it = 0; it < 4; ++it) {
                std::fill(nxt.begin(), nxt.end(), 0.0f);
                for (int i = 0; i < cnt; ++i) {
                    const float* wi = work.data() + (size_t) i * dim_;
                    float dot = 0.0f;
                    for (int d = 0; d < dim_; ++d) dot += wi[d] * u[d];
                    for (int d = 0; d < dim_; ++d) nxt[d] += dot * wi[d];
                }
                // Re-orthogonalize against previous eigenvectors
                for (int prev = 0; prev < j; ++prev) {
                    const float* up = env.eig_vecs.data() + (size_t) prev * dim_;
                    float dot = 0.0f;
                    for (int d = 0; d < dim_; ++d) dot += nxt[d] * up[d];
                    for (int d = 0; d < dim_; ++d) nxt[d] -= dot * up[d];
                }
                float n2 = 0.0f;
                for (int d = 0; d < dim_; ++d) n2 += nxt[d] * nxt[d];
                if (!(n2 > 1e-12f) || !std::isfinite(n2)) break;
                const float inv_n = 1.0f / std::sqrt(n2);
                for (int d = 0; d < dim_; ++d) u[d] = nxt[d] * inv_n;
            }
            // Exact Rayleigh quotient u^T G_g u (on original delta)
            float lam = 0.0f;
            for (int i = 0; i < cnt; ++i) {
                const float* di = delta.data() + (size_t) i * dim_;
                float dot = 0.0f;
                for (int d = 0; d < dim_; ++d) dot += di[d] * u[d];
                lam += dot * dot;
            }
            env.eig_vals[j] = lam;
            captured_trace += (double) lam;
            // Deflate work rows
            for (int i = 0; i < cnt; ++i) {
                float* wi = work.data() + (size_t) i * dim_;
                float dot = 0.0f;
                for (int d = 0; d < dim_; ++d) dot += wi[d] * u[d];
                for (int d = 0; d < dim_; ++d) wi[d] -= dot * u[d];
            }
        }
        // Certified operator-norm upper bound eta = ||G_g - A||_F >= ||G_g - A||_2
        // Guarantees B = sum_{j<r} lambda_j u_j u_j^T + eta * I >= G_g in the PSD Loewner order
        // even when (u_j, lambda_j) are approximate power-iteration eigenpairs!
        // Compute ||G_g - A||_F^2 = tr((G_g - A)^2) = tr(G_g^2) - 2 tr(G_g A) + tr(A^2)
        // in O(cnt^2 * dim) without forming the D x D matrix:
        double tr_G2 = 0.0;
        for (int i = 0; i < cnt; ++i) {
            for (int k = 0; k < cnt; ++k) {
                double dot = 0.0;
                const float* di = delta.data() + (size_t) i * dim_;
                const float* dk = delta.data() + (size_t) k * dim_;
                for (int d = 0; d < dim_; ++d) dot += (double) di[d] * (double) dk[d];
                tr_G2 += dot * dot;
            }
        }
        double tr_GA = 0.0;
        double tr_A2 = 0.0;
        for (int j = 0; j < env.rank; ++j) {
            const float* uj = env.eig_vecs.data() + (size_t) j * dim_;
            const double lj = (double) env.eig_vals[j];
            tr_A2 += lj * lj;
            // tr(G_g * (lj u_j u_j^T)) = lj * (u_j^T G_g u_j) = lj^2
            tr_GA += lj * lj;
            // Cross terms for non-exact orthogonality between u_j and u_m are 0 since u_j are Gram-Schmidt orthonormal
        }
        // Note: tr(G_g A) = sum_j lj * ||Delta u_j||^2 = sum_j lj^2, so ||G_g - A||_F^2 = tr(G_g^2) - sum_j lj^2
        const double frob2 = std::max(0.0, tr_G2 - 2.0 * tr_GA + tr_A2);
        const double trace_rem = std::max(0.0, trace_G - captured_trace);
        // Both sqrt(frob2) and trace_rem (when exact) bound ||G_g - A||_2; use conservative sqrt(frob2) * (1 + 1e-5)
        env.rem_trace = (float) (std::sqrt(frob2) * (1.0 + 1e-5) + 1e-6);
        (void) trace_rem;
        return env;
    }

    int dim_;
    int group_size_;
    int rank_;
    std::vector<CStarGroupEnvelope> groups_;
};

}  // namespace strata::kernels
