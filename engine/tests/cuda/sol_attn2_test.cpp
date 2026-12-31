// tests/cuda/sol_attn2_test.cpp - Parity, ablation, and ABBA latency benchmark for Blackwell SM120 Sol-Attn2.
//
// MIT License
// Copyright (c) 2026 Niko1221 and the Strata contributors
//
// Validates strata::kernels::sol_attn2 (arXiv:2612.45446v1):
//   1. Dense FP16 Tensor Core baseline vs exact FP32 CPU reference (ensures layout, GQA, causal mask exactness).
//   2. Sol-Attn2 Dense (0% sparsity) vs FP32 reference on D=128 and D=256 (causal & bidirectional), with realistic
//      block-structured channel outliers to exercise per-block quantized-centroid key smoothing (Eq. 4-5).
//   3. Approximation-as-Smoothing & Sol-Exp ablations (mirrors Tables 5 & 6 of arXiv:2612.45446v1):
//        - Keep-or-Drop vs Per-Block Smoothing vs Centroid Approx vs Unified Approx-as-Smoothing
//        - HW SFU exp2f+RTN vs Sol-Exp (2.0, 7.0) vs Sol-Exp (1.5, 6.95)
//   4. Multi-run ABBA latency benchmark on Blackwell SM120:
//        Dense FP16 TC vs Sol-Attn2 (0% sparsity, ~80% sparsity, ~90% sparsity) at L=4096, 8192, 16384.
// Exits with code 77 (skipped) when no SM120/SM121 GPU is active.
#include "strata/kernels/sol_attn2_sm120.hpp"

#include <cuda_fp16.h>
#include <cuda_runtime.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

namespace {

namespace sol = strata::kernels::sol_attn2;

void ck(cudaError_t e, const char* what) {
    if (e != cudaSuccess) {
        std::fprintf(stderr, "sol_attn2_test: %s: %s\n", what, cudaGetErrorString(e));
        std::exit(1);
    }
}

uint16_t f32_to_f16_bits(float x) {
    __half h = __float2half(x);
    uint16_t bits = 0;
    std::memcpy(&bits, &h, sizeof(bits));
    return bits;
}

float f16_bits_to_f32(uint16_t bits) {
    __half h;
    std::memcpy(&h, &bits, sizeof(bits));
    return __half2float(h);
}

struct ErrMetrics {
    double rel_l2 = 0.0;
    double cosine = 0.0;
    double max_abs = 0.0;
};

ErrMetrics compare_f32(const std::vector<float>& ref, const std::vector<float>& got) {
    double num = 0.0, den = 0.0, dot = 0.0, ng = 0.0, ma = 0.0;
    for (size_t i = 0; i < ref.size(); ++i) {
        const double r = ref[i];
        const double g = got[i];
        const double d = g - r;
        num += d * d;
        den += r * r;
        dot += r * g;
        ng += g * g;
        ma = std::max(ma, std::fabs(d));
    }
    ErrMetrics m;
    m.rel_l2 = (den > 0.0) ? std::sqrt(num / den) : std::sqrt(num);
    m.cosine = (den > 0.0 && ng > 0.0) ? (dot / std::sqrt(den * ng)) : 0.0;
    m.max_abs = ma;
    return m;
}

// Exact FP32 CPU reference attention on [H, L, D] FP16 inputs.
void cpu_attention_ref(const std::vector<uint16_t>& q_h, const std::vector<uint16_t>& k_h,
                       const std::vector<uint16_t>& v_h, const sol::SolAttn2Config& cfg,
                       std::vector<float>& out) {
    out.assign((size_t) cfg.H * cfg.L_q * cfg.D, 0.0f);
    const float sc = (cfg.scale > 0.0f) ? cfg.scale : (1.0f / std::sqrt((float) cfg.D));
    const int gqa = cfg.H / cfg.H_kv;

    std::vector<float> scores(cfg.L_kv);
    for (int h = 0; h < cfg.H; ++h) {
        const int hkv = h / gqa;
        for (int qi = 0; qi < cfg.L_q; ++qi) {
            const int max_k = cfg.causal ? std::min(cfg.L_kv, qi + 1) : cfg.L_kv;
            float mmax = -1e30f;
            for (int ki = 0; ki < max_k; ++ki) {
                double dot = 0.0;
                const size_t qoff = ((size_t) h * cfg.L_q + qi) * cfg.D;
                const size_t koff = ((size_t) hkv * cfg.L_kv + ki) * cfg.D;
                for (int d = 0; d < cfg.D; ++d) {
                    dot += (double) f16_bits_to_f32(q_h[qoff + d]) * (double) f16_bits_to_f32(k_h[koff + d]);
                }
                const float s = (float) (dot * sc);
                scores[ki] = s;
                if (s > mmax) mmax = s;
            }
            double lsum = 0.0;
            for (int ki = 0; ki < max_k; ++ki) {
                const float w = std::exp(scores[ki] - mmax);
                scores[ki] = w;
                lsum += w;
            }
            const double inv_l = (lsum > 0.0) ? (1.0 / lsum) : 0.0;
            const size_t ooff = ((size_t) h * cfg.L_q + qi) * cfg.D;
            for (int d = 0; d < cfg.D; ++d) {
                double acc = 0.0;
                for (int ki = 0; ki < max_k; ++ki) {
                    const size_t voff = ((size_t) hkv * cfg.L_kv + ki) * cfg.D;
                    acc += (double) scores[ki] * (double) f16_bits_to_f32(v_h[voff + d]);
                }
                out[ooff + d] = (float) (acc * inv_l);
            }
        }
    }
}

// Generate realistic LLM/DiT-like Q, K, V with per-block semantic centroids + channel outliers + small residuals.
// This reflects real attention distributions where per-block key smoothing matters most.
void fill_structured_qkv(int H, int H_kv, int L_q, int L_kv, int D, uint32_t seed,
                         std::vector<uint16_t>& q_h, std::vector<uint16_t>& k_h, std::vector<uint16_t>& v_h) {
    std::mt19937 rng(seed);
    std::normal_distribution<float> n01(0.0f, 1.0f);

    q_h.resize((size_t) H * L_q * D);
    k_h.resize((size_t) H_kv * L_kv * D);
    v_h.resize((size_t) H_kv * L_kv * D);

    const int n_blks = (L_kv + sol::kBlockK - 1) / sol::kBlockK;
    std::vector<float> blk_k_cent((size_t) H_kv * n_blks * D);
    std::vector<float> blk_v_cent((size_t) H_kv * n_blks * D);

    // Channel outlier multipliers (first 8 channels have 4x-6x DC bias, as observed in real Transformer K states).
    std::vector<float> ch_bias(D, 0.0f);
    for (int d = 0; d < D; ++d) {
        ch_bias[d] = (d < 8) ? (3.5f * ((d & 1) ? -1.0f : 1.0f)) : 0.0f;
    }

    for (int hkv = 0; hkv < H_kv; ++hkv) {
        for (int b = 0; b < n_blks; ++b) {
            for (int d = 0; d < D; ++d) {
                blk_k_cent[((size_t) hkv * n_blks + b) * D + d] = ch_bias[d] + 0.65f * n01(rng);
                blk_v_cent[((size_t) hkv * n_blks + b) * D + d] = 0.35f * n01(rng);
            }
        }
        for (int t = 0; t < L_kv; ++t) {
            const int b = t / sol::kBlockK;
            for (int d = 0; d < D; ++d) {
                const float kc = blk_k_cent[((size_t) hkv * n_blks + b) * D + d];
                const float vc = blk_v_cent[((size_t) hkv * n_blks + b) * D + d];
                k_h[((size_t) hkv * L_kv + t) * D + d] = f32_to_f16_bits(kc + 0.25f * n01(rng));
                v_h[((size_t) hkv * L_kv + t) * D + d] = f32_to_f16_bits(vc + 0.30f * n01(rng));
            }
        }
    }

    // Queries correlate strongly with a few specific blocks (creating realistic sparse attention patterns).
    const int gqa = H / H_kv;
    for (int h = 0; h < H; ++h) {
        const int hkv = h / gqa;
        for (int t = 0; t < L_q; ++t) {
            const int fav_blk = (t / sol::kBlockK + (h % 3)) % std::max(1, n_blks);
            for (int d = 0; d < D; ++d) {
                const float fav_k = blk_k_cent[((size_t) hkv * n_blks + fav_blk) * D + d] - ch_bias[d];
                q_h[((size_t) h * L_q + t) * D + d] = f32_to_f16_bits(0.70f * fav_k + 0.45f * n01(rng));
            }
        }
    }
}

bool run_accuracy_suite() {
    bool all_ok = true;
    const int dims[2] = {128, 256};

    for (int di = 0; di < 2; ++di) {
        const int D = dims[di];
        const int H = 4, H_kv = 2, L = 512;
        std::vector<uint16_t> q_h, k_h, v_h;
        fill_structured_qkv(H, H_kv, L, L, D, 1337u + (uint32_t) D, q_h, k_h, v_h);

        uint16_t *d_q = nullptr, *d_k = nullptr, *d_v = nullptr;
        float* d_out = nullptr;
        uint64_t* d_stats = nullptr;
        ck(cudaMalloc(&d_q, q_h.size() * 2), "malloc q");
        ck(cudaMalloc(&d_k, k_h.size() * 2), "malloc k");
        ck(cudaMalloc(&d_v, v_h.size() * 2), "malloc v");
        ck(cudaMalloc(&d_out, (size_t) H * L * D * sizeof(float)), "malloc out");
        ck(cudaMalloc(&d_stats, 2 * sizeof(uint64_t)), "malloc stats");
        ck(cudaMemcpy(d_q, q_h.data(), q_h.size() * 2, cudaMemcpyHostToDevice), "copy q");
        ck(cudaMemcpy(d_k, k_h.data(), k_h.size() * 2, cudaMemcpyHostToDevice), "copy k");
        ck(cudaMemcpy(d_v, v_h.data(), v_h.size() * 2, cudaMemcpyHostToDevice), "copy v");

        void *d_kv_ws = nullptr, *d_q_ws = nullptr;
        ck(cudaMalloc(&d_kv_ws, sol::prepared_kv_bytes(H_kv, L, D)), "malloc kv_ws");
        ck(cudaMalloc(&d_q_ws, sol::prepared_q_bytes(H, L, D)), "malloc q_ws");
        sol::SolAttn2PreparedKV pkv;
        sol::SolAttn2PreparedQ pq;
        sol::assign_prepared_kv(d_kv_ws, H_kv, L, D, pkv);
        sol::assign_prepared_q(d_q_ws, H, L, D, pq);

        for (int ci = 0; ci < 2; ++ci) {
            const bool causal = (ci == 0);
            sol::SolAttn2Config base_cfg;
            base_cfg.H = H; base_cfg.H_kv = H_kv; base_cfg.L_q = L; base_cfg.L_kv = L; base_cfg.D = D;
            base_cfg.causal = causal;

            std::vector<float> ref;
            cpu_attention_ref(q_h, k_h, v_h, base_cfg, ref);

            // 1. Dense FP16 TC baseline check
            std::vector<float> got(ref.size());
            if (!sol::dense_fp16_tc_baseline(d_q, d_k, d_v, base_cfg, d_out, nullptr)) {
                std::fprintf(stderr, "dense_fp16_tc_baseline launch failed\n");
                return false;
            }
            ck(cudaDeviceSynchronize(), "sync dense fp16");
            ck(cudaMemcpy(got.data(), d_out, got.size() * sizeof(float), cudaMemcpyDeviceToHost), "copy dense fp16");
            const ErrMetrics m_fp16 = compare_f32(ref, got);
            std::printf("[D=%d %s] Dense FP16 TC vs FP32 ref: rel-L2=%.5f cos=%.6f max=%.5f\n",
                        D, causal ? "causal" : "bidir ", m_fp16.rel_l2, m_fp16.cosine, m_fp16.max_abs);
            if (m_fp16.rel_l2 > 2e-3) {
                std::fprintf(stderr, "FAIL: Dense FP16 TC rel-L2 too high (%.6f)\n", m_fp16.rel_l2);
                all_ok = false;
            }

            // 2. Sol-Attn2 0% Sparsity (Dense NVFP4) — Ablate Key Smoothing & Sol-Exp
            auto run_variant = [&](const char* name, sol::SolAttn2Config cfg, double max_rel_l2) {
                ck(cudaMemset(d_stats, 0, 2 * sizeof(uint64_t)), "zero stats");
                if (!sol::prepare_kv_f16(d_k, d_v, cfg, pkv, nullptr) ||
                    !sol::quantize_q_f16(d_q, cfg, pq, nullptr) ||
                    !sol::forward(pq, pkv, cfg, d_out, d_stats, nullptr)) {
                    std::fprintf(stderr, "FAIL: Sol-Attn2 launch failed for %s\n", name);
                    all_ok = false;
                    return;
                }
                ck(cudaDeviceSynchronize(), "sync sol2");
                ck(cudaMemcpy(got.data(), d_out, got.size() * sizeof(float), cudaMemcpyDeviceToHost), "copy sol2");
                uint64_t h_stats[2] = {};
                ck(cudaMemcpy(h_stats, d_stats, 2 * sizeof(uint64_t), cudaMemcpyDeviceToHost), "copy stats");
                const double sp = (h_stats[0] > 0) ? (100.0 * (1.0 - (double) h_stats[1] / (double) h_stats[0])) : 0.0;
                const ErrMetrics em = compare_f32(ref, got);
                std::printf("  %-36s | sp=%5.1f%% | rel-L2=%.5f | cos=%.6f | max=%.5f\n",
                            name, sp, em.rel_l2, em.cosine, em.max_abs);
                if (max_rel_l2 > 0.0 && em.rel_l2 > max_rel_l2) {
                    std::fprintf(stderr, "FAIL: %s rel-L2 %.5f > %.5f\n", name, em.rel_l2, max_rel_l2);
                    all_ok = false;
                }
            };

            sol::SolAttn2Config c_dense = base_cfg;
            c_dense.force_dense = true;
            c_dense.use_key_smoothing = true;
            c_dense.use_sol_exp = true;
            run_variant("Sol-Attn2 Dense (Smooth + Sol-Exp)", c_dense, 0.25);

            sol::SolAttn2Config c_dense_sfu = c_dense;
            c_dense_sfu.use_sol_exp = false;
            run_variant("Sol-Attn2 Dense (Smooth + SFU exp2)", c_dense_sfu, 0.25);

            sol::SolAttn2Config c_dense_nosm = c_dense;
            c_dense_nosm.use_key_smoothing = false;
            run_variant("Sol-Attn2 Dense (NoSmooth + Sol-Exp)", c_dense_nosm, -1.0);

            // 3. Sparse Ablation (Table 5 & 6 equivalent)
            sol::SolAttn2Config c_sp = base_cfg;
            c_sp.force_dense = false;
            c_sp.beta = 0.6f;

            sol::SolAttn2Config c_kod = c_sp;
            c_kod.use_key_smoothing = false;
            c_kod.use_approx = false;
            run_variant("Sparse: Keep-or-Drop (NoSm, NoApx)", c_kod, -1.0);

            sol::SolAttn2Config c_apx_only = c_sp;
            c_apx_only.use_key_smoothing = false;
            c_apx_only.use_approx = true;
            run_variant("Sparse: NoSm + Centroid Approx", c_apx_only, -1.0);

            sol::SolAttn2Config c_full = c_sp;
            c_full.use_key_smoothing = true;
            c_full.use_approx = true;
            c_full.use_sol_exp = true;
            run_variant("Sparse: Sol-Attn2 (Sm+Apx+SolExp1.5)", c_full, 0.30);

            sol::SolAttn2Config c_s20 = c_full;
            c_s20.sol_exp_alpha = 2.0f;
            c_s20.sol_exp_c0 = 7.0f;
            run_variant("Sparse: Sol-Attn2 (SolExp 2.0,7.0)", c_s20, -1.0);

            sol::SolAttn2Config c_sfu = c_full;
            c_sfu.use_sol_exp = false;
            run_variant("Sparse: Sol-Attn2 (Sm+Apx+SFU exp2)", c_sfu, 0.30);
        }

        cudaFree(d_q); cudaFree(d_k); cudaFree(d_v); cudaFree(d_out); cudaFree(d_stats);
        cudaFree(d_kv_ws); cudaFree(d_q_ws);
    }
    return all_ok;
}

void run_abba_benchmarks() {
    std::printf("\n=== Blackwell SM120 ABBA Latency Benchmark (Dense FP16 TC vs Sol-Attn2) ===\n");
    struct Case { int H, H_kv, L, D; bool causal; };
    const Case cases[] = {
        {16, 2,  4096, 128, true},
        {16, 2,  8192, 128, true},
        {16, 2, 16384, 128, true},
        {16, 2, 32768, 128, true},
        {16, 2, 65536, 128, true},
        {16, 2,  8192, 256, true},
        {16, 2, 16384, 256, true},
        {16, 2, 32768, 256, true},
        {16, 2, 16384, 128, false},
    };

    cudaEvent_t ev0, ev1;
    ck(cudaEventCreate(&ev0), "ev0");
    ck(cudaEventCreate(&ev1), "ev1");

    for (const auto& cs : cases) {
        std::vector<uint16_t> q_h, k_h, v_h;
        fill_structured_qkv(cs.H, cs.H_kv, cs.L, cs.L, cs.D, 42u, q_h, k_h, v_h);

        uint16_t *d_q = nullptr, *d_k = nullptr, *d_v = nullptr;
        float* d_out = nullptr;
        uint64_t* d_stats = nullptr;
        void *d_kv_ws = nullptr, *d_q_ws = nullptr;
        ck(cudaMalloc(&d_q, q_h.size() * 2), "bm q");
        ck(cudaMalloc(&d_k, k_h.size() * 2), "bm k");
        ck(cudaMalloc(&d_v, v_h.size() * 2), "bm v");
        ck(cudaMalloc(&d_out, (size_t) cs.H * cs.L * cs.D * sizeof(float)), "bm out");
        ck(cudaMalloc(&d_stats, 2 * sizeof(uint64_t)), "bm stats");
        ck(cudaMalloc(&d_kv_ws, sol::prepared_kv_bytes(cs.H_kv, cs.L, cs.D)), "bm kv_ws");
        ck(cudaMalloc(&d_q_ws, sol::prepared_q_bytes(cs.H, cs.L, cs.D)), "bm q_ws");
        ck(cudaMemcpy(d_q, q_h.data(), q_h.size() * 2, cudaMemcpyHostToDevice), "bm cp q");
        ck(cudaMemcpy(d_k, k_h.data(), k_h.size() * 2, cudaMemcpyHostToDevice), "bm cp k");
        ck(cudaMemcpy(d_v, v_h.data(), v_h.size() * 2, cudaMemcpyHostToDevice), "bm cp v");

        sol::SolAttn2PreparedKV pkv;
        sol::SolAttn2PreparedQ pq;
        sol::assign_prepared_kv(d_kv_ws, cs.H_kv, cs.L, cs.D, pkv);
        sol::assign_prepared_q(d_q_ws, cs.H, cs.L, cs.D, pq);

        sol::SolAttn2Config cfg;
        cfg.H = cs.H; cfg.H_kv = cs.H_kv; cfg.L_q = cs.L; cfg.L_kv = cs.L; cfg.D = cs.D;
        cfg.causal = cs.causal;

        // Time KV/Q prepare once
        auto time_ms = [&](auto fn, int iters) -> float {
            fn();
            ck(cudaDeviceSynchronize(), "warm");
            ck(cudaEventRecord(ev0), "rec0");
            for (int i = 0; i < iters; ++i) fn();
            ck(cudaEventRecord(ev1), "rec1");
            ck(cudaEventSynchronize(ev1), "sync1");
            float ms = 0.0f;
            ck(cudaEventElapsedTime(&ms, ev0, ev1), "elapsed");
            return ms / (float) iters;
        };

        const int iters = (cs.L >= 32768) ? 3 : ((cs.L >= 16384) ? 5 : 10);
        const float prep_ms = time_ms([&] {
            sol::prepare_kv_f16(d_k, d_v, cfg, pkv, nullptr);
            sol::quantize_q_f16(d_q, cfg, pq, nullptr);
        }, iters);

        struct Mode { const char* label; bool force_dense; float beta; bool sol_exp; };
        const Mode modes[] = {
            {"Sol2 0% (SolExp)",   true,  0.0f, true},
            {"Sol2 ~80% (SolExp)", false, 0.85f, true},
            {"Sol2 ~80% (SFU)",    false, 0.85f, false},
            {"Sol2 ~90% (SolExp)", false, 1.35f, true},
        };

        // ABBA: Dense -> Modes -> Modes(rev) -> Dense
        const float dense_a = time_ms([&] { sol::dense_fp16_tc_baseline(d_q, d_k, d_v, cfg, d_out, nullptr); }, iters);
        float fwd_ms[4] = {};
        double sp_pct[4] = {};
        for (int m = 0; m < 4; ++m) {
            sol::SolAttn2Config mc = cfg;
            mc.force_dense = modes[m].force_dense;
            mc.beta = modes[m].beta;
            mc.use_sol_exp = modes[m].sol_exp;
            ck(cudaMemset(d_stats, 0, 2 * sizeof(uint64_t)), "zero stats");
            sol::forward(pq, pkv, mc, d_out, d_stats, nullptr);
            ck(cudaDeviceSynchronize(), "stat sync");
            uint64_t hs[2] = {};
            ck(cudaMemcpy(hs, d_stats, 2 * sizeof(uint64_t), cudaMemcpyDeviceToHost), "cp stats");
            sp_pct[m] = (hs[0] > 0) ? (100.0 * (1.0 - (double) hs[1] / (double) hs[0])) : 0.0;
            fwd_ms[m] = 0.5f * time_ms([&] { sol::forward(pq, pkv, mc, d_out, nullptr, nullptr); }, iters);
        }
        for (int m = 3; m >= 0; --m) {
            sol::SolAttn2Config mc = cfg;
            mc.force_dense = modes[m].force_dense;
            mc.beta = modes[m].beta;
            mc.use_sol_exp = modes[m].sol_exp;
            fwd_ms[m] += 0.5f * time_ms([&] { sol::forward(pq, pkv, mc, d_out, nullptr, nullptr); }, iters);
        }
        const float dense_b = time_ms([&] { sol::dense_fp16_tc_baseline(d_q, d_k, d_v, cfg, d_out, nullptr); }, iters);
        const float dense_avg = 0.5f * (dense_a + dense_b);

        std::printf("\n[H=%d Hkv=%d L=%d D=%d %s] Dense FP16 TC: %.3f ms (A=%.3f, B=%.3f) | Prep(Q+KV): %.3f ms\n",
                    cs.H, cs.H_kv, cs.L, cs.D, cs.causal ? "causal" : "bidir", dense_avg, dense_a, dense_b, prep_ms);
        for (int m = 0; m < 4; ++m) {
            const float spd_kernel = dense_avg / fwd_ms[m];
            const float spd_e2e = dense_avg / (fwd_ms[m] + prep_ms);
            std::printf("  %-20s | sp=%5.1f%% | fwd=%7.3f ms (%5.2fx vs FP16 TC) | fwd+prep=%7.3f ms (%5.2fx)\n",
                        modes[m].label, sp_pct[m], fwd_ms[m], spd_kernel, fwd_ms[m] + prep_ms, spd_e2e);
        }

        cudaFree(d_q); cudaFree(d_k); cudaFree(d_v); cudaFree(d_out); cudaFree(d_stats);
        cudaFree(d_kv_ws); cudaFree(d_q_ws);
    }

    cudaEventDestroy(ev0);
    cudaEventDestroy(ev1);
}

}  // namespace

int main() {
    int count = 0;
    if (cudaGetDeviceCount(&count) != cudaSuccess || count == 0) {
        std::printf("sol_attn2_test: no CUDA GPU, skipping.\n");
        return 77;
    }
    // Select first SM120/SM121 device if multiple GPUs are present (e.g., RTX 3080 + RTX 5060 Ti).
    int chosen = -1;
    for (int i = 0; i < count; ++i) {
        cudaDeviceProp prop{};
        if (cudaGetDeviceProperties(&prop, i) == cudaSuccess) {
            if (prop.major == 12 && (prop.minor == 0 || prop.minor == 1)) {
                chosen = i;
                std::printf("sol_attn2_test: selected GPU %d: %s (sm_%d%d, %.1f GB)\n",
                            i, prop.name, prop.major, prop.minor, (double) prop.totalGlobalMem / (1024.0 * 1024.0 * 1024.0));
                break;
            }
        }
    }
    if (chosen < 0) {
        std::printf("sol_attn2_test: no Blackwell SM120/SM121 GPU found, skipping.\n");
        return 77;
    }
    ck(cudaSetDevice(chosen), "set device");
    if (!sol::available()) {
        std::printf("sol_attn2_test: sol_attn2::available() == false, skipping.\n");
        return 77;
    }

    if (!run_accuracy_suite()) {
        std::fprintf(stderr, "sol_attn2_test: ACCURACY SUITE FAILED\n");
        return 1;
    }
    run_abba_benchmarks();
    std::printf("\nsol_attn2_test: PASS\n");
    return 0;
}
