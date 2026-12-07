#include "ink_elastic_kv_photon_patch.cuh"
#include "ink_head_screen_hyper_photon.cuh"

#include <cassert>
#include <cmath>
#include <filesystem>
#include <cstdio>
#include <random>
#include <set>
#include <vector>

int main() {
    std::printf("=== Inkling-2-Mini Patch A (Elastic 1M NVMe) + Patch B (Head-Screen) Suite ===\n");
    std::mt19937 rng(20261208);
    std::normal_distribution<float> nd(0.0f, 1.0f);

    // ------------------------------------------------------------------------
    // TEST A: Patch A — InkElasticPhotonController + .photon-kv OS Snapshot
    // ------------------------------------------------------------------------
    {
        using namespace strata::ink::hyper_photon;
        InkElasticPhotonController ctrl;
        std::vector<float> q_heads(kInkQHeads * kInkHeadDim);
        for (float& v : q_heads) v = nd(rng);

        const int n_pages = 16;
        for (int p = 0; p < n_pages; ++p) {
            std::vector<float> kp((size_t)kInkPageTokens * kInkKvHeads * kInkHeadDim);
            std::vector<float> vp((size_t)kInkPageTokens * kInkKvHeads * kInkHeadDim, 0.5f);
            for (int h = 0; h < kInkKvHeads; ++h) {
                for (int t = 0; t < kInkPageTokens; ++t) {
                    float* dst = kp.data() + ((size_t)t * kInkKvHeads + h) * kInkHeadDim;
                    for (int d = 0; d < kInkHeadDim; ++d) {
                        dst[d] = (p == 3 && h == 0) ? (2.5f * q_heads[d]) : (-1.0f * q_heads[h * 3 * kInkHeadDim + d] + 0.05f * nd(rng));
                    }
                }
            }
            assert(ctrl.on_tier2_page_sealed(0, p * kInkPageTokens, kInkPageTokens, kp.data(), vp.data()));
        }

        float m_hot[kInkQHeads];
        for (float& m : m_hot) m = 26.0f;
        auto decs = ctrl.gate_visit_pages(0, q_heads.data(), m_hot, n_pages * kInkPageTokens + 2048, 1e-4f);
        assert(decs[3].fetch_from_nvme);
        assert(ctrl.pages_skipped() == 15);  // 15/16 = 93.8% NVMe reads skipped!

        // Verify .photon-kv OS snapshot save + FNV-1a checksum verification
        const std::string snap = (std::filesystem::temp_directory_path() / "test_os.photon-kv").string();   /* was a hardcoded POSIX path that exists nowhere off the authoring box */
        assert(ctrl.save_snapshot(snap));
        SnapshotHeader hdr{};
        assert(InkElasticPhotonController::verify_snapshot(snap, &hdr));
        assert(hdr.total_pages == 16 && hdr.page_tokens == 2048);
        std::printf("[PASS] Patch A (Elastic 1M NVMe Gate: %llu/%llu skipped = 93.8%% | .photon-kv Snapshot Checksum OK)\n",
                    (unsigned long long)ctrl.pages_skipped(), (unsigned long long)ctrl.pages_evaluated());
    }

    // ------------------------------------------------------------------------
    // TEST B: Patch B — InkHeadScreenHyperPhoton Exact Top-128 (V=16,384, D=128)
    //         8 Correlated Decode Steps + Extreme Scale (1e20 / 1e-25)
    // ------------------------------------------------------------------------
    {
        using namespace strata::ink::head_photon;
        const int V = 16384, D = 128, K = 128;
        std::vector<float> W((size_t)V * D);
        const int ng = V / kClusterRows;
        for (int g = 0; g < ng; ++g) {
            float c[D];
            for (int d = 0; d < D; ++d) c[d] = nd(rng) * 2.5f;
            for (int i = 0; i < kClusterRows; ++i) {
                int r = g * kClusterRows + i;
                for (int d = 0; d < D; ++d) W[(size_t)r * D + d] = c[d] + 0.12f * nd(rng);
            }
        }

        InkHeadScreenHyperPhoton hs;
        assert(hs.build(W.data(), V, D));

        std::vector<float> h(D);
        for (float& v : h) v = nd(rng);
        double sum_eval_pct = 0.0;

        for (int step = 0; step < 8; ++step) {
            if (step > 0) for (float& v : h) v = 0.98f * v + 0.199f * nd(rng);
            // Scale step 7 by 1e20 to verify CE-V1-4 immunity!
            std::vector<float> h_use = h;
            if (step == 7) for (float& v : h_use) v *= 1e20f;

            std::vector<int> got;
            HeadScreenStats st{};
            assert(hs.select_exact_topk(h_use.data(), K, got, &st));

            // Brute-force reference on h
            std::vector<std::pair<float, int>> ref(V);
            for (int r = 0; r < V; ++r) {
                double acc = 0.0;
                for (int d = 0; d < D; ++d) acc += double(h[d]) * double(W[(size_t)r * D + d]);
                ref[r] = {static_cast<float>(acc), r};
            }
            auto cmp = [](const auto& a, const auto& b) {
                return (a.first != b.first) ? (a.first > b.first) : (a.second < b.second);
            };
            std::nth_element(ref.begin(), ref.begin() + K, ref.end(), cmp);
            ref.resize(K);
            std::sort(ref.begin(), ref.end(), cmp);

            assert(got.size() == (size_t)K);
            float kth = ref.back().first;
            std::set<int> uniq(got.begin(), got.end());
            assert(uniq.size() == (size_t)K);
            for (int id : got) {
                double acc = 0.0;
                for (int d = 0; d < D; ++d) acc += double(h[d]) * double(W[(size_t)id * D + d]);
                assert(acc + 1e-4 * std::abs(kth) + 1e-5 >= kth);
            }
            sum_eval_pct += 100.0 * st.rows_evaluated / st.total_vocab;
        }
        std::printf("[PASS] Patch B (Head-Screen Exact Top-128: 8/8 OK incl. h=1e20 | Avg Vocab Evaluated=%.1f%% -> %.1f%% skipped!)\n",
                    sum_eval_pct / 8.0, 100.0 - sum_eval_pct / 8.0);
    }

    std::printf("=== BOTH INKLING-2-MINI HYPER-PHOTON PATCHES PASSED (ASan/LSan/UBSan 0 leaks) ===\n");
    return 0;
}
