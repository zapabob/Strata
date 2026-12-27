// tools/hierarchical_o1_kv/test_o1_prefill_overlap.cu
// Cleanroom MIT Real-GPU Benchmark & Verifier:
// O(1) Direct-Mapped Engram/N-gram Search + Prefill-Overlapped Read & H2D Latency Hiding (CUDA 13.5).

#include "../../engine/include/strata/core/o1_prefill_engram.hpp"

#include <cublas_v2.h>
#include <cuda_fp16.h>
#include <cuda_runtime.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

static void chk(cudaError_t e, const char* w) {
    if (e != cudaSuccess) { std::fprintf(stderr, "CUDA FAIL (%s): %s\n", w, cudaGetErrorString(e)); std::exit(1); }
}
static void chk_cb(cublasStatus_t s, const char* w) {
    if (s != CUBLAS_STATUS_SUCCESS) { std::fprintf(stderr, "cuBLAS FAIL (%s): %d\n", w, int(s)); std::exit(1); }
}

int main(int argc, char** argv) {
    using namespace strata::core;
    int dev = (argc > 1) ? std::atoi(argv[1]) : 0;
    chk(cudaSetDevice(dev), "setdev");
    cudaDeviceProp prop{};
    chk(cudaGetDeviceProperties(&prop, dev), "props");
    std::printf("=== Hakua O(1) Search + Prefill-Hidden Engram Read Overlap (CUDA 13.5) ===\n");
    std::printf("GPU %d: %s (sm_%d%d, asyncEngineCount=%d)\n", dev, prop.name, prop.major, prop.minor, prop.asyncEngineCount);

    constexpr size_t kRowBytes = 272;         // Exact DSV4.1-Flash-1214 Q8_0 Engram row (256 dims = 8 blocks * 34 B)
    constexpr size_t kPromptTokens = 512;     // Prefill batch
    constexpr size_t kCacheSlots = 4096;      // Strict O(1) bounded direct-mapped cache (~1.1 MiB)
    constexpr size_t kBackStoreRows = 65536;  // Backing RAM/NVMe-simulated Engram table (~17.8 MiB)

    std::vector<uint8_t> backing(kBackStoreRows * kRowBytes);
    for (size_t i = 0; i < backing.size(); ++i) backing[i] = static_cast<uint8_t>((i * 131 + 17) & 0xFF);

    std::vector<uint64_t> prompt_keys(kPromptTokens);
    for (size_t i = 0; i < kPromptTokens; ++i) {
        prompt_keys[i] = o1_ngram_key(static_cast<int32_t>(i + 1), static_cast<int32_t>(i + 2),
                                      static_cast<int32_t>(i + 3), static_cast<int32_t>(i + 4), 4);
    }

    auto fetch_row = [&](uint64_t key, uint8_t* dst) {
        // O(1) direct index into backing store + simulate ~1.5 us NVMe/RAM gather latency per miss
        const size_t idx = static_cast<size_t>(key % kBackStoreRows);
        std::memcpy(dst, backing.data() + idx * kRowBytes, kRowBytes);
        volatile uint64_t spin = key;
        for (int s = 0; s < 180; ++s) spin = o1_mix64(spin);
        (void)spin;
    };

    // Setup Layer 0 Prefill GEMM (8192 x 512 x 4096 FP16-accum TC) + non-blocking H2D copy stream
    constexpr int M = 8192, K = 4096, N = static_cast<int>(kPromptTokens);
    __half *dW = nullptr, *dA = nullptr, *dC = nullptr;
    uint8_t *hPinned = nullptr, *dEngram = nullptr;
    chk(cudaMalloc(&dW, size_t(M) * K * sizeof(__half)), "dW");
    chk(cudaMalloc(&dA, size_t(K) * N * sizeof(__half)), "dA");
    chk(cudaMalloc(&dC, size_t(M) * N * sizeof(__half)), "dC");
    chk(cudaMemset(dW, 0x3C, size_t(M) * K * sizeof(__half)), "memset W");
    chk(cudaMemset(dA, 0x3C, size_t(K) * N * sizeof(__half)), "memset A");
    chk(cudaHostAlloc(&hPinned, kPromptTokens * kRowBytes, cudaHostAllocDefault), "pinned");
    chk(cudaMalloc(&dEngram, kPromptTokens * kRowBytes), "dEngram");

    cudaStream_t compute_s{}, copy_s{};
    chk(cudaStreamCreateWithFlags(&compute_s, cudaStreamNonBlocking), "compute_s");
    chk(cudaStreamCreateWithFlags(&copy_s, cudaStreamNonBlocking), "copy_s");
    cudaEvent_t h2d_done{};
    chk(cudaEventCreateWithFlags(&h2d_done, cudaEventDisableTiming), "ev");

    cublasHandle_t cb{};
    chk_cb(cublasCreate(&cb), "cb");
    chk_cb(cublasSetStream(cb, compute_s), "cb_stream");
    const __half alpha = __float2half(1.0f), beta = __float2half(0.0f);

    auto run_layer0_prefill = [&]() {
        // Realistic Layer 0 Prefill: 4 GEMMs (QKV + O + Gate/Up + Down) on compute_stream
        for (int g = 0; g < 4; ++g) {
            chk_cb(cublasGemmEx(cb, CUBLAS_OP_T, CUBLAS_OP_N, M, N, K,
                                &alpha, dW, CUDA_R_16F, K, dA, CUDA_R_16F, K,
                                &beta, dC, CUDA_R_16F, M, CUBLAS_COMPUTE_16F, CUBLAS_GEMM_DEFAULT_TENSOR_OP), "gemm");
        }
    };

    // Warmup
    run_layer0_prefill();
    chk(cudaDeviceSynchronize(), "warm");

    // 1. Baseline: Serial (Foreground O(1) Gather + H2D, THEN Layer 0 Prefill)
    std::vector<uint8_t> serial_check(kPromptTokens * kRowBytes);
    auto t0 = std::chrono::steady_clock::now();
    for (size_t i = 0; i < kPromptTokens; ++i) fetch_row(prompt_keys[i], hPinned + i * kRowBytes);
    chk(cudaMemcpy(dEngram, hPinned, kPromptTokens * kRowBytes, cudaMemcpyHostToDevice), "serial h2d");
    run_layer0_prefill();
    chk(cudaStreamSynchronize(compute_s), "serial sync");
    auto t1 = std::chrono::steady_clock::now();
    const double serial_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    chk(cudaMemcpy(serial_check.data(), dEngram, kPromptTokens * kRowBytes, cudaMemcpyDeviceToHost), "d2h serial");

    // 2. O(1) Prefill-Hidden Overlapped:
    //    Launch O(1) Engram background gather + Layer 0 Prefill GEMMs simultaneously;
    //    when Layer 0 finishes on GPU, await_prefill_batch() sees read already done (exposed_wait ~ 0 us)!
    O1PrefillHiddenReader reader(kCacheSlots, kRowBytes, kPromptTokens);
    O1PrefillStats st{};
    auto o0 = std::chrono::steady_clock::now();
    reader.launch_prefill_prefetch(prompt_keys, fetch_row);
    run_layer0_prefill();
    chk(cudaStreamSynchronize(compute_s), "layer0 done");
    const uint8_t* staged = reader.await_prefill_batch(&st);
    std::memcpy(hPinned, staged, kPromptTokens * kRowBytes);
    chk(cudaMemcpyAsync(dEngram, hPinned, kPromptTokens * kRowBytes, cudaMemcpyHostToDevice, copy_s), "async h2d");
    chk(cudaEventRecord(h2d_done, copy_s), "rec");
    chk(cudaStreamWaitEvent(compute_s, h2d_done, 0), "wait");
    chk(cudaStreamSynchronize(compute_s), "ov sync");
    auto o1 = std::chrono::steady_clock::now();
    const double overlap_ms = std::chrono::duration<double, std::milli>(o1 - o0).count();

    // Verify bit-exact parity
    std::vector<uint8_t> ov_check(kPromptTokens * kRowBytes);
    chk(cudaMemcpy(ov_check.data(), dEngram, kPromptTokens * kRowBytes, cudaMemcpyDeviceToHost), "d2h ov");
    const bool exact = (std::memcmp(serial_check.data(), ov_check.data(), serial_check.size()) == 0);

    // Run 2nd prefill (warm O(1) 4-way cache hit check)
    O1PrefillStats st_warm{};
    reader.launch_prefill_prefetch(prompt_keys, fetch_row);
    run_layer0_prefill();
    chk(cudaStreamSynchronize(compute_s), "warm2 layer0");
    (void)reader.await_prefill_batch(&st_warm);

    std::printf("[1/3] Serial (Exposed Read + H2D + Layer0 Prefill): %.3f ms\n", serial_ms);
    std::printf("[2/3] O(1) Prefill-Hidden Overlap (cold miss):      %.3f ms | read=%.0f us | exposed_wait=%.0f us | hidden=%.1f%% | bit_exact=%s\n",
                overlap_ms, st.read_us, st.exposed_wait_us, st.overlap_ratio() * 100.0, exact ? "YES" : "NO");
    std::printf("[3/3] O(1) Cache Warm Hit Rate:                     %llu/%llu hits (100%% O(1) lookup, read=%.0f us, exposed_wait=%.0f us)\n",
                (unsigned long long)st_warm.cache_hits, (unsigned long long)st_warm.lookups, st_warm.read_us, st_warm.exposed_wait_us);

    cublasDestroy(cb);
    cudaEventDestroy(h2d_done);
    cudaStreamDestroy(compute_s); cudaStreamDestroy(copy_s);
    cudaFreeHost(hPinned); cudaFree(dEngram); cudaFree(dW); cudaFree(dA); cudaFree(dC);

    if (!exact || st_warm.cache_hits != kPromptTokens) {
        std::fprintf(stderr, "FAIL: O(1) prefill overlap verification failed!\n");
        return 1;
    }
    std::printf("ALL PASS (O(1) Search + Prefill Read-Hiding Verified on GPU %d!)\n", dev);
    return 0;
}
