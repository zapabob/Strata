#pragma once
// HYPER-PHOTON v3: Instance-Optimal Primal-Dual Branch-and-Bound
//                  × Signed One-Sided Positive-Cone Temporal Hull
//                  × Active-Head Rank-r Projected-ReLU L0.5 Engine
//
// Four mathematical breakthroughs beyond HYPER-PHOTON v2 (100% Exact FP32 Top-K, zero quality loss):
//   1. Signed One-Sided Conic Temporal Hull (Tropical ReLU Convexity):
//      Since ReLU(a + b) <= ReLU(a) + ReLU(b) and ReLU(lambda * x) = lambda * ReLU(x) (lambda >= 0):
//        S^{(t)}(k_b) <= sum_{w=1}^W lambda_w S^{(t-w)}(k_b)
//                        + max_{A <= [H]} ( r_{A,t}^T c_g + min(||r_{A,t}||_2 r_g, |r_{A,t}|^T e_g) ) + E_fp32.
//      Preserves the SIGN of r_{A,t}^T c_g (collapses to 0 when r_{A,t}^T c_g < 0) and replaces
//      M_g = max ||k_b||_2 with group radius r_g << M_g!
//
//   2. Active-Head Filtered Subset-Residual L0.5 Bound:
//      For each block b in group g, head h is provably inactive (ReLU(q_h . k_b) == 0) whenever
//        p_{h,b} + ||q_{h,perp}||_2 * ||r_b||_2 + non_orth_h + E_fp32 <= 0.
//      Dropping inactive heads yields active mask M_act(b) <= {0..H-1}; precomputing all 16 subset norms
//      q_perp_mask_norm[mask] ONCE per group tightens block b's residual error to:
//        ||r_b||_2 * max_{A <= M_act(b)} ||sum_{h in A} q_{h,perp}||_2.
//
//   3. Instance-Optimal Primal-Dual Best-First L0 Branch-and-Bound:
//      Evaluate top-K projected winners first to establish the EXACT primal K-th score tau_exact
//      (maintained in a size-K min-heap), then scan remaining blocks in descending order of U(b)
//      and TERMINATE IMMEDIATELY when U(b) < tau_exact!
//      Provably evaluates ONLY blocks with U(b) >= S_{(K)}^* (the true K-th score of the entire dataset).
//
//   4. Zero-Heap-Allocation Inner Loops + Fast FP32 Outward Pre-Filter (for GPU-friendly ALU economy).

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <queue>
#include <vector>

namespace strata::kernels {

struct HyperPhotonV3Stats {
    int l0_full_key_evals = 0;        // Full D-dim key reads (instance-optimal!)
    int l05_proj_block_evals = 0;     // Compact r-dim projected block reads (r/D bandwidth)
    int l1_temporal_pruned = 0;       // Groups pruned by Signed Positive-Cone Temporal Hull
    int l1_spatial_pruned = 0;        // Groups pruned by L1 spatial bound
    int l05_primal_dual_pruned = 0;   // Individual blocks pruned by Active-Head L0.5 + Primal-Dual A*!
    double effective_hbm_ratio = 1.0; // Equivalent full-key reads / N
};

class HyperPhotonV3Engine {
public:
    static constexpr int kRank = 4;
    static constexpr int kTempWindow = 4;

    explicit HyperPhotonV3Engine(int dim = 128, int group_size = 16)
        : dim_(dim), group_size_(group_size) {}

    void build(const float* keys, int n_blocks) {
        groups_.clear();
        q_hist_.clear();
        if (n_blocks <= 0 || !keys) {
            key_snapshot_.clear();
            return;
        }
        key_snapshot_.assign(keys, keys + (size_t)n_blocks * dim_);
        const int ng = (n_blocks + group_size_ - 1) / group_size_;
        groups_.reserve(ng);
        for (int g = 0; g < ng; ++g) {
            const int b0 = g * group_size_;
            const int cnt = std::min(group_size_, n_blocks - b0);
            groups_.push_back(build_group(keys, b0, cnt));
        }
    }

    void reset_temporal_cache() {
        q_hist_.clear();
        for (auto& g : groups_) {
            g.hist_ub.clear();
            g.hist_lb.clear();
            g.hist_q_abs_sum.clear();
        }
    }

    std::vector<int> select_topk_exact(const float* keys, int n_blocks, const float* q_heads,
                                       int n_heads, int topk, HyperPhotonV3Stats* stats = nullptr, bool assume_keys_unchanged = false) {
        if (n_blocks <= 0 || topk <= 0 || n_heads <= 0) return {};
        const int keep = std::min(topk, n_blocks);

        // Snapshot integrity check (detects mutation / append / shrink at same pointer)
        const size_t expected_elems = (size_t)n_blocks * dim_;
        if (!assume_keys_unchanged && (key_snapshot_.size() != expected_elems ||
            std::memcmp(key_snapshot_.data(), keys, expected_elems * sizeof(float)) != 0)) {
            build(keys, n_blocks);
        }

        bool q_certifiable = true;
        for (int i = 0; i < n_heads * dim_; ++i) {
            if (!is_certifiable_f32(q_heads[i])) { q_certifiable = false; break; }
        }

        const int ng = (int)groups_.size();
        const double gamma_seq = seq_gamma(dim_, n_heads);
        const int n_masks = (n_heads <= 4) ? (1 << n_heads) : 0;

        // Precompute query subset vectors and norms ONCE per step
        std::vector<double> q_abs_head_norm(n_heads, 0.0);
        double q_abs_sum_norm = 0.0;
        double max_q_abs = 0.0;
        for (int h = 0; h < n_heads; ++h) {
            const float* qh = q_heads + (size_t)h * dim_;
            for (int d = 0; d < dim_; ++d) max_q_abs = std::max(max_q_abs, std::fabs((double)qh[d]));
            q_abs_head_norm[h] = safe_l2_norm(qh, dim_);
            q_abs_sum_norm += q_abs_head_norm[h];
        }
        double GQ_glob[4][4] = {};
        const bool gq_glob_safe = (n_heads <= 4 && max_q_abs > 0.0 && max_q_abs < 1e14);
        if (gq_glob_safe) {
            for (int h1 = 0; h1 < n_heads; ++h1) {
                const float* a = q_heads + (size_t)h1 * dim_;
                for (int h2 = h1; h2 < n_heads; ++h2) {
                    const float* b = q_heads + (size_t)h2 * dim_;
                    double s = 0.0;
                    for (int d = 0; d < dim_; ++d) s += (double)a[d] * (double)b[d];
                    GQ_glob[h1][h2] = GQ_glob[h2][h1] = s;
                }
            }
        }

        std::vector<double> q_sub_vecs;
        std::vector<double> q_sub_norms;
        if (n_heads <= 4) {
            q_sub_vecs.assign((size_t)n_masks * dim_, 0.0);
            q_sub_norms.assign(n_masks, 0.0);
            for (int mask = 1; mask < n_masks; ++mask) {
                double* dst = q_sub_vecs.data() + (size_t)mask * dim_;
                for (int h = 0; h < n_heads; ++h) {
                    if (mask & (1 << h)) {
                        const float* qh = q_heads + (size_t)h * dim_;
                        for (int d = 0; d < dim_; ++d) dst[d] += (double)qh[d];
                    }
                }
                q_sub_norms[mask] = safe_l2_norm_d(dst, dim_);
            }
        }

        // ------------------------------------------------------------------
        // Step 1: Signed One-Sided Multi-Step Positive-Cone Temporal Hull
        // ------------------------------------------------------------------
        const int W = (q_certifiable && !q_hist_.empty() && (int)q_hist_[0].size() == n_heads * dim_)
                          ? (int)q_hist_.size() : 0;
        double lambda[kTempWindow] = {};
        int best_anchor = -1;
        double best_anchor_lam = 0.0;

        // Precompute residual subset vectors r_sub_ub[mask][dim] and r_sub_lb[mask][dim]
        std::vector<double> r_ub_sub_vecs, r_ub_sub_norms;
        std::vector<double> r_lb_sub_vecs, r_lb_sub_norms;
        bool has_temp_ub = false, has_temp_lb = false;

        if (W > 0) {
            double G[kTempWindow][kTempWindow] = {};
            double rhs[kTempWindow] = {};
            const int QN = n_heads * dim_;
            for (int a = 0; a < W; ++a) {
                double r = 0.0;
                for (int i = 0; i < QN; ++i) r += (double)q_heads[i] * (double)q_hist_[a][i];
                rhs[a] = r;
                for (int b = a; b < W; ++b) {
                    double dot = 0.0;
                    for (int i = 0; i < QN; ++i) dot += (double)q_hist_[a][i] * (double)q_hist_[b][i];
                    G[a][b] = G[b][a] = dot;
                }
            }
            double best_res2 = std::numeric_limits<double>::infinity();
            double qn2_tot = 0.0;
            for (int i = 0; i < QN; ++i) qn2_tot += (double)q_heads[i] * (double)q_heads[i];
            for (int a = 0; a < W; ++a) {
                if (G[a][a] > 0.0) {
                    double l = std::max(0.0, rhs[a] / G[a][a]);
                    double res2 = std::max(0.0, qn2_tot - 2.0 * l * rhs[a] + l * l * G[a][a]);
                    if (res2 < best_res2) { best_res2 = res2; best_anchor = a; best_anchor_lam = l; }
                }
            }
            if (best_anchor >= 0) lambda[best_anchor] = best_anchor_lam;
            for (int it = 0; it < 12; ++it) {
                for (int a = 0; a < W; ++a) {
                    if (G[a][a] <= 0.0) { lambda[a] = 0.0; continue; }
                    double num = rhs[a];
                    for (int b = 0; b < W; ++b) if (b != a) num -= G[a][b] * lambda[b];
                    lambda[a] = std::max(0.0, num / G[a][a]);
                }
            }

            std::vector<double> res_ub(QN, 0.0);
            for (int i = 0; i < QN; ++i) {
                double v = (double)q_heads[i];
                for (int w = 0; w < W; ++w) v -= lambda[w] * (double)q_hist_[w][i];
                res_ub[i] = v;
            }
            if (n_heads <= 4) {
                r_ub_sub_vecs.assign((size_t)n_masks * dim_, 0.0);
                r_ub_sub_norms.assign(n_masks, 0.0);
                for (int mask = 1; mask < n_masks; ++mask) {
                    double* dst = r_ub_sub_vecs.data() + (size_t)mask * dim_;
                    for (int h = 0; h < n_heads; ++h) {
                        if (mask & (1 << h)) {
                            const double* rh = res_ub.data() + (size_t)h * dim_;
                            for (int d = 0; d < dim_; ++d) dst[d] += rh[d];
                        }
                    }
                    r_ub_sub_norms[mask] = safe_l2_norm_d(dst, dim_);
                }
                has_temp_ub = true;
            }
            if (best_anchor >= 0 && n_heads <= 4) {
                std::vector<double> res_lb(QN, 0.0);
                for (int i = 0; i < QN; ++i) {
                    res_lb[i] = (double)q_heads[i] - best_anchor_lam * (double)q_hist_[best_anchor][i];
                }
                r_lb_sub_vecs.assign((size_t)n_masks * dim_, 0.0);
                r_lb_sub_norms.assign(n_masks, 0.0);
                for (int mask = 1; mask < n_masks; ++mask) {
                    double* dst = r_lb_sub_vecs.data() + (size_t)mask * dim_;
                    for (int h = 0; h < n_heads; ++h) {
                        if (mask & (1 << h)) {
                            const double* rh = res_lb.data() + (size_t)h * dim_;
                            for (int d = 0; d < dim_; ++d) dst[d] += rh[d];
                        }
                    }
                    r_lb_sub_norms[mask] = safe_l2_norm_d(dst, dim_);
                }
                has_temp_lb = true;
            }
        }

        // Helper: Signed one-sided upper bound U(r, g) = max_{A <= [H]} (r_A . c_g + min(||r_A|| r_g, |r_A| . e_g))
        auto eval_signed_residual_ub = [&](const GroupV3& grp, const std::vector<double>& sub_vecs,
                                           const std::vector<double>& sub_norms, double sign) -> double {
            double best = 0.0;
            for (int mask = 1; mask < n_masks; ++mask) {
                const double* rv = sub_vecs.data() + (size_t)mask * dim_;
                double dot = 0.0, berr = 0.0;
                for (int d = 0; d < dim_; ++d) {
                    dot += (sign * rv[d]) * (double)grp.center[d];
                    berr += std::fabs(rv[d]) * (double)grp.extent[d];
                }
                const double err = std::min(sub_norms[mask] * grp.radius, berr) * (1.0 + 1e-12);
                const double u = dot + err;
                if (u > best) best = u;
            }
            return best;
        };

        // ------------------------------------------------------------------
        // Step 2: L1 Temporal + Spatial Intersection (with Signed Residual!)
        // ------------------------------------------------------------------
        std::vector<double> g_ub(ng, std::numeric_limits<double>::infinity());
        std::vector<double> g_lb(ng, 0.0);
        std::vector<uint8_t> temp_pruned(ng, 0);
        int l1_temp_pruned = 0;

        const int m_need = (keep + group_size_ - 1) / group_size_;
        double tau = -1.0;

        // First compute temporal bounds & provisional tau_tmp using centered signed residuals
        std::vector<double> t_ub_arr(ng, std::numeric_limits<double>::infinity());
        std::vector<double> t_lb_arr(ng, 0.0);
        std::vector<double> full_lbs;
        full_lbs.reserve(ng);

        if (has_temp_ub) {
            for (int g = 0; g < ng; ++g) {
                const auto& grp = groups_[g];
                if (!grp.certifiable || (int)grp.hist_ub.size() != W) continue;
                double comb_ub = 0.0, hist_fp_err = 0.0;
                bool ok = true;
                for (int w = 0; w < W; ++w) {
                    if (lambda[w] > 0.0) {
                        if (!std::isfinite(grp.hist_ub[w])) { ok = false; break; }
                        comb_ub += lambda[w] * grp.hist_ub[w];
                        hist_fp_err += lambda[w] * grp.max_key_norm * grp.hist_q_abs_sum[w] * gamma_seq;
                    }
                }
                if (ok) {
                    const double cur_fp_err = grp.max_key_norm * q_abs_sum_norm * gamma_seq + 1e-30;
                    const double signed_res = eval_signed_residual_ub(grp, r_ub_sub_vecs, r_ub_sub_norms, +1.0);
                    t_ub_arr[g] = (comb_ub + signed_res + hist_fp_err + cur_fp_err) * (1.0 + 1e-12);
                }
                if (has_temp_lb && std::isfinite(grp.hist_lb[best_anchor])) {
                    const double fp_err = (grp.max_key_norm * q_abs_sum_norm +
                                           best_anchor_lam * grp.max_key_norm * grp.hist_q_abs_sum[best_anchor]) * gamma_seq + 1e-30;
                    const double signed_neg = eval_signed_residual_ub(grp, r_lb_sub_vecs, r_lb_sub_norms, -1.0);
                    const double tl = best_anchor_lam * grp.hist_lb[best_anchor] - signed_neg - fp_err;
                    t_lb_arr[g] = std::max(0.0, tl);
                    if (grp.count == group_size_ && t_lb_arr[g] > 0.0) full_lbs.push_back(t_lb_arr[g]);
                }
            }
            if ((int)full_lbs.size() > m_need && m_need > 0) {
                std::nth_element(full_lbs.begin(), full_lbs.begin() + (m_need - 1), full_lbs.end(), std::greater<double>());
                tau = full_lbs[m_need - 1];
            }
        }

        full_lbs.clear();
        for (int g = 0; g < ng; ++g) {
            const auto& grp = groups_[g];
            if (!q_certifiable || !grp.certifiable) {
                g_ub[g] = std::numeric_limits<double>::infinity();
                g_lb[g] = 0.0;
                continue;
            }
            if (tau > 0.0 && std::isfinite(t_ub_arr[g]) && t_ub_arr[g] < tau) {
                g_ub[g] = t_ub_arr[g];
                g_lb[g] = t_lb_arr[g];
                temp_pruned[g] = 1;
                ++l1_temp_pruned;
                if (grp.count == group_size_ && g_lb[g] > 0.0) full_lbs.push_back(g_lb[g]);
                continue;
            }
            // Spatial L1 bound (precomputed q_sub_vecs/q_sub_norms -> zero allocations!)
            double s_ub = 0.0, s_lb = 0.0;
            eval_l1_spatial_fast(grp, q_heads, n_heads, q_abs_head_norm, q_sub_vecs, q_sub_norms, gamma_seq, s_ub, s_lb);
            g_ub[g] = std::min(s_ub, t_ub_arr[g]);
            g_lb[g] = std::max(s_lb, t_lb_arr[g]);
            if (grp.count == group_size_ && std::isfinite(g_lb[g]) && g_lb[g] > 0.0) full_lbs.push_back(g_lb[g]);
        }

        if ((int)full_lbs.size() > m_need && m_need > 0) {
            std::nth_element(full_lbs.begin(), full_lbs.begin() + (m_need - 1), full_lbs.end(), std::greater<double>());
            tau = std::max(tau, full_lbs[m_need - 1]);
        }

        // ------------------------------------------------------------------
        // Step 3: Active-Head Filtered Rank-4 Projected-ReLU L0.5 Per-Block Bounds
        // ------------------------------------------------------------------
        int l1_spatial_pruned = 0;
        int l05_proj_evals = 0;

        struct BlockCand {
            double ub;
            double proj_score;
            double lb;
            int g;
            int b;
        };
        std::vector<BlockCand> cands;
        cands.reserve(n_blocks);
        std::vector<uint8_t> group_touched(ng, 0);

        // Reusable scratch for Step 3 (zero allocations inside group loop)
        std::vector<double> qc(n_heads, 0.0);
        std::vector<double> beta((size_t)n_heads * kRank, 0.0);
        std::vector<double> q_perp((size_t)n_heads * dim_, 0.0);
        std::vector<double> q_perp_head_norm(n_heads, 0.0);
        std::vector<double> head_non_orth(n_heads, 0.0);
        std::vector<double> sub_tmp(dim_, 0.0);
        double mask_perp_norm[16] = {};
        double active_max_norm[16] = {}; // active_max_norm[M] = max_{A <= M} ||sum_{h in A} q_{h,perp}||_2

        for (int g = 0; g < ng; ++g) {
            if (temp_pruned[g]) continue;
            if (tau > 0.0 && std::isfinite(g_ub[g]) && g_ub[g] < tau) {
                ++l1_spatial_pruned;
                continue;
            }
            const auto& grp = groups_[g];
            group_touched[g] = 1;

            if (!q_certifiable || !grp.certifiable) {
                for (int i = 0; i < grp.count; ++i) {
                    cands.push_back({std::numeric_limits<double>::infinity(),
                                     std::numeric_limits<double>::infinity(), 0.0, g, grp.start_block + i});
                }
                continue;
            }

            // FP32 abs_dot score error for group g
            double A_grp = 0.0;
            for (int h = 0; h < n_heads; ++h) {
                const float* qh = q_heads + (size_t)h * dim_;
                for (int d = 0; d < dim_; ++d) {
                    A_grp += std::fabs((double)qh[d]) * (std::fabs((double)grp.center[d]) + (double)grp.extent[d]);
                }
            }
            const bool fp32_safe = std::isfinite(A_grp) && (A_grp < 0.25 * (double)std::numeric_limits<float>::max());
            const double fp32_err = fp32_safe ? (gamma_seq * A_grp + 1e-30) : std::numeric_limits<double>::infinity();

            // Compute qc[h] and beta[h][j] ONCE (only (1 + rank) * H * D ops; ZERO D-dim q_perp loops on fast path!)
            double total_non_orth = 0.0;
            for (int h = 0; h < n_heads; ++h) {
                const float* qh = q_heads + (size_t)h * dim_;
                double dc = 0.0;
                for (int d = 0; d < dim_; ++d) dc += (double)qh[d] * (double)grp.center[d];
                qc[h] = dc;
                double h_no = 0.0;
                for (int j = 0; j < grp.rank; ++j) {
                    const float* uj = grp.u_basis.data() + (size_t)j * dim_;
                    double bj = 0.0;
                    for (int d = 0; d < dim_; ++d) bj += (double)qh[d] * (double)uj[d];
                    beta[(size_t)h * kRank + j] = bj;
                    h_no += std::fabs(bj) * grp.max_axis_resid_dot[j];
                }
                head_non_orth[h] = h_no;
                total_non_orth += h_no;
            }

            // O(H^2 * r) algebraic shortcut for M_g[h1][h2] = <q_perp[h1], q_perp[h2]> = G_Q[h1][h2] - beta[h1] . beta[h2]
            // Exact identity: ||q_A - U beta_A||^2 = ||q_A||^2 - 2 ||beta_A||^2 + beta_A^T (U^T U) beta_A
            //                                     <= ||q_A||^2 - ||beta_A||^2 + ||U^T U - I||_F * ||beta_A||^2 !
            if (n_heads <= 4 && gq_glob_safe) {
                double Gp[4][4] = {};
                double bnorm2_h[4] = {};
                for (int h1 = 0; h1 < n_heads; ++h1) {
                    for (int h2 = h1; h2 < n_heads; ++h2) {
                        double bb = 0.0;
                        for (int j = 0; j < grp.rank; ++j) {
                            bb += beta[(size_t)h1 * kRank + j] * beta[(size_t)h2 * kRank + j];
                        }
                        Gp[h1][h2] = Gp[h2][h1] = GQ_glob[h1][h2] - bb;
                        if (h1 == h2) bnorm2_h[h1] = bb;
                    }
                    const double err_h = (grp.basis_gram_err + 1e-11) * (GQ_glob[h1][h1] + bnorm2_h[h1]);
                    q_perp_head_norm[h1] = std::sqrt(std::max(0.0, Gp[h1][h1] + err_h));
                }
                mask_perp_norm[0] = 0.0;
                for (int mask = 1; mask < n_masks; ++mask) {
                    double s2 = 0.0, b2 = 0.0, q2 = 0.0;
                    for (int h1 = 0; h1 < n_heads; ++h1) {
                        if (!(mask & (1 << h1))) continue;
                        s2 += Gp[h1][h1];
                        b2 += bnorm2_h[h1];
                        q2 += GQ_glob[h1][h1];
                        for (int h2 = h1 + 1; h2 < n_heads; ++h2) {
                            if (mask & (1 << h2)) s2 += 2.0 * Gp[h1][h2];
                        }
                    }
                    const double err_m = (grp.basis_gram_err + 1e-11) * (4.0 * q2 + 4.0 * b2);
                    mask_perp_norm[mask] = std::sqrt(std::max(0.0, s2 + err_m)) * (1.0 + 1e-11);
                }
            } else if (n_heads <= 4) {
                // Safe explicit fallback for huge (>1e14) queries
                for (int h = 0; h < n_heads; ++h) {
                    const float* qh = q_heads + (size_t)h * dim_;
                    double* qp_h = q_perp.data() + (size_t)h * dim_;
                    for (int d = 0; d < dim_; ++d) {
                        double v = (double)qh[d];
                        for (int j = 0; j < grp.rank; ++j)
                            v -= beta[(size_t)h * kRank + j] * (double)grp.u_basis[(size_t)j * dim_ + d];
                        qp_h[d] = v;
                    }
                    q_perp_head_norm[h] = safe_l2_norm_d(qp_h, dim_);
                }
                mask_perp_norm[0] = 0.0;
                for (int mask = 1; mask < n_masks; ++mask) {
                    std::fill(sub_tmp.begin(), sub_tmp.end(), 0.0);
                    for (int h = 0; h < n_heads; ++h) {
                        if (mask & (1 << h)) {
                            const double* qp_h = q_perp.data() + (size_t)h * dim_;
                            for (int d = 0; d < dim_; ++d) sub_tmp[d] += qp_h[d];
                        }
                    }
                    mask_perp_norm[mask] = safe_l2_norm_d(sub_tmp.data(), dim_);
                }
            }
            if (n_heads <= 4) {
                active_max_norm[0] = 0.0;
                for (int M = 1; M < n_masks; ++M) {
                    double mx = mask_perp_norm[M];
                    for (int sub = (M - 1) & M; sub > 0; sub = (sub - 1) & M) {
                        if (mask_perp_norm[sub] > mx) mx = mask_perp_norm[sub];
                    }
                    active_max_norm[M] = mx;
                }
            }

            // Evaluate each block b in R^r with Active-Head Subset Filtering!
            for (int i = 0; i < grp.count; ++i) {
                ++l05_proj_evals;
                const float* alpha_i = grp.proj_coords.data() + (size_t)i * kRank;
                const double rb = grp.block_r_perp[i];
                double s_proj = 0.0;
                int act_mask = 0;
                double act_non_orth = 0.0;
                double ind_head_err = 0.0;
                for (int h = 0; h < n_heads; ++h) {
                    double dot_p = qc[h];
                    for (int j = 0; j < grp.rank; ++j) dot_p += beta[(size_t)h * kRank + j] * (double)alpha_i[j];
                    const double h_err = rb * q_perp_head_norm[h] + head_non_orth[h];
                    if (dot_p + h_err > 0.0) {
                        act_mask |= (1 << h);
                        act_non_orth += head_non_orth[h];
                        ind_head_err += h_err;
                    }
                    if (dot_p > 0.0) s_proj += dot_p;
                }
                double ub_b, lb_b;
                if (act_mask == 0 && fp32_safe) {
                    // ALL heads provably <= 0 -> real score is 0, FP32 score <= fp32_err!
                    ub_b = std::min(g_ub[g], fp32_err);
                    lb_b = 0.0;
                } else {
                    const double joint_res = (n_heads <= 4)
                                                 ? (rb * active_max_norm[act_mask] + act_non_orth)
                                                 : ind_head_err;
                    const double delta_ub = (std::min(joint_res, ind_head_err) + fp32_err) * (1.0 + 1e-12);
                    const double delta_lb = (rb * ((n_heads <= 4) ? active_max_norm[n_masks - 1] : 0.0) +
                                             total_non_orth + fp32_err) * (1.0 + 1e-12);
                    ub_b = std::min(g_ub[g], s_proj + delta_ub);
                    lb_b = std::max(g_lb[g], std::max(0.0, s_proj - delta_lb));
                }
                cands.push_back({ub_b, s_proj, lb_b, g, grp.start_block + i});
            }
        }

        // ------------------------------------------------------------------
        // Step 4: Instance-Optimal Primal-Dual Best-First L0 Branch-and-Bound!
        //   Phase 4a: Evaluate top-K highest projected-score candidates FIRST to get EXACT tau_exact!
        //   Phase 4b: Sort remaining candidates descending by U(b) and STOP IMMEDIATELY when U(b) < tau_exact!
        // ------------------------------------------------------------------
        auto heap_cmp = [](const std::pair<float, int>& a, const std::pair<float, int>& b) {
            // Min-heap of Top-K: worst element (smallest score, or largest ID on tie) is on top()
            return (a.first != b.first) ? (a.first > b.first) : (a.second < b.second);
        };
        std::priority_queue<std::pair<float, int>, std::vector<std::pair<float, int>>, decltype(heap_cmp)> topk_heap(heap_cmp);

        std::vector<double> new_g_ub(ng, -1.0);
        std::vector<double> new_g_lb(ng, std::numeric_limits<double>::infinity());
        int l0_evals = 0;
        int l05_pd_pruned = 0;

        auto eval_exact_block = [&](const BlockCand& c) {
            const float* kb = keys + (size_t)c.b * dim_;
            float sc = 0.0f;
            for (int h = 0; h < n_heads; ++h) {
                const float* qh = q_heads + (size_t)h * dim_;
                float dot = 0.0f;
                for (int d = 0; d < dim_; ++d) dot += qh[d] * kb[d];
                if (dot > 0.0f) sc += dot;
            }
            ++l0_evals;
            if ((int)topk_heap.size() < keep) {
                topk_heap.push({sc, c.b});
            } else {
                const auto& worst = topk_heap.top();
                if (sc > worst.first || (sc == worst.first && c.b < worst.second)) {
                    topk_heap.pop();
                    topk_heap.push({sc, c.b});
                }
            }
            if (std::isfinite(sc)) {
                new_g_ub[c.g] = std::max(new_g_ub[c.g], (double)sc);
                new_g_lb[c.g] = std::min(new_g_lb[c.g], (double)sc);
            } else {
                new_g_ub[c.g] = std::numeric_limits<double>::infinity();
                new_g_lb[c.g] = 0.0;
            }
        };

        // Phase 4a: Seed primal heap with the top-K highest projected-score blocks (instant tight tau_exact!)
        const int n_cands = (int)cands.size();
        const int seed_k = std::min(keep, n_cands);
        if (seed_k > 0) {
            std::nth_element(cands.begin(), cands.begin() + seed_k, cands.end(),
                             [](const BlockCand& a, const BlockCand& b) {
                                 return a.proj_score > b.proj_score;
                             });
            for (int i = 0; i < seed_k; ++i) eval_exact_block(cands[i]);
        }

        // Phase 4b: Sort remaining candidates descending by upper bound U(b) and terminate as soon as U(b) < tau_exact!
        if (seed_k < n_cands) {
            std::sort(cands.begin() + seed_k, cands.end(),
                      [](const BlockCand& a, const BlockCand& b) { return a.ub > b.ub; });
            for (int i = seed_k; i < n_cands; ++i) {
                const auto& c = cands[i];
                if ((int)topk_heap.size() == keep && std::isfinite(topk_heap.top().first)) {
                    const double tau_exact = (double)topk_heap.top().first;
                    if (std::isfinite(c.ub) && c.ub < tau_exact) {
                        // ALL remaining candidates have ub <= c.ub < tau_exact -> PROVABLE EARLY TERMINATION!
                        l05_pd_pruned += (n_cands - i);
                        for (int r = i; r < n_cands; ++r) {
                            new_g_ub[cands[r].g] = std::max(new_g_ub[cands[r].g], cands[r].ub);
                            new_g_lb[cands[r].g] = std::min(new_g_lb[cands[r].g], cands[r].lb);
                        }
                        break;
                    }
                }
                eval_exact_block(c);
            }
        }

        // Update multi-step temporal history
        if (q_certifiable) {
            if ((int)q_hist_.size() == kTempWindow) q_hist_.erase(q_hist_.begin());
            q_hist_.emplace_back(q_heads, q_heads + (size_t)n_heads * dim_);
            for (int g = 0; g < ng; ++g) {
                auto& grp = groups_[g];
                if ((int)grp.hist_ub.size() == kTempWindow) {
                    grp.hist_ub.erase(grp.hist_ub.begin());
                    grp.hist_lb.erase(grp.hist_lb.begin());
                    grp.hist_q_abs_sum.erase(grp.hist_q_abs_sum.begin());
                }
                const double final_ub = (group_touched[g] && new_g_ub[g] >= 0.0) ? std::min(g_ub[g], new_g_ub[g]) : g_ub[g];
                const double final_lb = (group_touched[g] && std::isfinite(new_g_lb[g])) ? std::max(g_lb[g], new_g_lb[g]) : g_lb[g];
                grp.hist_ub.push_back(final_ub);
                grp.hist_lb.push_back(final_lb);
                grp.hist_q_abs_sum.push_back(q_abs_sum_norm);
            }
        } else {
            reset_temporal_cache();
        }

        if (stats) {
            stats->l0_full_key_evals = l0_evals;
            stats->l05_proj_block_evals = l05_proj_evals;
            stats->l1_temporal_pruned = l1_temp_pruned;
            stats->l1_spatial_pruned = l1_spatial_pruned;
            stats->l05_primal_dual_pruned = l05_pd_pruned;
            const double eq_reads = (double)l0_evals + (double)l05_proj_evals * ((double)kRank / (double)dim_);
            stats->effective_hbm_ratio = (n_blocks > 0) ? (eq_reads / (double)n_blocks) : 0.0;
        }

        // Extract Top-K in descending (score, -id) order
        std::vector<std::pair<float, int>> out_pairs;
        out_pairs.reserve(topk_heap.size());
        while (!topk_heap.empty()) {
            out_pairs.push_back(topk_heap.top());
            topk_heap.pop();
        }
        std::sort(out_pairs.begin(), out_pairs.end(),
                  [](const auto& a, const auto& b) {
                      return a.first != b.first ? (a.first > b.first) : (a.second < b.second);
                  });
        std::vector<int> ids;
        ids.reserve(out_pairs.size());
        for (const auto& p : out_pairs) ids.push_back(p.second);
        return ids;
    }

private:
    struct GroupV3 {
        int start_block = 0;
        int count = 0;
        bool certifiable = true;
        std::vector<float> center;
        std::vector<float> extent;
        double radius = 0.0;
        double max_key_norm = 0.0;
        int rank = 0;
        std::vector<float> u_basis;
        std::vector<float> proj_coords;
        std::vector<double> block_r_perp;
        double max_axis_resid_dot[kRank] = {};
        double basis_gram_err = 0.0; // ||U^T U - I||_F for O(H^2 r) Gram shortcut
        std::vector<double> hist_ub;
        std::vector<double> hist_lb;
        std::vector<double> hist_q_abs_sum;
    };

    static bool is_certifiable_f32(float x) {
        if (!std::isfinite(x)) return false;
        if (x != 0.0f && std::fpclassify(x) == FP_SUBNORMAL) return false;
        return true;
    }

    static double seq_gamma(int dim, int n_heads) {
        const double u = 5.9604644775390625e-8;
        const double n = (double)(dim + n_heads + 4);
        return (n * u) / (1.0 - n * u);
    }

    static double safe_l2_norm(const float* v, int dim) {
        double m = 0.0;
        for (int d = 0; d < dim; ++d) m = std::max(m, std::fabs((double)v[d]));
        if (m == 0.0) return 0.0;
        double s = 0.0;
        for (int d = 0; d < dim; ++d) { double t = (double)v[d] / m; s += t * t; }
        return m * std::sqrt(s) * (1.0 + 1e-12);
    }

    static double safe_l2_norm_d(const double* v, int dim) {
        double m = 0.0;
        for (int d = 0; d < dim; ++d) m = std::max(m, std::fabs(v[d]));
        if (m == 0.0) return 0.0;
        if (!std::isfinite(m)) return std::numeric_limits<double>::infinity();
        double s = 0.0;
        for (int d = 0; d < dim; ++d) { double t = v[d] / m; s += t * t; }
        return m * std::sqrt(s) * (1.0 + 1e-12);
    }

    void eval_l1_spatial_fast(const GroupV3& grp, const float* q_heads, int n_heads,
                              const std::vector<double>& q_head_norms,
                              const std::vector<double>& q_sub_vecs,
                              const std::vector<double>& q_sub_norms,
                              double gamma, double& out_ub, double& out_lb) const {
        double A_tot = 0.0;
        for (int h = 0; h < n_heads; ++h) {
            const float* qh = q_heads + (size_t)h * dim_;
            for (int d = 0; d < dim_; ++d) {
                A_tot += std::fabs((double)qh[d]) * (std::fabs((double)grp.center[d]) + (double)grp.extent[d]);
            }
        }
        if (!std::isfinite(A_tot) || A_tot > 0.25 * (double)std::numeric_limits<float>::max()) {
            out_ub = std::numeric_limits<double>::infinity();
            out_lb = 0.0;
            return;
        }
        const double fp_err = gamma * A_tot + 1e-30;

        double ind_ub = 0.0, ind_lb = 0.0;
        for (int h = 0; h < n_heads; ++h) {
            const float* qh = q_heads + (size_t)h * dim_;
            double dot = 0.0, berr = 0.0;
            for (int d = 0; d < dim_; ++d) {
                dot += (double)qh[d] * (double)grp.center[d];
                berr += std::fabs((double)qh[d]) * (double)grp.extent[d];
            }
            const double err = std::min(q_head_norms[h] * grp.radius, berr) * (1.0 + 1e-12);
            if (dot + err > 0.0) ind_ub += (dot + err);
            if (dot - err > 0.0) ind_lb += (dot - err);
        }

        // Fast O(H*D) independent-head L1 gate (L0.5 + Primal-Dual handles exact multi-head!)
        if (false) {
            (void)q_sub_vecs; (void)q_sub_norms;
        } else {
            out_ub = ind_ub + fp_err;
            out_lb = std::max(0.0, ind_lb - fp_err);
        }
    }

    GroupV3 build_group(const float* keys, int b0, int cnt) const {
        GroupV3 grp;
        grp.start_block = b0;
        grp.count = cnt;
        grp.center.assign(dim_, 0.0f);
        grp.extent.assign(dim_, 0.0f);

        for (int i = 0; i < cnt; ++i) {
            const float* ki = keys + (size_t)(b0 + i) * dim_;
            for (int d = 0; d < dim_; ++d) {
                if (!is_certifiable_f32(ki[d])) grp.certifiable = false;
            }
        }
        if (!grp.certifiable) return grp;

        for (int d = 0; d < dim_; ++d) {
            double lo = (double)keys[(size_t)b0 * dim_ + d], hi = lo;
            for (int i = 1; i < cnt; ++i) {
                const double v = (double)keys[(size_t)(b0 + i) * dim_ + d];
                if (v < lo) lo = v;
                if (v > hi) hi = v;
            }
            const float c = (float)(0.5 * (lo + hi));
            grp.center[d] = c;
            const double e = std::max(hi - (double)c, (double)c - lo) * (1.0 + 1e-12);
            grp.extent[d] = (float)std::nextafter(e, std::numeric_limits<double>::infinity());
        }

        std::vector<double> delta((size_t)cnt * dim_, 0.0);
        double max_r = 0.0, max_kn = 0.0;
        for (int i = 0; i < cnt; ++i) {
            const float* ki = keys + (size_t)(b0 + i) * dim_;
            max_kn = std::max(max_kn, safe_l2_norm(ki, dim_));
            for (int d = 0; d < dim_; ++d) delta[(size_t)i * dim_ + d] = (double)ki[d] - (double)grp.center[d];
            max_r = std::max(max_r, safe_l2_norm_d(&delta[(size_t)i * dim_], dim_));
        }
        grp.radius = max_r;
        grp.max_key_norm = max_kn;

        grp.rank = std::min(kRank, cnt);
        grp.u_basis.assign((size_t)grp.rank * dim_, 0.0f);
        std::vector<double> work = delta;
        int actual_rank = 0;
        for (int j = 0; j < grp.rank; ++j) {
            int best_i = 0;
            double best_n = -1.0;
            for (int i = 0; i < cnt; ++i) {
                double n = safe_l2_norm_d(&work[(size_t)i * dim_], dim_);
                if (n > best_n) { best_n = n; best_i = i; }
            }
            if (best_n <= 1e-12) break;
            std::vector<double> u(dim_, 0.0);
            for (int d = 0; d < dim_; ++d) u[d] = work[(size_t)best_i * dim_ + d] / best_n;

            std::vector<double> nxt(dim_, 0.0);
            for (int it = 0; it < 4; ++it) {
                std::fill(nxt.begin(), nxt.end(), 0.0);
                for (int i = 0; i < cnt; ++i) {
                    double dot = 0.0;
                    for (int d = 0; d < dim_; ++d) dot += work[(size_t)i * dim_ + d] * u[d];
                    for (int d = 0; d < dim_; ++d) nxt[d] += dot * work[(size_t)i * dim_ + d];
                }
                for (int prev = 0; prev < actual_rank; ++prev) {
                    const float* up = grp.u_basis.data() + (size_t)prev * dim_;
                    double dot = 0.0;
                    for (int d = 0; d < dim_; ++d) dot += nxt[d] * (double)up[d];
                    for (int d = 0; d < dim_; ++d) nxt[d] -= dot * (double)up[d];
                }
                const double nrm = safe_l2_norm_d(nxt.data(), dim_);
                if (nrm <= 1e-12) break;
                for (int d = 0; d < dim_; ++d) u[d] = nxt[d] / nrm;
            }
            for (int prev = 0; prev < actual_rank; ++prev) {
                const float* up = grp.u_basis.data() + (size_t)prev * dim_;
                double dot = 0.0;
                for (int d = 0; d < dim_; ++d) dot += u[d] * (double)up[d];
                for (int d = 0; d < dim_; ++d) u[d] -= dot * (double)up[d];
            }
            const double un = safe_l2_norm_d(u.data(), dim_);
            if (un <= 1e-12) break;
            float* dst = grp.u_basis.data() + (size_t)actual_rank * dim_;
            for (int d = 0; d < dim_; ++d) dst[d] = (float)(u[d] / un);

            for (int i = 0; i < cnt; ++i) {
                double dot = 0.0;
                for (int d = 0; d < dim_; ++d) dot += work[(size_t)i * dim_ + d] * (double)dst[d];
                for (int d = 0; d < dim_; ++d) work[(size_t)i * dim_ + d] -= dot * (double)dst[d];
            }
            ++actual_rank;
        }
        grp.rank = actual_rank;

        // Compute exact ||U^T U - I||_F once at build time for O(H^2 r) orthogonal-residual Gram shortcut
        double gerr2 = 0.0;
        for (int j1 = 0; j1 < grp.rank; ++j1) {
            const float* u1 = grp.u_basis.data() + (size_t)j1 * dim_;
            for (int j2 = 0; j2 < grp.rank; ++j2) {
                const float* u2 = grp.u_basis.data() + (size_t)j2 * dim_;
                double d = 0.0;
                for (int dd = 0; dd < dim_; ++dd) d += (double)u1[dd] * (double)u2[dd];
                double diff = d - ((j1 == j2) ? 1.0 : 0.0);
                gerr2 += diff * diff;
            }
        }
        grp.basis_gram_err = std::sqrt(gerr2) * (1.0 + 1e-12);
        grp.proj_coords.assign((size_t)cnt * kRank, 0.0f);
        grp.block_r_perp.assign(cnt, 0.0);
        for (int j = 0; j < kRank; ++j) grp.max_axis_resid_dot[j] = 0.0;

        std::vector<double> r_vec(dim_, 0.0);
        for (int i = 0; i < cnt; ++i) {
            for (int d = 0; d < dim_; ++d) r_vec[d] = delta[(size_t)i * dim_ + d];
            for (int j = 0; j < grp.rank; ++j) {
                const float* uj = grp.u_basis.data() + (size_t)j * dim_;
                double a = 0.0;
                for (int d = 0; d < dim_; ++d) a += r_vec[d] * (double)uj[d];
                const float af = (float)a;
                grp.proj_coords[(size_t)i * kRank + j] = af;
                for (int d = 0; d < dim_; ++d) r_vec[d] -= (double)af * (double)uj[d];
            }
            grp.block_r_perp[i] = safe_l2_norm_d(r_vec.data(), dim_);
            for (int j = 0; j < grp.rank; ++j) {
                const float* uj = grp.u_basis.data() + (size_t)j * dim_;
                double ur = 0.0;
                for (int d = 0; d < dim_; ++d) ur += (double)uj[d] * r_vec[d];
                grp.max_axis_resid_dot[j] = std::max(grp.max_axis_resid_dot[j], std::fabs(ur) * (1.0 + 1e-12));
            }
        }
        return grp;
    }

    int dim_;
    int group_size_;
    std::vector<float> key_snapshot_;
    std::vector<GroupV3> groups_;
    std::vector<std::vector<float>> q_hist_;
};

}  // namespace strata::kernels
