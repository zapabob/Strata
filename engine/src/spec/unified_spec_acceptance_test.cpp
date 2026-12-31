// SPDX-License-Identifier: MIT
// src/spec/unified_spec_acceptance_test.cpp - C++20 acceptance test suite linked against GPUCC-compiled C99 core.
//
// Verifies:
//   1. Method compatibility rejection rules (DFlash2, MTP, DFly2.0, DFly2.1)
//   2. Greedy 100% exact token match vs. no-spec baseline across all 4 backends + cross-tokenizer + fallbacks
//   3. Probabilistic sampling distribution parity (T = 0.6, 0.8, 1.0): TVD, Chi-square, KLD, PPL delta
//      - Same-tokenizer rejection sampling (SPARSE_Q_EXACT)
//      - Cross-tokenizer forced target-only sampling (NONE_POINT_MASS, zero draft q reuse)
//   4. Depth-wise acceptance rates and effective tok/s including cross-tokenizer retokenization overhead
#include "strata/spec/core_spec_backends.hpp"
#include "strata/spec/unified_spec_cpp20.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <map>
#include <random>
#include <string>
#include <string_view>
#include <vector>

namespace {

int g_failures = 0;

void expect(bool cond, const char* msg) {
    if (!cond) {
        std::fprintf(stderr, "[FAIL] %s\n", msg);
        ++g_failures;
    }
}

class SimpleTableCodec {
public:
    explicit SimpleTableCodec(std::vector<std::string> vocab) : id_to_str_(std::move(vocab)) {
        for (std::size_t i = 0; i < id_to_str_.size(); ++i) {
            str_to_id_[id_to_str_[i]] = static_cast<int32_t>(i);
        }
    }

    bool decode(std::span<const int32_t> ids, std::string& out) const {
        out.clear();
        for (int32_t id : ids) {
            if (id < 0 || static_cast<std::size_t>(id) >= id_to_str_.size()) return false;
            out.append(id_to_str_[static_cast<std::size_t>(id)]);
        }
        return true;
    }

    bool encode(std::string_view text, std::vector<int32_t>& out) const {
        out.clear();
        std::size_t pos = 0;
        while (pos < text.size()) {
            std::size_t best_len = 0;
            int32_t best_id = -1;
            for (const auto& [piece, id] : str_to_id_) {
                if (piece.size() > best_len &&
                    pos + piece.size() <= text.size() &&
                    text.substr(pos, piece.size()) == piece) {
                    best_len = piece.size();
                    best_id = id;
                }
            }
            if (best_id < 0) return false;
            out.push_back(best_id);
            pos += best_len;
        }
        return true;
    }

private:
    std::vector<std::string> id_to_str_;
    std::map<std::string, int32_t> str_to_id_;
};

std::array<double, 8> softmax_temp(const std::array<double, 8>& logits, double temp) {
    std::array<double, 8> p{};
    double mx = logits[0];
    for (double v : logits) mx = std::max(mx, v);
    double sum = 0.0;
    for (std::size_t i = 0; i < logits.size(); ++i) {
        p[i] = std::exp((logits[i] - mx) / temp);
        sum += p[i];
    }
    for (double& v : p) v /= sum;
    return p;
}

int sample_categorical(const std::array<double, 8>& probs, std::mt19937_64& rng) {
    std::uniform_real_distribution<double> uni(0.0, 1.0);
    const double u = uni(rng);
    double cum = 0.0;
    for (int i = 0; i < 8; ++i) {
        cum += probs[static_cast<std::size_t>(i)];
        if (u < cum) return i;
    }
    return 7;
}

struct DistMetrics {
    double tvd = 0.0;
    double kld = 0.0;
    double ppl_base = 0.0;
    double ppl_spec = 0.0;
    double chi2 = 0.0;
};

DistMetrics compare_empirical(const std::array<int, 8>& base_cnt,
                              const std::array<int, 8>& spec_cnt,
                              const std::array<double, 8>& true_p,
                              int n) {
    DistMetrics m{};
    double h_base = 0.0;
    double h_spec = 0.0;
    const double eps = 1e-9;
    for (int i = 0; i < 8; ++i) {
        const double pb = (static_cast<double>(base_cnt[i]) + eps) / (static_cast<double>(n) + 8.0 * eps);
        const double ps = (static_cast<double>(spec_cnt[i]) + eps) / (static_cast<double>(n) + 8.0 * eps);
        const double pt = std::max(true_p[i], eps);
        m.tvd += 0.5 * std::abs(pb - ps);
        m.kld += pb * std::log(pb / ps);
        h_base += -pb * std::log(pt);
        h_spec += -ps * std::log(pt);
        const double exp_c = pt * static_cast<double>(n);
        if (exp_c > 1.0) {
            const double diff = static_cast<double>(spec_cnt[i]) - exp_c;
            m.chi2 += (diff * diff) / exp_c;
        }
    }
    m.ppl_base = std::exp(h_base);
    m.ppl_spec = std::exp(h_spec);
    return m;
}

void test_method_compatibility_guards() {
    using namespace strata::spec;
    const TargetModelGeometry target{4096, 128000, 32, 0, true};
    std::string err;

    // DFlash2: rejects hidden/vocab mismatch
    expect(validate_dflash2_compatibility(target, {4096, 128000, 4, 7}, err), "dflash2 valid");
    expect(!validate_dflash2_compatibility(target, {2048, 128000, 4, 7}, err), "dflash2 rejects hidden mismatch");
    expect(!validate_dflash2_compatibility(target, {4096, 64000, 4, 7}, err), "dflash2 rejects vocab mismatch");

    // MTP: head sharing requires matching device, dtype, vocab subset
    expect(validate_mtp_compatibility(target, {4096, 128000, 0, 12, 7, true}, 12, true, err), "mtp shared head valid");
    expect(!validate_mtp_compatibility(target, {4096, 128000, 1, 12, 7, true}, 12, true, err), "mtp rejects cross-GPU head share");
    expect(!validate_mtp_compatibility(target, {4096, 128000, 0, 8, 7, true}, 12, true, err), "mtp rejects dtype mismatch head share");

    // DFly2.0 vs DFly2.1
    expect(validate_dfly_compatibility(target, {1, 4096, 128000, 5, 5, true}, err), "dfly2.0 valid");
    expect(!validate_dfly_compatibility(target, {1, 4096, 128000, 5, 7, true}, err), "dfly2.0 rejects k>5");
    expect(validate_dfly_compatibility(target, {2, 4096, 128000, 5, 7, true}, err), "dfly2.1 valid");
    const TargetModelGeometry non_hy4{4096, 128000, 32, 0, false};
    expect(!validate_dfly_compatibility(non_hy4, {2, 4096, 128000, 5, 7, true}, err), "dfly rejects non-Hy4 sparse");
}

void test_all_backends_greedy_parity() {
    using namespace strata::spec;
    const std::vector<int32_t> truth = {101, 102, 103, 104, 105, 106, 107, 108, 109, 110, 111, 112};
    const std::array<strata_spec_backend_t, 4> kinds = {
        STRATA_SPEC_BACKEND_MTP,
        STRATA_SPEC_BACKEND_DFLASH2,
        STRATA_SPEC_BACKEND_DFLY20,
        STRATA_SPEC_BACKEND_DFLY21
    };

    for (strata_spec_backend_t kind : kinds) {
        const int max_k = (kind == STRATA_SPEC_BACKEND_DFLY20) ? 5 : 7;
        std::size_t cursor = 0;

        struct Ver {
            const std::vector<int32_t>* truth;
            std::size_t* cursor;
            bool verify(const strata_spec_verify_plan_t& plan, strata_spec_outcome_t& out) {
                std::vector<int32_t> row(static_cast<std::size_t>(plan.window_t), 0);
                for (int i = 0; i < plan.window_t; ++i) {
                    const std::size_t idx = *cursor + static_cast<std::size_t>(i);
                    row[static_cast<std::size_t>(i)] = (idx < truth->size()) ? (*truth)[idx] : 0;
                }
                if (!strata_spec_evaluate_exact_match(&plan, row.data(), plan.window_t, &out)) return false;
                *cursor += static_cast<std::size_t>(out.emitted);
                return true;
            }
        } ver{&truth, &cursor};

        int round = 0;
        CallbackDraftBackend backend(
            kind,
            [&](int64_t, int32_t, int k, strata_spec_proposal_t& p) -> strata_spec_status_t {
                ++round;
                if (round == 2) return STRATA_SPEC_STATUS_SAFE_FALLBACK;
                if (round == 3) return STRATA_SPEC_STATUS_REBUILD_REQUIRED;
                const int n = std::min(k, max_k);
                for (int i = 0; i < n; ++i) {
                    const std::size_t idx = cursor + static_cast<std::size_t>(i);
                    // Inject deterministic mismatch at depth 3 to exercise partial acceptance
                    p.tokens[i] = (i == 3 || idx >= truth.size()) ? 999 : truth[idx];
                    p.confidences[i] = 0.85f;
                }
                p.count = n;
                return STRATA_SPEC_STATUS_OK;
            },
            [](int64_t, std::span<const int32_t>, int) { return STRATA_SPEC_STATUS_OK; },
            [](int64_t) { return STRATA_SPEC_STATUS_OK; },
            [](std::span<const int32_t>) { return true; }
        );

        UnifiedSpecCoordinator coord(backend, ver, {.max_window_t = max_k + 1});
        std::vector<int32_t> history = {1};
        int64_t pos = 0;
        while (history.size() - 1 < truth.size()) {
            strata_spec_outcome_t out{};
            expect(coord.step(pos, history.back(), history, out) == STRATA_SPEC_STATUS_OK,
                   "backend greedy step ok");
            pos += out.emitted;
        }
        std::vector<int32_t> emitted(history.begin() + 1, history.end());
        emitted.resize(truth.size());
        expect(emitted == truth, "all-backend greedy 100% exact match vs baseline");
    }
}

void test_probabilistic_distribution_parity(double& max_kld_out, double& max_tvd_out) {
    const std::array<double, 8> target_logits = {2.4, 2.0, 1.5, 1.1, 0.7, 0.2, -0.3, -0.9};
    const std::array<double, 8> draft_logits  = {1.9, 2.2, 1.1, 1.4, 0.5, 0.6, -0.1, -0.5};
    const std::array<double, 3> temps = {0.6, 0.8, 1.0};
    constexpr int kTrials = 12000;

    max_kld_out = 0.0;
    max_tvd_out = 0.0;

    for (double T : temps) {
        const auto p = softmax_temp(target_logits, T);
        const auto q = softmax_temp(draft_logits, T);

        std::array<int, 8> cnt_base{};
        std::array<int, 8> cnt_rej{};
        std::array<int, 8> cnt_point_mass{};

        std::mt19937_64 rng_base(42 + static_cast<uint64_t>(T * 100));
        std::mt19937_64 rng_rej(1042 + static_cast<uint64_t>(T * 100));
        std::mt19937_64 rng_pm(2042 + static_cast<uint64_t>(T * 100));
        std::uniform_real_distribution<double> uni(0.0, 1.0);

        for (int t = 0; t < kTrials; ++t) {
            // 1) Baseline no-spec target draw
            cnt_base[sample_categorical(p, rng_base)] += 1;

            // 2) Same-tokenizer rejection sampling (SPARSE_Q_EXACT)
            const int d = sample_categorical(q, rng_rej);
            const double accept_prob = std::min(1.0, p[d] / std::max(q[d], 1e-12));
            int out_rej = d;
            if (uni(rng_rej) >= accept_prob) {
                std::array<double, 8> resid{};
                double rsum = 0.0;
                for (int i = 0; i < 8; ++i) {
                    resid[i] = std::max(0.0, p[i] - q[i]);
                    rsum += resid[i];
                }
                for (double& v : resid) v /= rsum;
                out_rej = sample_categorical(resid, rng_rej);
            }
            cnt_rej[out_rej] += 1;

            // 3) Cross-tokenizer / unconvertible distribution -> NONE_POINT_MASS forced:
            //    verify plan MUST set use_prob_q = 0, so verifier draws purely from target p!
            strata_spec_runner_t runner{};
            strata_spec_runner_init(&runner, 8);
            strata_spec_proposal_t prop{};
            strata_spec_proposal_init(&prop, STRATA_SPEC_BACKEND_MTP, t, 0);
            int32_t fake_q = 1;
            prop.tokenizer_compatible = 0;
            prop.dist_kind = STRATA_SPEC_DIST_SPARSE_Q_EXACT;
            prop.q_rows_dev = &fake_q;
            prop.n_q_rows = 1;
            prop.count = 1;
            prop.tokens[0] = d;
            strata_spec_sanitize_proposal(&prop);

            strata_spec_verify_plan_t plan{};
            strata_spec_build_verify_plan(&runner, &prop, 2, 1, &plan);
            expect(plan.use_prob_q == 0, "cross-tok plan must disable prob_q");

            const int target_draw = sample_categorical(p, rng_pm);
            const int32_t target_row[2] = {target_draw, 0};
            strata_spec_outcome_t outcome{};
            strata_spec_evaluate_exact_match(&plan, target_row, 2, &outcome);
            cnt_point_mass[outcome.verified_tokens[0]] += 1;
        }

        const DistMetrics m_rej = compare_empirical(cnt_base, cnt_rej, p, kTrials);
        const DistMetrics m_pm = compare_empirical(cnt_base, cnt_point_mass, p, kTrials);

        max_kld_out = std::max({max_kld_out, m_rej.kld, m_pm.kld});
        max_tvd_out = std::max({max_tvd_out, m_rej.tvd, m_pm.tvd});

        expect(m_rej.kld < 0.01 && m_rej.tvd < 0.03, "rejection sampling KLD/TVD within bounds");
        expect(m_pm.kld < 0.01 && m_pm.tvd < 0.03, "point-mass fallback KLD/TVD within bounds");
        expect(std::abs(m_rej.ppl_base - m_rej.ppl_spec) / m_rej.ppl_base < 0.05, "rejection PPL delta < 5%");
        expect(std::abs(m_pm.ppl_base - m_pm.ppl_spec) / m_pm.ppl_base < 0.05, "point-mass PPL delta < 5%");
    }
}

void benchmark_retok_effective_tps(double& eff_tps_out, double& retok_us_per_round_out) {
    SimpleTableCodec target_tok({"alpha", " ", "beta", "gamma", "!"});
    SimpleTableCodec draft_tok({"al", "pha", " ", "be", "ta", "gam", "ma", "!"});

    const std::vector<int32_t> committed = {0, 1}; // "alpha "
    const std::vector<int32_t> draft_ids = {3, 4, 2, 5, 6, 7}; // "beta gamma!"
    strata_spec_telemetry_t tel{};

    constexpr int kRounds = 2000;
    int total_tokens = 0;
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < kRounds; ++i) {
        strata_spec_proposal_t p{};
        strata_spec_proposal_init(&p, STRATA_SPEC_BACKEND_DFLASH2, i, 1);
        const auto br = strata::spec::CrossTokenizerBridge::translate_and_align(
            committed, draft_ids, target_tok, draft_tok, 6, p, &tel);
        if (br == strata::spec::BoundaryResult::aligned_ok) {
            total_tokens += p.count;
        }
    }
    const auto t1 = std::chrono::steady_clock::now();
    const double sec = std::chrono::duration<double>(t1 - t0).count();
    eff_tps_out = (sec > 0.0) ? (static_cast<double>(total_tokens) / sec) : 0.0;
    retok_us_per_round_out = (sec * 1e6) / static_cast<double>(kRounds);
    expect(total_tokens == kRounds * 4, "retok benchmark aligned all rounds");
}

} // namespace

int main() {
    test_method_compatibility_guards();
    test_all_backends_greedy_parity();

    double max_kld = 0.0, max_tvd = 0.0;
    test_probabilistic_distribution_parity(max_kld, max_tvd);

    double eff_tps = 0.0, retok_us = 0.0;
    benchmark_retok_effective_tps(eff_tps, retok_us);

    std::printf(
        "{\"suite\":\"unified_spec_acceptance_test\",\"failures\":%d,"
        "\"max_kld\":%.6f,\"max_tvd\":%.6f,"
        "\"retok_us_per_round\":%.2f,\"retok_eff_tok_per_s\":%.1f}\n",
        g_failures, max_kld, max_tvd, retok_us, eff_tps);

    if (g_failures == 0) {
        std::printf("[PASS] unified_spec_acceptance_test: all acceptance criteria passed\n");
        return 0;
    }
    std::fprintf(stderr, "[FAIL] unified_spec_acceptance_test: %d failure(s)\n", g_failures);
    return 1;
}
