// Hakua / Strata Cleanroom CUDA 13.5 + Tensor Core (sm_86 Ampere / sm_120 Blackwell) Oracle Reference.
//
// Compiles cleanly with CUDA 13.5 (nvcc -std=c++20) and verifies every kernel
// against the C11 FP64 golden scalar oracle (oracle_c11.h) on every detected GPU:
//   1. Tensor Core GEMM (nvcuda::wmma::mma_sync 16x16x16, FP16->FP32 & BF16->FP32)
//   2. CUDA 13.5 FlashAttention-4 Online-Softmax Tiled Kernel (causal + softcap)
//   3. CUDA 13.5 GSQ-RCO Fused-Domain Dequant-Dot Kernel (warp-shuffle reduction)
//   4. CUDA 13.5 DSA Lightning Indexer Kernel (ReLU-weighted multi-head scoring)
#include "oracle_c11.h"

#include <cuda_bf16.h>
#include <cuda_fp16.h>
#include <cuda_runtime.h>
#include <mma.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

using namespace nvcuda;

#define CUDA_CHECK(call)                                                                     \
    do {                                                                                     \
        cudaError_t err__ = (call);                                                          \
        if (err__ != cudaSuccess) {                                                          \
            std::fprintf(stderr, "CUDA error %s at %s:%d\n", cudaGetErrorString(err__),      \
                         __FILE__, __LINE__);                                                \
            return 1;                                                                        \
        }                                                                                    \
    } while (0)

__constant__ float c_gsq4_grid[16] = {
    -1.0000f, -0.7850f, -0.6100f, -0.4600f, -0.3300f, -0.2150f, -0.1150f, -0.0350f,
    +0.0350f, +0.1150f, +0.2150f, +0.3300f, +0.4600f, +0.6100f, +0.7850f, +1.0000f
};

// ---------------------------------------------------------------------------
// 1. Tensor Core GEMM Reference (WMMA 16x16x16, FP16/BF16 -> FP32 accumulate)
//    C[M, N] = A[M, K] @ B[K, N]  (M, N, K multiples of 16)
// ---------------------------------------------------------------------------
template <typename T>
__global__ void k_wmma_gemm_16x16x16(
    const T* __restrict__ A, const T* __restrict__ B, float* __restrict__ C,
    int M, int N, int K) {
    const int warp_m = blockIdx.y;
    const int warp_n = blockIdx.x;
    if (warp_m * 16 >= M || warp_n * 16 >= N) return;

    wmma::fragment<wmma::matrix_a, 16, 16, 16, T, wmma::row_major> a_frag;
    wmma::fragment<wmma::matrix_b, 16, 16, 16, T, wmma::row_major> b_frag;
    wmma::fragment<wmma::accumulator, 16, 16, 16, float> c_frag;
    wmma::fill_fragment(c_frag, 0.0f);

    for (int k0 = 0; k0 < K; k0 += 16) {
        wmma::load_matrix_sync(a_frag, A + (warp_m * 16) * K + k0, K);
        wmma::load_matrix_sync(b_frag, B + k0 * N + (warp_n * 16), N);
        wmma::mma_sync(c_frag, a_frag, b_frag, c_frag);
    }
    wmma::store_matrix_sync(C + (warp_m * 16) * N + (warp_n * 16), c_frag, N, wmma::mem_row_major);
}

// ---------------------------------------------------------------------------
// 2. CUDA 13.5 FlashAttention-4 Online-Softmax Kernel (1 block per query row)
// ---------------------------------------------------------------------------
__global__ void k_fa4_online_softmax(
    const float* __restrict__ Q, const float* __restrict__ K, const float* __restrict__ V,
    float* __restrict__ O, int tq, int tk, int d, int dv,
    int causal, int sliding_window, float softcap) {
    const int qi = blockIdx.x;
    const int tid = threadIdx.x;
    if (qi >= tq || tid >= dv) return;

    const float scale = rsqrtf(static_cast<float>(d));
    float m_i = -INFINITY;
    float l_i = 0.0f;
    float acc = 0.0f;

    for (int kj = 0; kj < tk; ++kj) {
        if (causal && kj > qi) break;
        if (sliding_window > 0 && (qi - kj) >= sliding_window) continue;
        float dot = 0.0f;
        for (int c = 0; c < d; ++c) dot += Q[qi * d + c] * K[kj * d + c];
        float sc = dot * scale;
        if (softcap > 0.0f) sc = softcap * tanhf(sc / softcap);
        const float m_new = fmaxf(m_i, sc);
        const float alpha = isfinite(m_i) ? expf(m_i - m_new) : 0.0f;
        const float p = expf(sc - m_new);
        l_i = alpha * l_i + p;
        acc = alpha * acc + p * V[kj * dv + tid];
        m_i = m_new;
    }
    O[qi * dv + tid] = (l_i > 0.0f) ? (acc / l_i) : 0.0f;
}

// ---------------------------------------------------------------------------
// 3. CUDA 13.5 GSQ-RCO Fused-Domain Dequant-Dot Kernel (1 warp per output row)
// ---------------------------------------------------------------------------
__global__ void k_gsq4_rco_gemv(
    const float* __restrict__ scales, const uint8_t* __restrict__ codes,
    const float* __restrict__ x_rot, float* __restrict__ y,
    int rows, int cols, int group_size) {
    const int row = blockIdx.x;
    const int lane = threadIdx.x; // 0..31
    if (row >= rows) return;

    const int n_groups = cols / group_size;
    float acc = 0.0f;
    for (int g = 0; g < n_groups; ++g) {
        const float sc = scales[row * n_groups + g];
        const int base = row * cols + g * group_size;
        const int xbase = g * group_size;
        float gsum = 0.0f;
        for (int i = lane; i < group_size; i += 32) {
            gsum += c_gsq4_grid[codes[base + i] & 15u] * x_rot[xbase + i];
        }
        acc += sc * gsum;
    }
    for (int offset = 16; offset > 0; offset >>= 1) {
        acc += __shfl_down_sync(0xffffffffu, acc, offset);
    }
    if (lane == 0) y[row] = acc;
}

// ---------------------------------------------------------------------------
// 4. CUDA 13.5 DSA Lightning Indexer Kernel
// ---------------------------------------------------------------------------
__global__ void k_dsa_lightning_indexer(
    const float* __restrict__ q_idx, const float* __restrict__ k_idx,
    const float* __restrict__ w_idx, float* __restrict__ out_scores,
    int h_idx, int t_len, int d_idx) {
    const int s = blockIdx.x * blockDim.x + threadIdx.x;
    if (s >= t_len) return;
    float sum = 0.0f;
    for (int h = 0; h < h_idx; ++h) {
        float dot = 0.0f;
        for (int d = 0; d < d_idx; ++d) dot += q_idx[h * d_idx + d] * k_idx[s * d_idx + d];
        if (dot > 0.0f) sum += w_idx[h] * dot;
    }
    out_scores[s] = sum;
}

// 5. CUDA 13.5 FP64 Cody-Waite RoPE (500M horizon) + log(m_r) Mass-Corrected Attention
__global__ void k_oracle_cody_waite_rope_f32(
    const float* __restrict__ in_v, float* __restrict__ out_v,
    int d, int64_t pos, double theta, int sign) {
    const int pair = threadIdx.x;
    if (pair >= (d >> 1)) return;
    constexpr double kTwoPiHi = 6.28318530717958623200;
    constexpr double kTwoPiLo = 2.44929359829470641357e-16;
    const double inv_f = pow(theta, -2.0 * static_cast<double>(pair) / static_cast<double>(d));
    const double ang = static_cast<double>(pos) * inv_f;
    const double k = rint(ang / kTwoPiHi);
    const double rem = (ang - k * kTwoPiHi) - k * kTwoPiLo;
    double s = 0.0, c = 1.0;
    sincos(rem, &s, &c);
    if (sign < 0) s = -s;
    const double x0 = static_cast<double>(in_v[2 * pair]);
    const double x1 = static_cast<double>(in_v[2 * pair + 1]);
    out_v[2 * pair]     = static_cast<float>(x0 * c - x1 * s);
    out_v[2 * pair + 1] = static_cast<float>(x0 * s + x1 * c);
}

static int verify_device(int dev) {
    CUDA_CHECK(cudaSetDevice(dev));
    cudaDeviceProp prop{};
    CUDA_CHECK(cudaGetDeviceProperties(&prop, dev));
    std::printf("=== GPU %d: %s (sm_%d%d, CUDA 13.5 Tensor Core Oracle) ===\n",
                dev, prop.name, prop.major, prop.minor);

    std::mt19937_64 rng(20261225ULL + static_cast<uint64_t>(dev));
    std::normal_distribution<double> nd(0.0, 0.5);

    // --- Test 1: Tensor Core WMMA FP16->FP32 & BF16->FP32 GEMM ---
    const int M = 64, N = 64, K = 64;
    std::vector<double> hA(M * K), hB(K * N), refC(M * N, 0.0);
    std::vector<__half> hA16(M * K), hB16(K * N);
    std::vector<__nv_bfloat16> hAbf(M * K), hBbf(K * N);
    for (int i = 0; i < M * K; ++i) {
        hA[i] = nd(rng);
        hA16[i] = __double2half(hA[i]);
        hAbf[i] = __double2bfloat16(hA[i]);
    }
    for (int i = 0; i < K * N; ++i) {
        hB[i] = nd(rng);
        hB16[i] = __double2half(hB[i]);
        hBbf[i] = __double2bfloat16(hB[i]);
    }
    for (int m = 0; m < M; ++m)
        for (int n = 0; n < N; ++n) {
            double acc = 0.0;
            for (int k = 0; k < K; ++k) acc += hA[m * K + k] * hB[k * N + n];
            refC[m * N + n] = acc;
        }

    __half *dA16 = nullptr, *dB16 = nullptr;
    __nv_bfloat16 *dAbf = nullptr, *dBbf = nullptr;
    float* dC = nullptr;
    CUDA_CHECK(cudaMalloc(&dA16, M * K * sizeof(__half)));
    CUDA_CHECK(cudaMalloc(&dB16, K * N * sizeof(__half)));
    CUDA_CHECK(cudaMalloc(&dAbf, M * K * sizeof(__nv_bfloat16)));
    CUDA_CHECK(cudaMalloc(&dBbf, K * N * sizeof(__nv_bfloat16)));
    CUDA_CHECK(cudaMalloc(&dC, M * N * sizeof(float)));
    CUDA_CHECK(cudaMemcpy(dA16, hA16.data(), M * K * sizeof(__half), cudaMemcpyHostToDevice));
    CUDA_CHECK(cudaMemcpy(dB16, hB16.data(), K * N * sizeof(__half), cudaMemcpyHostToDevice));
    CUDA_CHECK(cudaMemcpy(dAbf, hAbf.data(), M * K * sizeof(__nv_bfloat16), cudaMemcpyHostToDevice));
    CUDA_CHECK(cudaMemcpy(dBbf, hBbf.data(), K * N * sizeof(__nv_bfloat16), cudaMemcpyHostToDevice));

    dim3 grid(N / 16, M / 16);
    k_wmma_gemm_16x16x16<__half><<<grid, 32>>>(dA16, dB16, dC, M, N, K);
    CUDA_CHECK(cudaDeviceSynchronize());
    std::vector<float> outC16(M * N), outCbf(M * N);
    CUDA_CHECK(cudaMemcpy(outC16.data(), dC, M * N * sizeof(float), cudaMemcpyDeviceToHost));

    k_wmma_gemm_16x16x16<__nv_bfloat16><<<grid, 32>>>(dAbf, dBbf, dC, M, N, K);
    CUDA_CHECK(cudaDeviceSynchronize());
    CUDA_CHECK(cudaMemcpy(outCbf.data(), dC, M * N * sizeof(float), cudaMemcpyDeviceToHost));

    double fp16_err = 0.0, bf16_err = 0.0;
    for (int i = 0; i < M * N; ++i) {
        fp16_err = std::max(fp16_err, std::fabs(refC[i] - static_cast<double>(outC16[i])));
        bf16_err = std::max(bf16_err, std::fabs(refC[i] - static_cast<double>(outCbf[i])));
    }
    cudaFree(dA16); cudaFree(dB16); cudaFree(dAbf); cudaFree(dBbf); cudaFree(dC);

    // --- Test 2: CUDA 13.5 FlashAttention-4 Online Softmax vs C11 FP64 ---
    const int TQ = 32, TK = 32, D = 16, DV = 16;
    std::vector<double> hQ(TQ * D), hK(TK * D), hV(TK * DV), refO(TQ * DV);
    std::vector<float> fQ(TQ * D), fK(TK * D), fV(TK * DV), gpuO(TQ * DV);
    for (int i = 0; i < TQ * D; ++i) { hQ[i] = nd(rng); fQ[i] = static_cast<float>(hQ[i]); }
    for (int i = 0; i < TK * D; ++i) { hK[i] = nd(rng); fK[i] = static_cast<float>(hK[i]); }
    for (int i = 0; i < TK * DV; ++i) { hV[i] = nd(rng); fV[i] = static_cast<float>(hV[i]); }
    strata_oracle_fa4_tiled_f64(hQ.data(), hK.data(), hV.data(), refO.data(), TQ, TK, D, DV, 8, 8, true, 12, 30.0);

    float *dQ = nullptr, *dK = nullptr, *dV = nullptr, *dO = nullptr;
    CUDA_CHECK(cudaMalloc(&dQ, TQ * D * sizeof(float)));
    CUDA_CHECK(cudaMalloc(&dK, TK * D * sizeof(float)));
    CUDA_CHECK(cudaMalloc(&dV, TK * DV * sizeof(float)));
    CUDA_CHECK(cudaMalloc(&dO, TQ * DV * sizeof(float)));
    CUDA_CHECK(cudaMemcpy(dQ, fQ.data(), TQ * D * sizeof(float), cudaMemcpyHostToDevice));
    CUDA_CHECK(cudaMemcpy(dK, fK.data(), TK * D * sizeof(float), cudaMemcpyHostToDevice));
    CUDA_CHECK(cudaMemcpy(dV, fV.data(), TK * DV * sizeof(float), cudaMemcpyHostToDevice));
    k_fa4_online_softmax<<<TQ, DV>>>(dQ, dK, dV, dO, TQ, TK, D, DV, 1, 12, 30.0f);
    CUDA_CHECK(cudaDeviceSynchronize());
    CUDA_CHECK(cudaMemcpy(gpuO.data(), dO, TQ * DV * sizeof(float), cudaMemcpyDeviceToHost));
    double fa4_err = 0.0;
    for (int i = 0; i < TQ * DV; ++i) fa4_err = std::max(fa4_err, std::fabs(refO[i] - static_cast<double>(gpuO[i])));
    cudaFree(dQ); cudaFree(dK); cudaFree(dV); cudaFree(dO);

    // --- Test 3: CUDA 13.5 GSQ-RCO Fused GEMV vs C11 FP64 ---
    const int ROWS = 32, COLS = 128, GRP = 32;
    std::vector<double> hW(ROWS * COLS), hX(COLS), hXrot(COLS), refY(ROWS);
    for (double& v : hW) v = nd(rng);
    for (double& v : hX) v = nd(rng);
    strata_oracle_rco_hadamard_f64(hX.data(), hXrot.data(), COLS, GRP);
    std::vector<float> fXrot(COLS), hScales(ROWS * (COLS / GRP)), gpuY(ROWS);
    std::vector<uint8_t> hCodes(ROWS * COLS);
    for (int i = 0; i < COLS; ++i) fXrot[i] = static_cast<float>(hXrot[i]);
    for (int r = 0; r < ROWS; ++r) {
        strata_oracle_gsq4_quantize_f64(hW.data() + r * COLS, COLS, GRP, GRP,
                                        hScales.data() + r * (COLS / GRP), hCodes.data() + r * COLS);
        refY[r] = strata_oracle_gsq4_vec_dot_fused_f64(
            hScales.data() + r * (COLS / GRP), hCodes.data() + r * COLS, hX.data(), COLS, GRP, GRP);
    }
    float *dSc = nullptr, *dXr = nullptr, *dY = nullptr;
    uint8_t* dCd = nullptr;
    CUDA_CHECK(cudaMalloc(&dSc, hScales.size() * sizeof(float)));
    CUDA_CHECK(cudaMalloc(&dCd, hCodes.size() * sizeof(uint8_t)));
    CUDA_CHECK(cudaMalloc(&dXr, COLS * sizeof(float)));
    CUDA_CHECK(cudaMalloc(&dY, ROWS * sizeof(float)));
    CUDA_CHECK(cudaMemcpy(dSc, hScales.data(), hScales.size() * sizeof(float), cudaMemcpyHostToDevice));
    CUDA_CHECK(cudaMemcpy(dCd, hCodes.data(), hCodes.size() * sizeof(uint8_t), cudaMemcpyHostToDevice));
    CUDA_CHECK(cudaMemcpy(dXr, fXrot.data(), COLS * sizeof(float), cudaMemcpyHostToDevice));
    k_gsq4_rco_gemv<<<ROWS, 32>>>(dSc, dCd, dXr, dY, ROWS, COLS, GRP);
    CUDA_CHECK(cudaDeviceSynchronize());
    CUDA_CHECK(cudaMemcpy(gpuY.data(), dY, ROWS * sizeof(float), cudaMemcpyDeviceToHost));
    double gsq_err = 0.0;
    for (int r = 0; r < ROWS; ++r) gsq_err = std::max(gsq_err, std::fabs(refY[r] - static_cast<double>(gpuY[r])));
    cudaFree(dSc); cudaFree(dCd); cudaFree(dXr); cudaFree(dY);

    // --- Test 4: CUDA 13.5 DSA Lightning Indexer vs C11 FP64 ---
    const int HI = 8, TL = 64, DI = 16;
    std::vector<double> hQi(HI * DI), hKi(TL * DI), hWi(HI), refIdx(TL);
    std::vector<float> fQi(HI * DI), fKi(TL * DI), fWi(HI), gpuIdx(TL);
    for (int i = 0; i < HI * DI; ++i) { hQi[i] = nd(rng); fQi[i] = static_cast<float>(hQi[i]); }
    for (int i = 0; i < TL * DI; ++i) { hKi[i] = nd(rng); fKi[i] = static_cast<float>(hKi[i]); }
    for (int i = 0; i < HI; ++i) { hWi[i] = 0.5 + std::fabs(nd(rng)); fWi[i] = static_cast<float>(hWi[i]); }
    strata_oracle_dsa_lightning_f64(hQi.data(), hKi.data(), hWi.data(), HI, TL, DI, refIdx.data());
    float *dQi = nullptr, *dKi = nullptr, *dWi = nullptr, *dIdx = nullptr;
    CUDA_CHECK(cudaMalloc(&dQi, HI * DI * sizeof(float)));
    CUDA_CHECK(cudaMalloc(&dKi, TL * DI * sizeof(float)));
    CUDA_CHECK(cudaMalloc(&dWi, HI * sizeof(float)));
    CUDA_CHECK(cudaMalloc(&dIdx, TL * sizeof(float)));
    CUDA_CHECK(cudaMemcpy(dQi, fQi.data(), HI * DI * sizeof(float), cudaMemcpyHostToDevice));
    CUDA_CHECK(cudaMemcpy(dKi, fKi.data(), TL * DI * sizeof(float), cudaMemcpyHostToDevice));
    CUDA_CHECK(cudaMemcpy(dWi, fWi.data(), HI * sizeof(float), cudaMemcpyHostToDevice));
    k_dsa_lightning_indexer<<<(TL + 63) / 64, 64>>>(dQi, dKi, dWi, dIdx, HI, TL, DI);
    CUDA_CHECK(cudaDeviceSynchronize());
    CUDA_CHECK(cudaMemcpy(gpuIdx.data(), dIdx, TL * sizeof(float), cudaMemcpyDeviceToHost));
    double dsa_err = 0.0;
    for (int s = 0; s < TL; ++s) dsa_err = std::max(dsa_err, std::fabs(refIdx[s] - static_cast<double>(gpuIdx[s])));
    cudaFree(dQi); cudaFree(dKi); cudaFree(dWi); cudaFree(dIdx);

    // --- Test 5: CUDA 13.5 FP64 Cody-Waite RoPE @ 500M horizon vs C11 FP64 ---
    constexpr int CW_D = 64;
    constexpr int64_t CW_POS = 500000000LL;
    std::vector<double> hCwInD(CW_D), hCwRefD(CW_D);
    std::vector<float> hCwInF(CW_D), hCwGpuF(CW_D);
    for (int i = 0; i < CW_D; ++i) { hCwInD[i] = nd(rng); hCwInF[i] = static_cast<float>(hCwInD[i]); }
    strata_oracle_cody_waite_rope_f64(hCwInD.data(), hCwRefD.data(), CW_D, CW_POS, 1000000.0, +1);
    float *dCwIn = nullptr, *dCwOut = nullptr;
    CUDA_CHECK(cudaMalloc(&dCwIn, CW_D * sizeof(float)));
    CUDA_CHECK(cudaMalloc(&dCwOut, CW_D * sizeof(float)));
    CUDA_CHECK(cudaMemcpy(dCwIn, hCwInF.data(), CW_D * sizeof(float), cudaMemcpyHostToDevice));
    k_oracle_cody_waite_rope_f32<<<1, CW_D / 2>>>(dCwIn, dCwOut, CW_D, CW_POS, 1000000.0, +1);
    CUDA_CHECK(cudaDeviceSynchronize());
    CUDA_CHECK(cudaMemcpy(hCwGpuF.data(), dCwOut, CW_D * sizeof(float), cudaMemcpyDeviceToHost));
    double cw_err = 0.0;
    for (int i = 0; i < CW_D; ++i) cw_err = std::max(cw_err, std::fabs(hCwRefD[i] - static_cast<double>(hCwGpuF[i])));
    cudaFree(dCwIn); cudaFree(dCwOut);

    const bool ok = (fp16_err < 1e-2) && (bf16_err < 5e-2) && (fa4_err < 1e-5) &&
                    (gsq_err < 1e-4) && (dsa_err < 1e-4) && (cw_err < 1e-5);
    std::printf(
        "  %s | wmma_fp16=%.2e wmma_bf16=%.2e fa4=%.2e gsq_rco=%.2e dsa=%.2e cw500m=%.2e\n",
        ok ? "PASS" : "FAIL", fp16_err, bf16_err, fa4_err, gsq_err, dsa_err, cw_err);
    return ok ? 0 : 1;
}

int main() {
    int count = 0;
    CUDA_CHECK(cudaGetDeviceCount(&count));
    if (count <= 0) {
        std::fprintf(stderr, "No CUDA GPU detected\n");
        return 1;
    }
    int rc = 0;
    for (int dev = 0; dev < count; ++dev) {
        if (verify_device(dev) != 0) rc = 1;
    }
    return rc;
}
