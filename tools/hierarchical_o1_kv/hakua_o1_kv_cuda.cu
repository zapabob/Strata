// tools/hierarchical_o1_kv/hakua_o1_kv_cuda.cu
// Cleanroom MIT CUDA 13.5 kernels + C++20 / Julietta / Real-GPU verification harness
// for Strict Total-O(1) Hierarchical KV-Cache.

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

// Kernel 3: Phase-Aligned Attention with +log(m_r) Denominator Mass Correction
__global__ void k_mass_corrected_attn_f32(
    const float* __restrict__ q0,
    const float* __restrict__ k0_slots,
    const float* __restrict__ v_slots,
    const uint32_t* __restrict__ masses,
    float* __restrict__ out_v,
    uint32_t n_slots,
    uint32_t head_dim)
{
    extern __shared__ float smem[];
    float* s_logits = smem; // [n_slots]
    const uint32_t tid = threadIdx.x;
    const float inv_sqrt_d = rsqrtf(static_cast<float>(head_dim));

    for (uint32_t i = tid; i < n_slots; i += blockDim.x) {
        const uint32_t m = masses[i];
        if (m == 0) {
            s_logits[i] = -1e30f;
            continue;
        }
        const float* kb = k0_slots + static_cast<size_t>(i) * head_dim;
        float dot = 0.0f;
        for (uint32_t j = 0; j < head_dim; ++j) dot = fmaf(q0[j], kb[j], dot);
        s_logits[i] = dot * inv_sqrt_d + logf(static_cast<float>(m));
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
            if (p != 0.0f) acc = fmaf(p, v_slots[static_cast<size_t>(i) * head_dim + j], acc);
        }
        out_v[j] = acc;
    }
}

}  // namespace hakua::o1kv::cuda

static void check_cuda(cudaError_t err, const char* what) {
    if (err != cudaSuccess) {
        std::fprintf(stderr, "CUDA FAIL (%s): %s\n", what, cudaGetErrorString(err));
        std::exit(1);
    }
}

int main() {
    using namespace hakua::o1kv;

    int dev_count = 0;
    check_cuda(cudaGetDeviceCount(&dev_count), "cudaGetDeviceCount");
    cudaDeviceProp prop{};
    check_cuda(cudaGetDeviceProperties(&prop, 0), "cudaGetDeviceProperties");
    std::printf("=== Hakua Cleanroom MIT Total-O(1) Hierarchical KV (C++20 + Julietta + CUDA 13.5) ===\n");
    std::printf("GPU 0: %s (sm_%d%d, %.1f GiB)\n", prop.name, prop.major, prop.minor,
                static_cast<double>(prop.totalGlobalMem) / (1024.0 * 1024.0 * 1024.0));

    // 1. C++20 Hierarchical O(1) KV + Revision + Revocation + Dual Abstention + Julietta Bridge
    HierarchicalConfig cfg{};
    cfg.head_dim = 64;
    HierarchicalO1Kv kv(cfg);
    const size_t bytes_before = kv.fixed_bytes();

    std::vector<float> k_vec(cfg.head_dim), v_vec(cfg.head_dim), q_vec(cfg.head_dim);
    auto fill_unit = [&](std::vector<float>& dst, uint32_t seed) {
        double n2 = 0.0;
        for (uint32_t j = 0; j < cfg.head_dim; ++j) {
            dst[j] = std::sin(0.31f * static_cast<float>(seed * 7 + j + 1));
            n2 += dst[j] * dst[j];
        }
        const float inv = static_cast<float>(1.0 / (std::sqrt(n2) + 1e-9));
        for (float& x : dst) x *= inv;
    };

    // Ingest 4096 tokens (triggers Tier-0 -> Tier-M 4x -> Tier-L 16x coarsening) + anchor key_id=42
    JuliettaO1Bridge julietta{};
    std::vector<float> anchor42_k0(cfg.head_dim), anchor42_krot(cfg.head_dim);
    fill_unit(anchor42_k0, 42);
    apply_cody_waite_rope(anchor42_k0.data(), anchor42_krot.data(), cfg.head_dim, 123, cfg.rope_theta, +1);

    for (int64_t t = 0; t < 4096; ++t) {
        julietta.push_token(static_cast<int32_t>(t & 0xFFFF));
        if (t == 123) {
            fill_unit(v_vec, 420);
            kv.ingest(t, 42, anchor42_krot.data(), v_vec.data(), 0.95f);
        } else {
            fill_unit(k_vec, static_cast<uint32_t>(t + 100));
            fill_unit(v_vec, static_cast<uint32_t>(t + 500));
            kv.ingest(t, 0, k_vec.data(), v_vec.data(), 0.0f);
        }
    }
    const size_t bytes_after = kv.fixed_bytes();
    const auto r_hit = kv.recall_anchor(anchor42_k0.data());
    fill_unit(q_vec, 999999);
    const auto r_miss = kv.recall_anchor(q_vec.data());
    const bool revoked = kv.revoke(42);
    const auto r_revoked = kv.recall_anchor(anchor42_k0.data());

    // Julietta Cayley norm preservation test
    float cx0 = 0.6f, cx1 = 0.8f;
    for (int s = 0; s < 1000; ++s) JuliettaO1Bridge::cayley_rotate_pair(cx0, cx1, 0.13);
    const double cayley_norm_err = std::abs(std::sqrt(double(cx0) * cx0 + double(cx1) * cx1) - 1.0);

    std::printf("[1/3] C++20 O(1) KV & Julietta: delta_bytes=%zu hit=%d(pos=%lld,sim=%.3f) abstain_miss=%d revoked=%d abstain_after_revoke=%d cayley_err=%.2e\n",
                bytes_after - bytes_before, !r_hit.abstained, static_cast<long long>(r_hit.matched_pos),
                r_hit.best_sim, r_miss.abstained, revoked, r_revoked.abstained, cayley_norm_err);
    if (bytes_after != bytes_before || r_hit.abstained || r_hit.matched_pos != 123 ||
        !r_miss.abstained || !revoked || !r_revoked.abstained || cayley_norm_err > 1e-5) {
        std::fprintf(stderr, "FAIL C++20 O(1) KV check!\n");
        return 1;
    }

    // 2. FP64 Cody-Waite RoPE @ 500,000,000 horizon (CPU vs CUDA 13.5 parity + 32/32 unique phases vs FP32 collapse)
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
    std::printf("[2/3] 500M Horizon FP64 Cody-Waite RoPE: unique_fp64=%zu/32 (vs fp32=%zu/32) cpu_vs_cuda135_diff=%.3e\n",
                uniq_fp64.size(), uniq_fp32.size(), max_rope_diff);
    if (uniq_fp64.size() != 32 || max_rope_diff > 1e-5) {
        std::fprintf(stderr, "FAIL 500M Cody-Waite RoPE check!\n");
        return 1;
    }

    // 3. CUDA 13.5 Mass-Corrected Attention (+log m_r) parity + 3x GPU KV Epoch Rebase (Delta 0 B VRAM)
    const uint32_t n_slots = static_cast<uint32_t>(kv.total_slots());
    std::vector<uint32_t> h_masses(n_slots);
    for (uint32_t i = 0; i < n_slots; ++i) h_masses[i] = kv.slots()[i].revoked ? 0u : kv.slots()[i].mass;

    std::vector<float> h_qrot(cfg.head_dim), h_q0(cfg.head_dim), h_att_cpu(cfg.head_dim), h_att_gpu(cfg.head_dim);
    fill_unit(h_qrot, 777);
    kv.attend(h_qrot.data(), 4096, h_att_cpu.data());
    apply_cody_waite_rope(h_qrot.data(), h_q0.data(), cfg.head_dim, 4096 - kv.epoch_offset(), cfg.rope_theta, -1);

    float *d_q0 = nullptr, *d_k = nullptr, *d_v = nullptr, *d_att = nullptr;
    uint32_t* d_m = nullptr;
    const size_t kv_bytes = static_cast<size_t>(n_slots) * cfg.head_dim * sizeof(float);
    check_cuda(cudaMalloc(&d_q0, cfg.head_dim * sizeof(float)), "d_q0");
    check_cuda(cudaMalloc(&d_k, kv_bytes), "d_k");
    check_cuda(cudaMalloc(&d_v, kv_bytes), "d_v");
    check_cuda(cudaMalloc(&d_att, cfg.head_dim * sizeof(float)), "d_att");
    check_cuda(cudaMalloc(&d_m, n_slots * sizeof(uint32_t)), "d_m");
    check_cuda(cudaMemcpy(d_q0, h_q0.data(), cfg.head_dim * sizeof(float), cudaMemcpyHostToDevice), "cpy q0");
    check_cuda(cudaMemcpy(d_k, kv.k_data(), kv_bytes, cudaMemcpyHostToDevice), "cpy k");
    check_cuda(cudaMemcpy(d_v, kv.v_data(), kv_bytes, cudaMemcpyHostToDevice), "cpy v");
    check_cuda(cudaMemcpy(d_m, h_masses.data(), n_slots * sizeof(uint32_t), cudaMemcpyHostToDevice), "cpy m");

    cuda::k_mass_corrected_attn_f32<<<1, 128, n_slots * sizeof(float)>>>(d_q0, d_k, d_v, d_m, d_att, n_slots, cfg.head_dim);
    check_cuda(cudaDeviceSynchronize(), "attn sync");
    check_cuda(cudaMemcpy(h_att_gpu.data(), d_att, cfg.head_dim * sizeof(float), cudaMemcpyDeviceToHost), "cpy att");

    double max_att_diff = 0.0;
    for (uint32_t j = 0; j < cfg.head_dim; ++j) {
        max_att_diff = std::max(max_att_diff, std::abs(double(h_att_cpu[j]) - double(h_att_gpu[j])));
    }

    // 3 consecutive GPU KV Epoch Rebases (delta=3248, 6704, 9856) with Delta 0 B VRAM growth
    size_t vram_free_before = 0, vram_total = 0, vram_free_after = 0;
    check_cuda(cudaMemGetInfo(&vram_free_before, &vram_total), "meminfo before");
    for (int64_t delta : {3248LL, 6704LL, 9856LL}) {
        julietta.sync_rebase(kv, delta);
        cuda::k_kv_epoch_rebase_f32<<<n_slots, cfg.head_dim / 2>>>(d_k, n_slots, cfg.head_dim, delta, cfg.rope_theta);
        check_cuda(cudaDeviceSynchronize(), "rebase sync");
    }
    check_cuda(cudaMemGetInfo(&vram_free_after, &vram_total), "meminfo after");
    const long long vram_delta = static_cast<long long>(vram_free_before) - static_cast<long long>(vram_free_after);

    std::printf("[3/3] CUDA 13.5 log(m_r) Attn & 3x GPU KV Rebase: attn_diff=%.3e epoch=%lld vram_delta=%lld B\n",
                max_att_diff, static_cast<long long>(kv.epoch_offset()), vram_delta);

    cudaFree(d_pos); cudaFree(d_in); cudaFree(d_out);
    cudaFree(d_q0); cudaFree(d_k); cudaFree(d_v); cudaFree(d_att); cudaFree(d_m);

    if (max_att_diff > 1e-5 || vram_delta != 0) {
        std::fprintf(stderr, "FAIL CUDA 13.5 attn/rebase check!\n");
        return 1;
    }
    std::printf("ALL PASS (Cleanroom MIT C++20 + Julietta + CUDA 13.5 Total-O(1) Hierarchical KV)\n");
    return 0;
}
