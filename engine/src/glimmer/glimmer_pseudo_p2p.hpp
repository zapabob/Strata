#pragma once
// engine/src/glimmer/glimmer_pseudo_p2p.hpp
// Cleanroom Windows WDDM Pseudo-GPU P2P & Pseudo-SLI Asymmetric TP2 Synchronization Interface.
// Kernels live in glimmer_pseudo_p2p.cu to keep glimmer_engine.cu's PTX/DWARF footprint minimal.

#include <cuda_runtime.h>
#include <cstddef>
#include <cstdint>

namespace strata::glimmer::pseudo_p2p {

struct PseudoP2PChannel {
    bool active = false;
    bool use_bf16 = true;
    size_t max_res_elems = 0;
    size_t max_taps_elems = 0;

    // Portable mapped pinned host allocation (shared across dev 0 & dev 1 over PCIe)
    void* h_slab = nullptr;
    uint8_t* d_slab[2] = {nullptr, nullptr};

    // Offsets within h_slab (64-byte cacheline aligned)
    size_t off_flag_ready = 0;      // uint32_t: GPU0 -> GPU1 split handoff seq
    size_t off_flag_ack = 64;       // uint32_t: GPU1 -> GPU0 split consumed seq
    size_t off_tp_req = 128;        // uint32_t: owner -> peer FFN input ready seq
    size_t off_tp_done = 192;       // uint32_t: peer -> owner FFN partial ready seq
    size_t off_err = 256;           // uint32_t: bounded spin timeout error counter
    size_t off_res = 512;           // [max_res_elems] (split res)
    size_t off_taps = 0;            // [max_taps_elems] (split taps)
    size_t off_tp_x = 0;            // [max_res_elems] (TP2 FFN input x_norm)
    size_t off_tp_y = 0;            // [max_res_elems] (TP2 FFN partial branch)

    // Device-local monotonic counters (inside CUDA Graph, zero host-side sequence args!)
    uint32_t* d_seq_dev0 = nullptr;
    uint32_t* d_exp_dev1 = nullptr;
    uint32_t* d_tp_seq[2] = {nullptr, nullptr}; // monotonic TP2 step counter per device (both devices step in lockstep)

    ~PseudoP2PChannel();

    bool init(size_t res_elems, size_t taps_elems, bool bf16_compress);
    void release();

    // Split-layer handoff: GPU 0 -> GPU 1 (zero cudaMemcpyAsync, zero cudaStreamWaitEvent)
    void enqueue_dev0_send(const float* d_res, const float* d_taps_local,
                           int T, int H, int n_taps, cudaStream_t stream0) const;
    void enqueue_dev1_recv(float* d_res, float* d_taps_strided,
                           int T, int H, int n_taps, cudaStream_t stream1) const;

    // Pseudo-SLI Asymmetric TP2 FFN: owner broadcasts x_norm (or pre-quantized Q8_1) -> peer computes -> owner adds
    void enqueue_tp_bcast_send(int owner_dev, const float* d_x_norm, int elems, cudaStream_t stream) const;
    void enqueue_tp_bcast_recv(int peer_dev, float* d_x_norm, int elems, cudaStream_t stream) const;
    void enqueue_tp_q8_bcast_send(int owner_dev, const uint8_t* d_q8_1, int nbytes, cudaStream_t stream) const;
    void enqueue_tp_q8_bcast_recv(int peer_dev, uint8_t* d_q8_1, int nbytes, cudaStream_t stream) const;
    void enqueue_tp_reduce_send(int peer_dev, const float* d_branch, int elems, cudaStream_t stream) const;
    void enqueue_tp_reduce_recv_add(int owner_dev, float* d_branch, int elems, cudaStream_t stream) const;
    // Fused TP2 reduce_recv + post-RMSNorm + residual add + pre-RMSNorm + optional Q8_1 quant (eliminates 52 launches & branch round-trips).
    bool enqueue_tp_reduce_residual_rmsnorm(int owner_dev, float* d_res, const float* d_branch,
                                            const float* d_post_w, const float* d_next_w,
                                            float* d_out_norm, void* d_out_q8_1,
                                            int T, int H, float post_eps, float pre_eps,
                                            cudaStream_t stream) const;
};

} // namespace strata::glimmer::pseudo_p2p
