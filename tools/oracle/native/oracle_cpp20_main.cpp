// C11 + C++20 Native Oracle Self-Test & Parity Verification Binary.
#include "oracle_cpp20.hpp"

#include <cmath>
#include <cstdio>
#include <limits>
#include <random>
#include <vector>

int main() {
    std::mt19937_64 rng(20261225ULL);
    std::normal_distribution<double> nd(0.0, 1.0);
    auto rand_vec = [&](size_t n) {
        std::vector<double> v(n);
        for (double& x : v) x = nd(rng);
        return v;
    };

    // 1. C11 GSQ-RCO: fused RCO dot == dequant dot
    const size_t N = 256, G = 32, B = 32;
    auto w = rand_vec(N);
    auto x = rand_vec(N);
    std::vector<float> scales(N / G);
    std::vector<uint8_t> codes(N);
    std::vector<double> w_deq(N);
    if (strata_oracle_gsq4_quantize_f64(w.data(), N, G, B, scales.data(), codes.data()) != 0) return 1;
    if (strata_oracle_gsq4_dequantize_f64(scales.data(), codes.data(), N, G, B, w_deq.data()) != 0) return 2;
    double dot_std = 0.0;
    for (size_t i = 0; i < N; ++i) dot_std += w_deq[i] * x[i];
    const double dot_fused = strata_oracle_gsq4_vec_dot_fused_f64(scales.data(), codes.data(), x.data(), N, G, B);
    const double gsq_err = std::fabs(dot_std - dot_fused);

    // 2. C11 FlashAttention-4 tiled vs exact FP64
    const size_t TQ = 29, TK = 29, D = 16, DV = 16;
    auto q = rand_vec(TQ * D), k = rand_vec(TK * D), v = rand_vec(TK * DV);
    std::vector<double> out_exact(TQ * DV), out_fa4(TQ * DV);
    strata_oracle_attn_exact_f64(q.data(), k.data(), v.data(), out_exact.data(), TQ, TK, D, DV, true, 12, 30.0);
    strata_oracle_fa4_tiled_f64(q.data(), k.data(), v.data(), out_fa4.data(), TQ, TK, D, DV, 7, 5, true, 12, 30.0);
    double fa4_err = 0.0;
    for (size_t i = 0; i < TQ * DV; ++i) fa4_err = std::max(fa4_err, std::fabs(out_exact[i] - out_fa4[i]));

    // 3. C11 QSA top-k NaN/Inf guard + tie-breaking
    double qsa_scores[7] = {0.5, std::numeric_limits<double>::quiet_NaN(), 3.0, 3.0,
                            std::numeric_limits<double>::infinity(), 1.0, 3.0};
    int32_t qsa_idx[3] = {0, 0, 0};
    const size_t qsa_k = strata_oracle_qsa_topk_i32(qsa_scores, 7, 3, true, qsa_idx);
    const bool qsa_ok = (qsa_k == 3 && qsa_idx[0] == 2 && qsa_idx[1] == 3 && qsa_idx[2] == 6);

    // 4. C++20 Absorbed vs Unabsorbed MLA equivalence
    const size_t H = 4, T = 32, DN = 16, DR = 8, RKV = 12;
    auto qn = rand_vec(H * DN), qr = rand_vec(H * DR), ckv = rand_vec(T * RKV),
         kr = rand_vec(T * DR), wuk = rand_vec(H * DN * RKV);
    auto s_unabs = strata::oracle::mla_unabsorbed_scores(qn, qr, ckv, kr, wuk, H, T, DN, DR, RKV);
    auto s_abs = strata::oracle::mla_absorbed_scores(qn, qr, ckv, kr, wuk, H, T, DN, DR, RKV);
    double mla_err = 0.0;
    for (size_t i = 0; i < H * T; ++i) mla_err = std::max(mla_err, std::fabs(s_unabs[i] - s_abs[i]));

    // 5. C11 CHiPS rank-1 directional orthogonalization
    auto wc = rand_vec(32 * 32), r = rand_vec(32);
    std::vector<double> wo(32 * 32);
    strata_oracle_chips_orth_f64(wc.data(), r.data(), wo.data(), 32, 32);
    double chips_err = 0.0;
    for (size_t i = 0; i < 32; ++i) {
        double dot = 0.0;
        for (size_t c = 0; c < 32; ++c) dot += wo[i * 32 + c] * r[c];
        chips_err = std::max(chips_err, std::fabs(dot));
    }

    // 6. C++20 DFlash-2 / MTP greedy verify & mHC Sinkhorn doubly-stochastic check
    std::vector<double> tlog = rand_vec(5 * 16);
    std::vector<int32_t> draft(4);
    for (size_t i = 0; i < 4; ++i) {
        size_t best = 0;
        for (size_t j = 1; j < 16; ++j) if (tlog[i * 16 + j] > tlog[i * 16 + best]) best = j;
        draft[i] = static_cast<int32_t>(best);
    }
    auto dres = strata::oracle::verify_draft_greedy(draft, tlog, 16);
    auto mhc = strata::oracle::sinkhorn_knopp(rand_vec(16), 4);
    double mhc_err = 0.0;
    for (size_t i = 0; i < 4; ++i) {
        double rs = 0.0, cs = 0.0;
        for (size_t j = 0; j < 4; ++j) { rs += mhc[i * 4 + j]; cs += mhc[j * 4 + i]; }
        mhc_err = std::max({mhc_err, std::fabs(rs - 1.0), std::fabs(cs - 1.0)});
    }

    // 7. Total-O(1) Hierarchical KV (FP64 Cody-Waite @ 500M + log(m_r) attn + Dual Abstention + Julietta Cayley)
    std::vector<double> x_cw(32, 0.0), r_cw(32, 0.0), b_cw(32, 0.0);
    for (size_t i = 0; i < 32; i += 2) x_cw[i] = 1.0;
    double cw_rt_err = 0.0;
    strata_oracle_cody_waite_rope_f64(x_cw.data(), r_cw.data(), 32, 500000000LL, 1000000.0, +1);
    strata_oracle_cody_waite_rope_f64(r_cw.data(), b_cw.data(), 32, 500000000LL, 1000000.0, -1);
    for (size_t i = 0; i < 32; ++i) cw_rt_err = std::max(cw_rt_err, std::fabs(x_cw[i] - b_cw[i]));

    std::vector<double> qm(16), ka(16), va(16), kb(16), vb(16);
    for (size_t i = 0; i < 16; ++i) { qm[i] = nd(rng); ka[i] = nd(rng); va[i] = nd(rng); kb[i] = nd(rng); vb[i] = nd(rng); }
    std::vector<double> k_exp(5 * 16), v_exp(5 * 16), m_exp(5, 1.0), o_exp(16);
    for (size_t s = 0; s < 4; ++s) { std::copy(ka.begin(), ka.end(), k_exp.begin() + s * 16); std::copy(va.begin(), va.end(), v_exp.begin() + s * 16); }
    std::copy(kb.begin(), kb.end(), k_exp.begin() + 4 * 16); std::copy(vb.begin(), vb.end(), v_exp.begin() + 4 * 16);
    strata_oracle_mass_corrected_attn_f64(qm.data(), k_exp.data(), v_exp.data(), m_exp.data(), o_exp.data(), 5, 16);
    std::vector<double> k_mrg(2 * 16), v_mrg(2 * 16), m_mrg{4.0, 1.0}, o_mrg(16);
    std::copy(ka.begin(), ka.end(), k_mrg.begin()); std::copy(kb.begin(), kb.end(), k_mrg.begin() + 16);
    std::copy(va.begin(), va.end(), v_mrg.begin()); std::copy(vb.begin(), vb.end(), v_mrg.begin() + 16);
    strata_oracle_mass_corrected_attn_f64(qm.data(), k_mrg.data(), v_mrg.data(), m_mrg.data(), o_mrg.data(), 2, 16);
    double mass_err = 0.0;
    for (size_t i = 0; i < 16; ++i) mass_err = std::max(mass_err, std::fabs(o_exp[i] - o_mrg[i]));

    double cx0 = 0.6, cx1 = 0.8;
    for (int i = 0; i < 500; ++i) strata_oracle_cayley_rotate_f64(&cx0, &cx1, 0.13);
    const double cayley_err = std::fabs(std::hypot(cx0, cx1) - 1.0);
    std::vector<double> anc(3 * 8, 0.0);
    anc[0] = 1.0; anc[9] = 1.0; anc[18] = 1.0;
    const std::vector<uint8_t> m_all{1, 1, 1}, m_rev{1, 0, 1};
    const auto da_hit = strata::oracle::dual_abstention_recall(std::span<const double>(anc.data() + 8, 8), anc, m_all, 8);
    const auto da_rev = strata::oracle::dual_abstention_recall(std::span<const double>(anc.data() + 8, 8), anc, m_rev, 8);
    const bool o1kv_ok = (cw_rt_err < 1e-12) && (mass_err < 1e-12) && (cayley_err < 1e-12) && !da_hit.abstained && da_rev.abstained;

    const bool ok = (gsq_err < 1e-12) && (fa4_err < 1e-12) && qsa_ok &&
                    (mla_err < 1e-11) && (chips_err < 1e-12) &&
                    (dres.num_accepted == 4) && (mhc_err < 1e-6) && o1kv_ok;
    std::printf(
        "C11+C++20 Oracle: %s | gsq_err=%.2e fa4_err=%.2e mla_err=%.2e chips_err=%.2e mhc_err=%.2e o1kv(cw=%.2e,mass=%.2e,cayley=%.2e) qsa=%s\n",
        ok ? "PASS" : "FAIL", gsq_err, fa4_err, mla_err, chips_err, mhc_err, cw_rt_err, mass_err, cayley_err, qsa_ok ? "ok" : "fail");
    return ok ? 0 : 1;
}
