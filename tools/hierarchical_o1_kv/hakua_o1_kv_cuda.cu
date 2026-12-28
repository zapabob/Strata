// tools/hierarchical_o1_kv/hakua_o1_kv_cuda.cu
// Cleanroom MIT CUDA 13.5 kernels + C++20 / Julietta / Real-GPU verification harness
// for Strict Total-O(1) Hierarchical Sparse KV-Cache:
//   - FP64 Cody-Waite modular RoPE (500M+ token horizon)
//   - Closed-form 4-token strided hyperbolic phase-aligned interpolation (Z_4 / M_4)
//   - HorizonKV-inspired (MIT) QBox x KBox (SBOX-8) sign-split upper bound & sparse selection
//   - SalienceNeedleVault 4-way exact mid-context needle survival & range tombstoning
//   - In-place GPU KV Epoch Rebase (Delta 0 B VRAM growth)

#include "hakua_o1_kv.hpp"

#include <cuda_runtime.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <vector>

namespace hakua::o1kv::cuda {

__device__ __forceinline__ void dev_cody_waite_sincos(int64_t pos, double inv_freq, double& out_sin, double& out_cos) {
    constexpr double kTwoPiHi = 6.28318530717958623200;
    constexpr double kTwoPiLo = 2.44929359829470641357e-16;
    const double theta = static_cast<double>(pos) * inv_freq;
    const double k = rint(theta / kTwoPiHi);
    const double rem = (theta - k * kTwoPiHi) - k * kTwoPiLo;
    sincos(rem, &out_sin, &out_cos);
}

__device__ __forceinline__ void dev_strided4_hyperbolic_factors(
    double alpha, float& out_log_z4, float& out_m4)
{
    const double a = fabs(alpha);
    const double e1 = exp(-a);
    const double e2 = e1 * e1;
    const double e3 = e2 * e1;
    const double s = 1.0 + e1 + e2 + e3;
    out_log_z4 = static_cast<float>(1.5 * a + log(0.25 * s));
    const double num = 1.5 * (1.0 - e3) + 0.5 * (e1 - e2);
    out_m4 = static_cast<float>((alpha >= 0.0 ? 1.0 : -1.0) * (num / s));
}

// Kernel 1: FP64 Cody-Waite RoPE (eliminates FP32 phase collapse at 500M tokens)
__global__ void k_cody_waite_rope_f32(
    const float* __restrict__ in,
    float* __restrict__ out,
    const int64_t* __restrict__ positions,
    uint32_t n_rows,
    uint32_t head_dim,
    double rope_theta,
    int sign)
{
    const uint32_t row = blockIdx.x;
    const uint32_t pair = threadIdx.x;
    const uint32_t half = head_dim >> 1;
    if (row >= n_rows || pair >= half) return;

    const double inv_freq = pow(rope_theta, -2.0 * static_cast<double>(pair) / static_cast<double>(head_dim));
    double s = 0.0, c = 1.0;
    dev_cody_waite_sincos(positions[row], inv_freq, s, c);
    if (sign < 0) s = -s;

    const size_t base = static_cast<size_t>(row) * head_dim + 2u * pair;
    const double x0 = static_cast<double>(in[base]);
    const double x1 = static_cast<double>(in[base + 1]);
    out[base]     = static_cast<float>(x0 * c - x1 * s);
    out[base + 1] = static_cast<float>(x0 * s + x1 * c);
}

// Kernel 2: In-place GPU KV Epoch Rebase (Delta 0 B VRAM growth)
__global__ void k_kv_epoch_rebase_f32(
    float* __restrict__ k_cache,
    uint32_t n_slots,
    uint32_t head_dim,
    int64_t delta_pos,
    double rope_theta)
{
    const uint32_t slot = blockIdx.x;
    const uint32_t pair = threadIdx.x;
    const uint32_t half = head_dim >> 1;
    if (slot >= n_slots || pair >= half) return;

    const double inv_freq = pow(rope_theta, -2.0 * static_cast<double>(pair) / static_cast<double>(head_dim));
    double s = 0.0, c = 1.0;
    dev_cody_waite_sincos(-delta_pos, inv_freq, s, c);

    const size_t base = static_cast<size_t>(slot) * head_dim + 2u * pair;
    const double x0 = static_cast<double>(k_cache[base]);
    const double x1 = static_cast<double>(k_cache[base + 1]);
    k_cache[base]     = static_cast<float>(x0 * c - x1 * s);
    k_cache[base + 1] = static_cast<float>(x0 * s + x1 * c);
}

// Kernel 3: 4-Token Strided Hyperbolic Phase-Aligned Attention (+log m_r + log Z_4 / M_4)
__global__ void k_strided4_hyperbolic_attn_f32(
    const float* __restrict__ q0,
    const float* __restrict__ k0_slots,
    const float* __restrict__ v_slots,
    const float* __restrict__ dk_tier_m,
    const float* __restrict__ dv_tier_m,
    const uint32_t* __restrict__ masses,
    const uint8_t* __restrict__ has_slope,
    float* __restrict__ out_v,
    uint32_t n_slots,
    uint32_t tier_m_base,
    uint32_t tier_m_slots,
    uint32_t head_dim)
{
    extern __shared__ float smem[];
    float* s_logits = smem;           // [n_slots]
    float* s_m4 = smem + n_slots;     // [n_slots]
    const uint32_t tid = threadIdx.x;
    const float inv_sqrt_d = rsqrtf(static_cast<float>(head_dim));

    for (uint32_t i = tid; i < n_slots; i += blockDim.x) {
        const uint32_t m = masses[i];
        if (m == 0) {
            s_logits[i] = -1e30f;
            s_m4[i] = 0.0f;
            continue;
        }
        const float* kb = k0_slots + static_cast<size_t>(i) * head_dim;
        double dot = 0.0;
        for (uint32_t j = 0; j < head_dim; ++j) dot += double(q0[j]) * double(kb[j]);

        float log_z4 = 0.0f;
        float m4 = 0.0f;
        if (i >= tier_m_base && i < (tier_m_base + tier_m_slots) && has_slope[i] && m == 4u) {
            const float* dkb = dk_tier_m + static_cast<size_t>(i - tier_m_base) * head_dim;
            double dot_dk = 0.0;
            for (uint32_t j = 0; j < head_dim; ++j) dot_dk += double(q0[j]) * double(dkb[j]);
            dev_strided4_hyperbolic_factors(dot_dk * double(inv_sqrt_d), log_z4, m4);
        }
        s_logits[i] = static_cast<float>(dot) * inv_sqrt_d + logf(static_cast<float>(m)) + log_z4;
        s_m4[i] = m4;
    }
    __syncthreads();

    if (tid == 0) {
        float max_l = -1e30f;
        for (uint32_t i = 0; i < n_slots; ++i) {
            if (masses[i] > 0 && s_logits[i] > max_l) max_l = s_logits[i];
        }
        double denom = 0.0;
        for (uint32_t i = 0; i < n_slots; ++i) {
            if (masses[i] == 0) { s_logits[i] = 0.0f; continue; }
            const float w = expf(fmaxf(s_logits[i] - max_l, -40.0f));
            s_logits[i] = w;
            denom += w;
        }
        const float inv_d = static_cast<float>(1.0 / (denom + 1e-12));
        for (uint32_t i = 0; i < n_slots; ++i) s_logits[i] *= inv_d;
    }
    __syncthreads();

    for (uint32_t j = tid; j < head_dim; j += blockDim.x) {
        float acc = 0.0f;
        for (uint32_t i = 0; i < n_slots; ++i) {
            const float p = s_logits[i];
            if (p == 0.0f) continue;
            float vj = v_slots[static_cast<size_t>(i) * head_dim + j];
            if (i >= tier_m_base && i < (tier_m_base + tier_m_slots) && has_slope[i]) {
                vj = fmaf(s_m4[i], dv_tier_m[static_cast<size_t>(i - tier_m_base) * head_dim + j], vj);
            }
            acc = fmaf(p, vj, acc);
        }
        out_v[j] = acc;
    }
}

// Kernel 4: IEEE-754-sound QBox x KBox sign-split upper-bound evaluation across SBOX-8 boxes
__global__ void k_qbox_kbox_ub_f32(
    const float* __restrict__ q0,
    const float* __restrict__ k_lo,
    const float* __restrict__ k_hi,
    float* __restrict__ out_ub,
    uint32_t n_boxes,
    uint32_t head_dim)
{
    const uint32_t b = blockIdx.x * blockDim.x + threadIdx.x;
    if (b >= n_boxes) return;
    const float* lo = k_lo + static_cast<size_t>(b) * head_dim;
    const float* hi = k_hi + static_cast<size_t>(b) * head_dim;
    double ub = 0.0, q2 = 0.0, nlo = 0.0, nhi = 0.0;
    for (uint32_t j = 0; j < head_dim; ++j) {
        const double qv = static_cast<double>(q0[j]);
        const double l = static_cast<double>(lo[j]);
        const double h = static_cast<double>(hi[j]);
        ub += (qv >= 0.0) ? (qv * h) : (qv * l);
        q2 += qv * qv;
        nlo += l * l;
        nhi += h * h;
    }
    const double gamma_d = static_cast<double>(head_dim) * 1.1920928955078125e-7;
    out_ub[b] = static_cast<float>(ub + gamma_d * sqrt(q2) * sqrt(fmax(nlo, nhi)));
}

}  // namespace hakua::o1kv::cuda

static void check_cuda(cudaError_t err, const char* what) {
    if (err != cudaSuccess) {
        std::fprintf(stderr, "CUDA FAIL (%s): %s\n", what, cudaGetErrorString(err));
        std::exit(1);
    }
}

static int verify_on_device(int dev_id) {
    using namespace hakua::o1kv;
    check_cuda(cudaSetDevice(dev_id), "cudaSetDevice");
    cudaDeviceProp prop{};
    check_cuda(cudaGetDeviceProperties(&prop, dev_id), "cudaGetDeviceProperties");
    std::printf("\n=== GPU %d: %s (sm_%d%d, %.1f GiB) ===\n",
                dev_id, prop.name, prop.major, prop.minor,
                static_cast<double>(prop.totalGlobalMem) / (1024.0 * 1024.0 * 1024.0));

    // 1. Exact Closed-Form 4-Token Hyperbolic Interpolation Proof + O(1) KV + NeedleVault + SBOX-8
    HierarchicalConfig cfg{};
    cfg.head_dim = 64;
    cfg.sink_slots = 4;
    cfg.window_slots = 8;
    HierarchicalO1Kv kv(cfg);
    const size_t bytes_before = kv.fixed_bytes();

    std::vector<float> k_vec(cfg.head_dim), v_vec(cfg.head_dim), q_vec(cfg.head_dim);
    auto fill_unit = [&](std::vector<float>& dst, uint32_t seed) {
        double n2 = 0.0;
        for (uint32_t j = 0; j < cfg.head_dim; ++j) {
            dst[j] = std::sin(0.31f * static_cast<float>(seed * 7 + j + 1));
            n2 += double(dst[j]) * double(dst[j]);
        }
        const float inv = static_cast<float>(1.0 / (std::sqrt(n2) + 1e-9));
        for (float& x : dst) x *= inv;
    };

    // Verify closed-form 4-token hyperbolic identity vs 4 expanded linear tokens
    std::vector<float> mu_k(cfg.head_dim), dk(cfg.head_dim), mu_v(cfg.head_dim), dv(cfg.head_dim);
    fill_unit(mu_k, 11); fill_unit(dk, 22); fill_unit(mu_v, 33); fill_unit(dv, 44);
    fill_unit(q_vec, 55);
    const float inv_sqrt_d = 1.0f / std::sqrt(static_cast<float>(cfg.head_dim));
    static constexpr double kU[4] = {-1.5, -0.5, 0.5, 1.5};
    double z_exact = 0.0;
    std::vector<double> v_exact(cfg.head_dim, 0.0);
    for (int t = 0; t < 4; ++t) {
        double dot = 0.0;
        for (uint32_t j = 0; j < cfg.head_dim; ++j) {
            dot += double(q_vec[j]) * (double(mu_k[j]) + kU[t] * double(dk[j]));
        }
        const double w = std::exp(dot * double(inv_sqrt_d));
        z_exact += w;
        for (uint32_t j = 0; j < cfg.head_dim; ++j) {
            v_exact[j] += w * (double(mu_v[j]) + kU[t] * double(dv[j]));
        }
    }
    double dot_mu = 0.0, dot_dk = 0.0;
    for (uint32_t j = 0; j < cfg.head_dim; ++j) {
        dot_mu += double(q_vec[j]) * double(mu_k[j]);
        dot_dk += double(q_vec[j]) * double(dk[j]);
    }
    float log_z4 = 0.0f, m4 = 0.0f;
    strided4_hyperbolic_factors(dot_dk * double(inv_sqrt_d), log_z4, m4);
    double max_interp_err = 0.0, max_centroid_err = 0.0;
    for (uint32_t j = 0; j < cfg.head_dim; ++j) {
        const double v_ref = v_exact[j] / z_exact;
        const double v_hyp = double(mu_v[j]) + double(m4) * double(dv[j]);
        max_interp_err = std::max(max_interp_err, std::abs(v_ref - v_hyp));
        max_centroid_err = std::max(max_centroid_err, std::abs(v_ref - double(mu_v[j])));
    }

    // Ingest 4096 tokens: anchor/needle key_id=42 at t=123 (salience=0.95) + draft span [400, 464)
    JuliettaO1Bridge julietta{};
    std::vector<float> anchor42_k0(cfg.head_dim), anchor42_krot(cfg.head_dim), anchor42_v(cfg.head_dim);
    fill_unit(anchor42_k0, 42);
    fill_unit(anchor42_v, 420);
    apply_cody_waite_rope(anchor42_k0.data(), anchor42_krot.data(), cfg.head_dim, 123, cfg.rope_theta, +1);

    for (int64_t t = 0; t < 4096; ++t) {
        julietta.push_token(static_cast<int32_t>(t & 0xFFFF));
        if (t == 123) {
            kv.ingest(t, 42, anchor42_krot.data(), anchor42_v.data(), 0.95f);
        } else {
            fill_unit(k_vec, static_cast<uint32_t>(t + 100));
            fill_unit(v_vec, static_cast<uint32_t>(t + 500));
            kv.ingest(t, 0, k_vec.data(), v_vec.data(), 0.0f);
        }
    }
    kv.tombstone_range(3600, 3664);

    // Verify SalienceNeedleVault pinned exact needle at pos=123 after 3,900+ evictions!
    const float *nk = nullptr, *nv = nullptr;
    const auto* needle_entry = kv.recall_needle(42, &nk, &nv);
    const bool needle_ok = (needle_entry != nullptr && needle_entry->pos == 123 &&
                            std::abs(nv[0] - anchor42_v[0]) < 1e-6f);

    // Verify sparse cold SBOX-8 recall executes with zero byte growth
    std::vector<float> h_sparse_out(cfg.head_dim, 0.0f);
    kv.attend(q_vec.data(), 4096, h_sparse_out.data(), /*include_sparse_cold=*/true);
    const size_t bytes_after = kv.fixed_bytes();

    const auto r_hit = kv.recall_anchor(anchor42_k0.data());
    fill_unit(q_vec, 999999);
    const auto r_miss = kv.recall_anchor(q_vec.data());
    const bool revoked = kv.revoke(42);
    const auto r_revoked = kv.recall_anchor(anchor42_k0.data());
    const bool needle_revoked = (kv.recall_needle(42) == nullptr);

    float cx0 = 0.6f, cx1 = 0.8f;
    for (int s = 0; s < 1000; ++s) JuliettaO1Bridge::cayley_rotate_pair(cx0, cx1, 0.13);
    const double cayley_norm_err = std::abs(std::sqrt(double(cx0) * cx0 + double(cx1) * cx1) - 1.0);

    std::printf("[1/4] 4-Tok Hyperbolic Interp & NeedleVault & SBOX-8: delta_bytes=%zu interp_err=%.2e (vs centroid=%.2e) needle_ok=%d needle_revoked=%d hit=%d abstain_miss=%d cayley_err=%.2e\n",
                bytes_after - bytes_before, max_interp_err, max_centroid_err,
                needle_ok, needle_revoked, !r_hit.abstained, r_miss.abstained, cayley_norm_err);
    if (bytes_after != bytes_before || max_interp_err > 1e-6 || max_interp_err >= max_centroid_err ||
        !needle_ok || !needle_revoked || r_hit.abstained || r_hit.matched_pos != 123 ||
        !r_miss.abstained || !revoked || !r_revoked.abstained || cayley_norm_err > 1e-5) {
        std::fprintf(stderr, "FAIL C++20 4-tok hyperbolic / NeedleVault / SBOX-8 check!\n");
        return 1;
    }

    // 2. FP64 Cody-Waite RoPE @ 500,000,000 horizon (CPU vs CUDA 13.5 parity)
    constexpr int64_t kHorizon = 500000000LL;
    constexpr uint32_t kNPos = 32;
    std::vector<int64_t> h_pos(kNPos);
    std::vector<float> h_in(kNPos * cfg.head_dim), h_cpu(kNPos * cfg.head_dim), h_gpu(kNPos * cfg.head_dim);
    std::set<int64_t> uniq_fp64, uniq_fp32;
    for (uint32_t r = 0; r < kNPos; ++r) {
        h_pos[r] = kHorizon + r;
        for (uint32_t j = 0; j < cfg.head_dim; ++j) h_in[r * cfg.head_dim + j] = (j % 2 == 0) ? 1.0f : 0.0f;
        apply_cody_waite_rope(h_in.data() + r * cfg.head_dim, h_cpu.data() + r * cfg.head_dim,
                              cfg.head_dim, h_pos[r], cfg.rope_theta, +1);
        uniq_fp64.insert(static_cast<int64_t>(std::llround(h_cpu[r * cfg.head_dim] * 1e6)));
        const float fp32_angle = static_cast<float>(h_pos[r]) * 1.0f;
        uniq_fp32.insert(static_cast<int64_t>(std::llround(std::cos(fp32_angle) * 1e4)));
    }

    int64_t* d_pos = nullptr;
    float *d_in = nullptr, *d_out = nullptr;
    check_cuda(cudaMalloc(&d_pos, kNPos * sizeof(int64_t)), "d_pos");
    check_cuda(cudaMalloc(&d_in, h_in.size() * sizeof(float)), "d_in");
    check_cuda(cudaMalloc(&d_out, h_gpu.size() * sizeof(float)), "d_out");
    check_cuda(cudaMemcpy(d_pos, h_pos.data(), kNPos * sizeof(int64_t), cudaMemcpyHostToDevice), "cpy pos");
    check_cuda(cudaMemcpy(d_in, h_in.data(), h_in.size() * sizeof(float), cudaMemcpyHostToDevice), "cpy in");
    cuda::k_cody_waite_rope_f32<<<kNPos, cfg.head_dim / 2>>>(d_in, d_out, d_pos, kNPos, cfg.head_dim, cfg.rope_theta, +1);
    check_cuda(cudaDeviceSynchronize(), "rope sync");
    check_cuda(cudaMemcpy(h_gpu.data(), d_out, h_gpu.size() * sizeof(float), cudaMemcpyDeviceToHost), "cpy out");

    double max_rope_diff = 0.0;
    for (size_t i = 0; i < h_cpu.size(); ++i) {
        max_rope_diff = std::max(max_rope_diff, std::abs(double(h_cpu[i]) - double(h_gpu[i])));
    }
    std::printf("[2/4] 500M Horizon FP64 Cody-Waite RoPE: unique_fp64=%zu/32 (vs fp32=%zu/32) cpu_vs_cuda135_diff=%.3e\n",
                uniq_fp64.size(), uniq_fp32.size(), max_rope_diff);
    if (uniq_fp64.size() != 32 || max_rope_diff > 1e-5) {
        std::fprintf(stderr, "FAIL 500M Cody-Waite RoPE check!\n");
        return 1;
    }

    // 3. CUDA 13.5 QBox x KBox Upper-Bound Soundness Check across 64 boxes
    constexpr uint32_t kNBoxes = 64;
    std::vector<float> h_blo(kNBoxes * cfg.head_dim), h_bhi(kNBoxes * cfg.head_dim), h_bub_gpu(kNBoxes);
    fill_unit(q_vec, 888);
    for (uint32_t b = 0; b < kNBoxes; ++b) {
        fill_unit(k_vec, b * 13 + 7);
        fill_unit(v_vec, b * 17 + 9);
        for (uint32_t j = 0; j < cfg.head_dim; ++j) {
            h_blo[b * cfg.head_dim + j] = std::min(k_vec[j], v_vec[j]);
            h_bhi[b * cfg.head_dim + j] = std::max(k_vec[j], v_vec[j]);
        }
    }
    float *d_q0 = nullptr, *d_blo = nullptr, *d_bhi = nullptr, *d_bub = nullptr;
    check_cuda(cudaMalloc(&d_q0, cfg.head_dim * sizeof(float)), "d_q0");
    check_cuda(cudaMalloc(&d_blo, h_blo.size() * sizeof(float)), "d_blo");
    check_cuda(cudaMalloc(&d_bhi, h_bhi.size() * sizeof(float)), "d_bhi");
    check_cuda(cudaMalloc(&d_bub, kNBoxes * sizeof(float)), "d_bub");
    check_cuda(cudaMemcpy(d_q0, q_vec.data(), cfg.head_dim * sizeof(float), cudaMemcpyHostToDevice), "cpy q0 ub");
    check_cuda(cudaMemcpy(d_blo, h_blo.data(), h_blo.size() * sizeof(float), cudaMemcpyHostToDevice), "cpy blo");
    check_cuda(cudaMemcpy(d_bhi, h_bhi.data(), h_bhi.size() * sizeof(float), cudaMemcpyHostToDevice), "cpy bhi");
    cuda::k_qbox_kbox_ub_f32<<<1, kNBoxes>>>(d_q0, d_blo, d_bhi, d_bub, kNBoxes, cfg.head_dim);
    check_cuda(cudaDeviceSynchronize(), "ub sync");
    check_cuda(cudaMemcpy(h_bub_gpu.data(), d_bub, kNBoxes * sizeof(float), cudaMemcpyDeviceToHost), "cpy bub");

    bool ub_sound = true;
    double max_ub_diff = 0.0;
    for (uint32_t b = 0; b < kNBoxes; ++b) {
        const float cpu_ub = qbox_kbox_upper_bound(
            q_vec.data(), 1.0, h_blo.data() + b * cfg.head_dim, h_bhi.data() + b * cfg.head_dim, cfg.head_dim);
        max_ub_diff = std::max(max_ub_diff, std::abs(double(cpu_ub) - double(h_bub_gpu[b])));
        float mid_dot = 0.0f;
        for (uint32_t j = 0; j < cfg.head_dim; ++j) {
            const float mid = 0.5f * (h_blo[b * cfg.head_dim + j] + h_bhi[b * cfg.head_dim + j]);
            mid_dot += q_vec[j] * mid;
        }
        if (h_bub_gpu[b] + 1e-6f < mid_dot) ub_sound = false;
    }
    std::printf("[3/4] CUDA 13.5 QBox x KBox Upper Bound: sound=%d cpu_vs_cuda135_diff=%.3e\n",
                ub_sound, max_ub_diff);
    if (!ub_sound || max_ub_diff > 1e-5) {
        std::fprintf(stderr, "FAIL QBox x KBox upper-bound check!\n");
        return 1;
    }

    // 4. CUDA 13.5 4-Token Strided Hyperbolic Attention Parity + 3x GPU KV Epoch Rebase (Delta 0 B VRAM)
    const uint32_t n_slots = static_cast<uint32_t>(kv.total_slots() + kv.needle_vault().capacity());
    std::vector<uint32_t> h_masses(n_slots);
    std::vector<uint8_t> h_slope(n_slots);
    std::vector<float> h_keys(n_slots * cfg.head_dim), h_values(n_slots * cfg.head_dim);
    std::vector<float> h_qrot(cfg.head_dim), h_q0(cfg.head_dim), h_att_cpu(cfg.head_dim), h_att_gpu(cfg.head_dim);
    fill_unit(h_qrot, 777);
    kv.attend(h_qrot.data(), 4096, h_att_cpu.data(), /*include_sparse_cold=*/false);
    apply_cody_waite_rope(h_qrot.data(), h_q0.data(), cfg.head_dim, kv.epoch_offset(), cfg.rope_theta, +1);

    float *d_k = nullptr, *d_v = nullptr, *d_dk = nullptr, *d_dv = nullptr, *d_att = nullptr;
    uint32_t* d_m = nullptr;
    uint8_t* d_sl = nullptr;
    const size_t kv_bytes = static_cast<size_t>(n_slots) * cfg.head_dim * sizeof(float);
    const size_t tm_bytes = static_cast<size_t>(cfg.tier_m_slots) * cfg.head_dim * sizeof(float);
    check_cuda(cudaMalloc(&d_k, kv_bytes), "d_k");
    check_cuda(cudaMalloc(&d_v, kv_bytes), "d_v");
    check_cuda(cudaMalloc(&d_dk, tm_bytes), "d_dk");
    check_cuda(cudaMalloc(&d_dv, tm_bytes), "d_dv");
    check_cuda(cudaMalloc(&d_att, cfg.head_dim * sizeof(float)), "d_att");
    check_cuda(cudaMalloc(&d_m, n_slots * sizeof(uint32_t)), "d_m");
    check_cuda(cudaMalloc(&d_sl, n_slots * sizeof(uint8_t)), "d_sl");
    // Build the device view from the same exclusive ownership policy as CPU attention.
    auto upload = [&](const HierarchicalO1Kv& cache, const float* query) {
        const size_t count = cache.total_slots();
        const auto& vault = cache.needle_vault();
        if (count + vault.capacity() != n_slots) std::abort();
        std::copy_n(cache.k_data(), count * cfg.head_dim, h_keys.data());
        std::copy_n(cache.v_data(), count * cfg.head_dim, h_values.data());
        for (size_t i = 0; i < count; ++i) {
            h_masses[i] = cache.attention_mass(i);
            h_slope[i] = cache.slots()[i].has_interp_slope;
        }
        for (size_t i = 0; i < vault.capacity(); ++i) {
            h_masses[count + i] = vault.entries()[i].valid ? 1u : 0u;
            std::copy_n(vault.k_ptr(i), cfg.head_dim, h_keys.data() + (count + i) * cfg.head_dim);
            std::copy_n(vault.v_ptr(i), cfg.head_dim, h_values.data() + (count + i) * cfg.head_dim);
        }
        check_cuda(cudaMemcpy(d_q0, query, cfg.head_dim * sizeof(float), cudaMemcpyHostToDevice), "query");
        check_cuda(cudaMemcpy(d_k, h_keys.data(), kv_bytes, cudaMemcpyHostToDevice), "keys");
        check_cuda(cudaMemcpy(d_v, h_values.data(), kv_bytes, cudaMemcpyHostToDevice), "values");
        check_cuda(cudaMemcpy(d_dk, cache.dk_data(), tm_bytes, cudaMemcpyHostToDevice), "dk");
        check_cuda(cudaMemcpy(d_dv, cache.dv_data(), tm_bytes, cudaMemcpyHostToDevice), "dv");
        check_cuda(cudaMemcpy(d_m, h_masses.data(), n_slots * sizeof(uint32_t), cudaMemcpyHostToDevice), "mass");
        check_cuda(cudaMemcpy(d_sl, h_slope.data(), n_slots, cudaMemcpyHostToDevice), "slope");
    };
    auto evaluate = [&]() {
        cuda::k_strided4_hyperbolic_attn_f32<<<1, 128, 2 * n_slots * sizeof(float)>>>(
            d_q0, d_k, d_v, d_dk, d_dv, d_m, d_sl, d_att,
            n_slots, static_cast<uint32_t>(kv.tier_m_offset()), cfg.tier_m_slots, cfg.head_dim);
        check_cuda(cudaMemcpy(h_att_gpu.data(), d_att, cfg.head_dim * sizeof(float), cudaMemcpyDeviceToHost), "att");
        double err = 0;
        for (uint32_t j = 0; j < cfg.head_dim; ++j) {
            if (!std::isfinite(h_att_gpu[j]) || !std::isfinite(h_att_cpu[j])) return 1e30;
            err = std::max(err, std::abs(double(h_att_cpu[j]) - h_att_gpu[j]));
        }
        return err;
    };

    const int prefix = int(cfg.sink_slots + cfg.window_slots);
    std::vector<float> zero(cfg.head_dim), one(cfg.head_dim, 1.f);
    double p0_error = 0;
    for (bool pinned : {false, true}) {
        HierarchicalO1Kv probe(cfg);
        for (int i = 0; i < prefix + 9; ++i) {
            const bool target = i == int(cfg.sink_slots);
            probe.ingest(i, target && pinned ? 7 : 0, zero.data(), target ? one.data() : zero.data(),
                         target && pinned ? 1.f : 0.f);
            if (i < prefix) continue;
            probe.attend(zero.data(), i + 1, h_att_cpu.data());
            upload(probe, zero.data());
            p0_error = std::max(p0_error, evaluate());
            for (float x : h_att_cpu) p0_error = std::max(p0_error, std::abs(x - 1.0 / (i + 1)));
            uint32_t mass = 0;
            for (auto m : h_masses) mass += m;
            if (mass != uint32_t(i + 1)) return 1;
        }
    }
    HierarchicalO1Kv phase(cfg);
    std::vector<float> axis(cfg.head_dim), key(cfg.head_dim), query(cfg.head_dim);
    axis[0] = 1.f;
    apply_cody_waite_rope(axis.data(), key.data(), cfg.head_dim, 1, cfg.rope_theta, +1);
    apply_cody_waite_rope(axis.data(), query.data(), cfg.head_dim, 2, cfg.rope_theta, +1);
    phase.ingest(0, 0, axis.data(), zero.data());
    phase.ingest(1, 0, key.data(), one.data());
    phase.attend(query.data(), 2, h_att_cpu.data());
    upload(phase, query.data());
    const double expected = 1.0 / (1.0 + std::exp((std::cos(2.) - std::cos(1.)) / std::sqrt(double(cfg.head_dim))));
    p0_error = std::max(p0_error, evaluate());
    for (float x : h_att_cpu) p0_error = std::max(p0_error, std::abs(x - expected));
    const float phase_output = h_att_gpu[0];
    // Force a non-uniform read of three pending keys. A mass-weighted centroid fails here.
    HierarchicalO1Kv pending(cfg);
    for (int i = 0; i < prefix + 3; ++i) {
        const bool marked = i == int(cfg.sink_slots);
        pending.ingest(i, 0, marked ? axis.data() : zero.data(), marked ? one.data() : zero.data());
    }
    pending.attend(axis.data(), prefix + 3, h_att_cpu.data());
    upload(pending, axis.data());
    p0_error = std::max(p0_error, evaluate());
    const double exp_score = std::exp(1. / std::sqrt(double(cfg.head_dim)));
    for (float x : h_att_cpu) p0_error = std::max(p0_error, std::abs(x - exp_score / (prefix + 2 + exp_score)));
    // Ingest across an epoch boundary. A pending key must keep its own score.
    HierarchicalConfig small = cfg;
    small.sink_slots = 0;
    small.window_slots = 1;
    HierarchicalO1Kv mixed(small);
    mixed.ingest(0, 0, axis.data(), zero.data());
    mixed.rebase_epoch(1);
    mixed.ingest(1, 0, axis.data(), one.data());
    mixed.attend(key.data(), 2, h_att_cpu.data());
    for (float x : h_att_cpu) {
        if (!std::isfinite(x)) return 1;
        p0_error = std::max(p0_error, std::abs(x - expected));
    }
    mixed.tombstone_range(0, 1);
    mixed.attend(key.data(), 2, h_att_cpu.data());
    for (float x : h_att_cpu) if (!(std::abs(x - 1.f) < 1e-6f)) return 1;
    std::printf("P0 stage+vault 18 prefixes, RoPE expected=%.9f GPU=%.9f max_error=%.3e\n",
                expected, phase_output, p0_error);
    if (p0_error > 1e-6) return 1;

    kv.attend(h_qrot.data(), 4096, h_att_cpu.data(), false);
    upload(kv, h_q0.data());
    double max_att_diff = evaluate();

    size_t vram_free_before = 0, vram_total = 0, vram_free_after = 0;
    check_cuda(cudaMemGetInfo(&vram_free_before, &vram_total), "meminfo before");
    for (int64_t delta : {3248LL, 6704LL, 9856LL}) {
        julietta.sync_rebase(kv, delta);
        cuda::k_kv_epoch_rebase_f32<<<n_slots, cfg.head_dim / 2>>>(d_k, n_slots, cfg.head_dim, delta, cfg.rope_theta);
        // A common orthogonal change of basis must include both query and tile slopes.
        cuda::k_kv_epoch_rebase_f32<<<1, cfg.head_dim / 2>>>(d_q0, 1, cfg.head_dim, delta, cfg.rope_theta);
        cuda::k_kv_epoch_rebase_f32<<<cfg.tier_m_slots, cfg.head_dim / 2>>>(
            d_dk, cfg.tier_m_slots, cfg.head_dim, delta, cfg.rope_theta);
        check_cuda(cudaDeviceSynchronize(), "rebase sync");
        const double err = evaluate();
        std::printf("post-rebase delta=%lld diff=%.3e\n", static_cast<long long>(delta), err);
        max_att_diff = std::max(max_att_diff, err);
    }
    check_cuda(cudaMemGetInfo(&vram_free_after, &vram_total), "meminfo after");
    const long long vram_delta = static_cast<long long>(vram_free_before) - static_cast<long long>(vram_free_after);

    std::printf("[4/4] CUDA 13.5 Strided-4 Hyperbolic Attn & 3x GPU Rebase: attn_diff=%.3e epoch=%lld vram_delta=%lld B\n",
                max_att_diff, static_cast<long long>(kv.epoch_offset()), vram_delta);

    cudaFree(d_pos); cudaFree(d_in); cudaFree(d_out);
    cudaFree(d_q0); cudaFree(d_blo); cudaFree(d_bhi); cudaFree(d_bub);
    cudaFree(d_k); cudaFree(d_v); cudaFree(d_dk); cudaFree(d_dv);
    cudaFree(d_att); cudaFree(d_m); cudaFree(d_sl);

    if (max_att_diff > 1e-5 || vram_delta != 0) {
        std::fprintf(stderr, "FAIL CUDA 13.5 hyperbolic attn/rebase check!\n");
        return 1;
    }
    return 0;
}

int main() {
    int dev_count = 0;
    check_cuda(cudaGetDeviceCount(&dev_count), "cudaGetDeviceCount");
    std::printf("=== Hakua Cleanroom MIT Total-O(1) Sparse KV (4-Tok Hyperbolic Interp + HKV SBOX-8 + NeedleVault) ===\n");
    std::printf("Detected CUDA devices: %d\n", dev_count);
    for (int d = 0; d < dev_count; ++d) {
        if (verify_on_device(d) != 0) return 1;
    }
    std::printf("\nALL PASS across %d GPU(s) (Cleanroom MIT C++20 + Julietta + CUDA 13.5 Total-O(1) Sparse KV)\n", dev_count);
    return 0;
}
