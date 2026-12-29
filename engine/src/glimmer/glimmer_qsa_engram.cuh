#pragma once
// engine/src/glimmer/glimmer_qsa_engram.cuh - Official strata-glimmer wiring for:
//   1) DSV4.1-1214 DSE1 N-gram + 4-stream mHC-Q8 standalone GGUF/MGEC0001 corrector
//   2) QSA Sparse Attention Indexer (MGQSA001 and calibrated SFQSA002 sidecars)

#include "glimmer_kernels.cuh"
#include "glimmer_qsa_guard.cuh"
#include "../muse_glimmer/muse_dsv41_mhc_q8.cuh"
#include "../muse_glimmer/muse_index.cuh"

#include <cuda_fp16.h>
#include <cuda_runtime.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace strata::glimmer {

// Warp-cooperative FP32 GEMV/GEMM: out[row, o] = dot(W[o, :], x[row, :]), O=640, H=6656
__global__ void k_glimmer_qsa_proj(const float* __restrict__ W, const float* __restrict__ x,
                                   float* __restrict__ out, int O, int H, int T) {
    const int o = blockIdx.x;
    const int row = blockIdx.y;
    if (o >= O || row >= T) return;
    const float* wr = W + static_cast<size_t>(o) * H;
    const float* xr = x + static_cast<size_t>(row) * H;
    float sum = 0.0f;
    for (int i = threadIdx.x; i < H; i += blockDim.x) {
        sum += wr[i] * xr[i];
    }
    __shared__ float smem[8];
    const int lane = threadIdx.x & 31;
    const int warp = threadIdx.x >> 5;
    for (int d = 16; d > 0; d >>= 1) sum += __shfl_xor_sync(0xffffffffu, sum, d);
    if (lane == 0) smem[warp] = sum;
    __syncthreads();
    if (warp == 0) {
        float v = (lane < (blockDim.x >> 5)) ? smem[lane] : 0.0f;
        for (int d = 16; d > 0; d >>= 1) v += __shfl_xor_sync(0xffffffffu, v, d);
        if (lane == 0) out[static_cast<size_t>(row) * O + o] = v;
    }
}

// QSA-masked causal GQA decode (T=1, FP16 global KV, head_dim=128): 1 warp (32 threads) per query head
__global__ void k_glimmer_qsa_gqa_decode_fp16(
    const float* __restrict__ q,
    const __half* __restrict__ cache_k,
    const __half* __restrict__ cache_v,
    const uint8_t* __restrict__ page_mask,
    float* __restrict__ out,
    const int* __restrict__ d_pos,
    int n_head, int n_kv, int head_dim, float scale) {
    const int pos = *d_pos;
    const int h = blockIdx.x;
    if (h >= n_head) return;
    const int kv_h = h / (n_head / n_kv);
    const int lane = threadIdx.x; // 0..31, 4 dims/lane for head_dim=128

    const float* qr = q + static_cast<size_t>(h) * head_dim;
    float qv[4];
#pragma unroll
    for (int i = 0; i < 4; ++i) qv[i] = qr[lane * 4 + i];

    float m_i = -1e30f;
    float l_i = 0.0f;
    float acc[4] = {0.0f, 0.0f, 0.0f, 0.0f};

    for (int t = 0; t <= pos; ++t) {
        if (!page_mask[t >> 2]) continue;
        const size_t off = (static_cast<size_t>(t) * n_kv + kv_h) * head_dim + lane * 4;
        float dot = 0.0f;
#pragma unroll
        for (int i = 0; i < 4; ++i) {
            dot += qv[i] * __half2float(cache_k[off + i]);
        }
        for (int d = 16; d > 0; d >>= 1) dot += __shfl_xor_sync(0xffffffffu, dot, d);
        const float score = dot * scale;
        const float m_new = fmaxf(m_i, score);
        const float alpha = __expf(m_i - m_new);
        const float beta = __expf(score - m_new);
        l_i = l_i * alpha + beta;
#pragma unroll
        for (int i = 0; i < 4; ++i) {
            acc[i] = acc[i] * alpha + beta * __half2float(cache_v[off + i]);
        }
        m_i = m_new;
    }

    const float inv_l = (l_i > 0.0f) ? (1.0f / l_i) : 0.0f;
    float* orow = out + static_cast<size_t>(h) * head_dim;
#pragma unroll
    for (int i = 0; i < 4; ++i) orow[lane * 4 + i] = acc[i] * inv_l;
}

// QSA-masked causal GQA decode (T=1, Q8_0 global KV, head_dim=128): 1 warp (32 threads) per query head
__global__ void k_glimmer_qsa_gqa_decode_q8(
    const float* __restrict__ q,
    const int8_t* __restrict__ cache_k8,
    const int8_t* __restrict__ cache_v8,
    const uint8_t* __restrict__ page_mask,
    float* __restrict__ out,
    const int* __restrict__ d_pos,
    int n_head, int n_kv, int head_dim, float scale) {
    const int pos = *d_pos;
    const int h = blockIdx.x;
    if (h >= n_head) return;
    const int kv_h = h / (n_head / n_kv);
    const int lane = threadIdx.x; // 0..31, 4 dims/lane -> grp = lane >> 3 (0..3)
    const int grp = lane >> 3;
    const int nv = n_kv * head_dim;
    const int stride = kernels::kv8_stride(n_kv, head_dim);

    const float* qr = q + static_cast<size_t>(h) * head_dim;
    float qv[4];
#pragma unroll
    for (int i = 0; i < 4; ++i) qv[i] = qr[lane * 4 + i];

    float m_i = -1e30f;
    float l_i = 0.0f;
    float acc[4] = {0.0f, 0.0f, 0.0f, 0.0f};

    for (int t = 0; t <= pos; ++t) {
        if (!page_mask[t >> 2]) continue;
        const int8_t* kcell = cache_k8 + static_cast<size_t>(t) * stride;
        const int8_t* vcell = cache_v8 + static_cast<size_t>(t) * stride;
        const float dk = __half2float(reinterpret_cast<const __half*>(kcell + nv)[kv_h * 4 + grp]);
        const float dv = __half2float(reinterpret_cast<const __half*>(vcell + nv)[kv_h * 4 + grp]);
        const int base = kv_h * head_dim + lane * 4;
        float dot = 0.0f;
#pragma unroll
        for (int i = 0; i < 4; ++i) {
            dot += qv[i] * (static_cast<float>(kcell[base + i]) * dk);
        }
        for (int d = 16; d > 0; d >>= 1) dot += __shfl_xor_sync(0xffffffffu, dot, d);
        const float score = dot * scale;
        const float m_new = fmaxf(m_i, score);
        const float alpha = __expf(m_i - m_new);
        const float beta = __expf(score - m_new);
        l_i = l_i * alpha + beta;
#pragma unroll
        for (int i = 0; i < 4; ++i) {
            acc[i] = acc[i] * alpha + beta * (static_cast<float>(vcell[base + i]) * dv);
        }
        m_i = m_new;
    }

    const float inv_l = (l_i > 0.0f) ? (1.0f / l_i) : 0.0f;
    float* orow = out + static_cast<size_t>(h) * head_dim;
#pragma unroll
    for (int i = 0; i < 4; ++i) orow[lane * 4 + i] = acc[i] * inv_l;
}

// Per-GPU QSA Sparse Attention Indexer (MGQSA001 + Light-Cone MuseCone) for official strata-glimmer.
struct GlimmerQsaIndexer {
    struct LayerState {
        int dev = 0;
        float* projection = nullptr; // [640, 6656] FP32
        std::int8_t* packed = nullptr;
        float* scales = nullptr;
        qsa::Calibration calibration{};
        float* norms = nullptr;      // [256] FP32
        float* keys = nullptr;       // [cap_pages, 128] FP32
        float* scores = nullptr;     // [cap_pages] FP32
        strata::muse_glimmer::MuseCone* cone = nullptr;
        qsa::Control* ctrl = nullptr;
        qsa::Bound* bounds = nullptr;
        size_t cap_pages = 0;
    };

    struct DevScratch {
        float* projected = nullptr;   // [max_t, 640]
        uint64_t* ranks = nullptr;    // [mask_cap]
        uint8_t* page_mask = nullptr; // [mask_cap]
        int* ordered = nullptr; // number dropped, then 512 selected absolute page IDs
        size_t max_t = 0;
        size_t mask_cap = 0;
    };

    std::unordered_map<int, LayerState> layers;
    DevScratch scratch[2];
    bool loaded = false;
    bool guarded = false;
    bool lightcone_enabled = true;
    bool stats_enabled = false;
    int limit = 0;
    static bool lightcone() {
        const char* gate = std::getenv("STRATA_HP_LIGHTCONE");
        return !gate || gate[0] != '0';
    }

    bool valid() const noexcept { return loaded && !layers.empty(); }

    void free_all() {
        report();
        for (auto& kv : layers) {
            auto& st = kv.second;
            (void)cudaSetDevice(st.dev);
            if (st.ctrl) cudaFree(st.ctrl);
            if (st.bounds) cudaFree(st.bounds);
            if (st.projection) cudaFree(st.projection);
            if (st.norms) cudaFree(st.norms);
            if (st.packed) cudaFree(st.packed);
            if (st.scales) cudaFree(st.scales);
            if (st.keys) cudaFree(st.keys);
            if (st.scores) cudaFree(st.scores);
            if (st.cone) cudaFree(st.cone);
        }
        layers.clear();
        for (int d = 0; d < 2; ++d) {
            if (scratch[d].ordered || scratch[d].projected || scratch[d].ranks || scratch[d].page_mask) {
                (void)cudaSetDevice(d);
                if (scratch[d].ordered) cudaFree(scratch[d].ordered);
                if (scratch[d].projected) cudaFree(scratch[d].projected);
                if (scratch[d].ranks) cudaFree(scratch[d].ranks);
                if (scratch[d].page_mask) cudaFree(scratch[d].page_mask);
                scratch[d] = DevScratch{};
            }
        }
        loaded = guarded = false;
    }

    ~GlimmerQsaIndexer() { free_all(); }

    void reset() {
        if (!loaded) return;
        for (auto& kv : layers) {
            auto& st = kv.second;
            if (st.cone) {
                (void)cudaSetDevice(st.dev);
                (void)cudaMemset(st.cone, 0, sizeof(strata::muse_glimmer::MuseCone));
            }
        }
    }

    static void checked(cudaError_t rc) {
        if (rc != cudaSuccess) throw std::runtime_error(std::string("Muse QSA: ") + cudaGetErrorString(rc));
    }

    template<class T>
    static void upload(T*& dst, const T* data, std::size_t n) {
        checked(cudaMalloc(&dst, n * sizeof(T)));
        checked(cudaMemcpy(dst, data, n * sizeof(T), cudaMemcpyHostToDevice));
    }

    static bool is_guarded_file(const std::string& path) {
        std::ifstream f(path, std::ios::binary | std::ios::ate);
        if (!f) throw std::runtime_error("cannot open Muse QSA index");
        const std::streamoff bytes = f.tellg();
        char magic[8]{};
        f.seekg(0);
        qsa::read_data(f, magic, sizeof(magic));
        if (!std::memcmp(magic, "SFQSA002", sizeof(magic))) {
            f.seekg(0);
            qsa::validate_header(f, bytes);
            return true;
        }
        if (std::memcmp(magic, "MGQSA001", sizeof(magic)) != 0 ||
            bytes != 8 + 13 * (640 * 6656 + 256) * 2)
            throw std::runtime_error("unrecognized Muse QSA index or invalid length");
        return false;
    }

    void load_guarded(const std::string& path, int split_layer, int num_gpus, int max_ctx, int chunk) {
        free_all();
        if (max_ctx < 1 || chunk < 1 || num_gpus < 1 || num_gpus > 2)
            throw std::invalid_argument("invalid SFQSA002 allocation geometry");
        limit = max_ctx;
        lightcone_enabled = lightcone();
        const char* stats = std::getenv("STRATA_MUSE_QSA_STATS");
        stats_enabled = stats && std::strcmp(stats, "1") == 0;
        std::ifstream f(path, std::ios::binary | std::ios::ate);
        if (!f) throw std::runtime_error("cannot open Muse QSA index");
        const std::streamoff bytes = f.tellg();
        f.seekg(0);
        qsa::validate_header(f, bytes);
        qsa::Layer row;
        for (int i = 0; i < qsa::globals; ++i) {
            row.read(f);
            const int layer = 4 * i + 3;
            auto& st = layers[layer];
            st.dev = (num_gpus == 2 && layer >= split_layer) ? 1 : 0;
            checked(cudaSetDevice(st.dev));
            upload(st.packed, row.weights.data(), row.weights.size());
            upload(st.scales, row.scales.data(), row.scales.size());
            upload(st.norms, row.norm_delta.data(), row.norm_delta.size());
            st.calibration = row.calibration;
            // No allocator or host synchronization inside a TP2 rendezvous
            // or captured graph. All addresses are stable through max_ctx.
            extend(st.ctrl, 0, 1, nullptr);
            ensure_layer_cap(st, limit - 1, nullptr);
            ensure_scratch(st.dev, chunk, static_cast<size_t>(limit / 4) + 2, nullptr);
            auto& ordered = scratch[st.dev].ordered;
            if (!ordered) extend(ordered, 0, 1 + qsa::far_budget, nullptr);
            checked(cudaStreamSynchronize(nullptr));
        }
        if (f.peek() != std::char_traits<char>::eof()) throw std::runtime_error("trailing Muse QSA data");
        guarded = true;
        loaded = true;
        std::fprintf(stderr, "[glimmer] SFQSA002 global layers=13 sink=16 recent=2048 far_pages=512 "
                             "min_score_mass=0.88 lightcone=%d dense_prefill, no speculation or prefix reuse\n", int(lightcone_enabled));
    }

    bool load(const std::string& path, int n_layers, int n_embd, int split_layer, int num_gpus) {
        free_all();
        if (path.empty() || path == "off") return false;
        constexpr size_t weights = 640u * 6656u;
        constexpr size_t stride = weights + 256u;
        std::ifstream f(path, std::ios::binary | std::ios::ate);
        char magic[8];
        if (n_layers != 52 || n_embd != 6656 || !f ||
            static_cast<size_t>(f.tellg()) != 8u + 13u * stride * 2u ||
            !f.seekg(0).read(magic, 8) || std::memcmp(magic, "MGQSA001", 8) != 0) {
            throw std::runtime_error("[glimmer] invalid Muse QSA sidecar or incompatible geometry: " + path);
        }
        lightcone_enabled = lightcone();

        std::vector<uint16_t> raw(stride);
        std::vector<float> decoded(stride);
        for (int l = 3; l < n_layers; l += 4) {
            if (!f.seekg(8 + static_cast<std::streamoff>((l / 4) * stride * 2u))
                     .read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(stride * 2u))) {
                throw std::runtime_error("[glimmer] truncated Muse QSA sidecar: " + path);
            }
            for (size_t i = 0; i < stride; ++i) {
                const uint32_t bits = static_cast<uint32_t>(raw[i]) << 16;
                std::memcpy(&decoded[i], &bits, sizeof(float));
            }
            const int dev = (num_gpus > 1 && l >= split_layer) ? 1 : 0;
            checked(cudaSetDevice(dev));
            auto& st = layers[l];
            st.dev = dev;
            upload(st.projection, decoded.data(), weights);
            upload(st.norms, decoded.data() + weights, 256u);
            if (lightcone_enabled) extend(st.cone, 0, 1, nullptr);
            checked(cudaStreamSynchronize(nullptr));
        }
        loaded = true;
        std::fprintf(stderr, "[glimmer] QSA Indexer loaded: %s (%zu global layers, 512 pages x 4 tok, lightcone=%d)\n",
                     path.c_str(), layers.size(), lightcone_enabled ? 1 : 0);
        return true;
    }

    template<class T>
    static void extend(T*& old, size_t used, size_t size, cudaStream_t stream) {
        T* next = nullptr;
        checked(cudaMalloc(&next, size * sizeof(T)));
        try {
            if (used)
                checked(cudaMemcpyAsync(next, old, used * sizeof(T), cudaMemcpyDeviceToDevice, stream));
            checked(cudaMemsetAsync(next + used, 0, (size - used) * sizeof(T), stream));
            // Growth happens before launch or at a page-capacity boundary.
            // The old allocation must outlive a non-blocking stream's copy.
            if (old) checked(cudaStreamSynchronize(stream));
        } catch (...) {
            cudaFree(next);
            throw;
        }
        T* previous = old;
        old = next;
        if (previous) checked(cudaFree(previous));
    }

    void ensure_layer_cap(LayerState& st, int pos_end, cudaStream_t stream) {
        const size_t want = static_cast<size_t>(pos_end / qsa::page_tokens) + 2u;
        if (want <= st.cap_pages) return;
        const size_t next_cap = st.ctrl ? want : std::max(want * 2u, static_cast<size_t>(1024));
        extend(st.keys, st.cap_pages * qsa::dim, next_cap * qsa::dim, stream);
        if (st.cone) extend(st.scores, st.cap_pages, next_cap, stream);
        if (st.ctrl && lightcone_enabled) extend(st.bounds, st.cap_pages, next_cap, stream);
        st.cap_pages = next_cap;
    }

    void ensure_scratch(int dev, size_t T, size_t need_pages, cudaStream_t stream) {
        auto& sc = scratch[dev];
        if (T > sc.max_t) {
            const size_t nt = std::max(T, static_cast<size_t>(64));
            extend(sc.projected, 0, nt * qsa::rows, stream);
            sc.max_t = nt;
        }
        if (need_pages > sc.mask_cap) {
            const size_t nm = std::max(need_pages * 2u, static_cast<size_t>(1024));
            extend(sc.ranks, 0, nm, stream);
            extend(sc.page_mask, 0, nm, stream);
            sc.mask_cap = nm;
        }
    }

    void report() const noexcept {
        if (!guarded || !stats_enabled) return;
        for (const auto& [layer, st] : layers) {
            qsa::Counters c{};
            if (!st.ctrl || cudaSetDevice(st.dev) != cudaSuccess ||
                cudaDeviceSynchronize() != cudaSuccess ||
                cudaMemcpy(&c, &st.ctrl->totals, sizeof(c), cudaMemcpyDeviceToHost) != cudaSuccess) {
                std::fprintf(stderr, "[glimmer] QSA metrics unavailable for layer %d\n", layer);
                continue;
            }
            std::fprintf(stderr, "[glimmer] QSA layer=%d gpu=%d decisions=%llu sparse=%llu invalid=%llu "
                         "weak=%llu tied=%llu omitted_pages=%llu cone_skips=%llu\n", layer, st.dev,
                         c.decisions, c.sparse, c.invalid, c.weak, c.tied, c.omitted, c.skipped);
        }
    }

    // Update QSA page keys for [pos0, pos0 + T) on a global layer.
    // Legacy selection returns a mask. SFQSA uses an ordered GPU page list
    // with the native Tensor Core reducer and returns nullptr.
    const uint8_t* update_and_select(int layer, const float* x_norm, int pos0, int T,
                                     float rms_eps, const int* cursor, cudaStream_t stream) {
        auto it = layers.find(layer);
        if (it == layers.end() || T <= 0 || pos0 < 0) return nullptr;
        auto& st = it->second;
        const int pos_end = pos0 + T - 1;
        if (st.ctrl && (!cursor || pos_end >= limit || size_t(T) > scratch[st.dev].max_t))
            throw std::runtime_error("SFQSA002 request outside reserved history");
        ensure_layer_cap(st, pos_end, stream);
        const int pages = (pos_end + 1) / 4;
        ensure_scratch(st.dev, static_cast<size_t>(T), static_cast<size_t>(pages + 2), stream);
        auto& sc = scratch[st.dev];

        // Panel attention is dense. Project only the K slice needed by future
        // queries, avoiding 512 unused rows and a separate extraction kernel.
        const int first = T > 1 ? qsa::queries : 0;
        const int count = qsa::rows - first;
        if (st.packed) {
            qsa::project_i8(st.packed + first * qsa::hidden, st.scales + first, x_norm,
                            sc.projected, count, T, stream, T == 1 ? cursor : nullptr);
        } else {
            k_glimmer_qsa_proj<<<dim3(count, static_cast<unsigned>(T)), 256, 0, stream>>>(
                st.projection + first * qsa::hidden, x_norm, sc.projected, count, qsa::hidden, T);
            checked(cudaGetLastError());
        }
        if (T > 1) {
            if (st.ctrl && pos0 == 0)
                checked(cudaMemsetAsync(&st.ctrl->prior_end, 0, sizeof(int), stream));
            const int n_pages = pos_end / 4 - pos0 / 4 + 1;
            strata::muse_glimmer::muse_index_append_keys<<<static_cast<unsigned>(n_pages), 128, 0, stream>>>(
                sc.projected, st.keys, st.norms, pos0, T, rms_eps, nullptr, nullptr);
            checked(cudaGetLastError());
            return nullptr;
        }

        // T == 1 decode step
        strata::muse_glimmer::muse_index_update<<<1, 5, 0, stream>>>(
            sc.projected, st.keys, st.norms, pos0, rms_eps, cursor, guarded ? qsa::first_position : 2051);
        checked(cudaGetLastError());
        if (guarded) {
            const auto capacity = qsa::window(limit);
            if (capacity.needs_selection())
                qsa::select(sc.projected, st.keys, st.calibration, capacity, sc.ranks, sc.page_mask, stream,
                            st.ctrl, st.bounds, sc.ordered, cursor);
            return nullptr;
        }
        if (pages <= 512) return nullptr;

        if (st.cone) {
            if (pos0 == 2051) cudaMemsetAsync(st.cone, 0, sizeof(strata::muse_glimmer::MuseCone), stream);
            strata::muse_glimmer::muse_cone_prepare<<<1, 1, 0, stream>>>(st.cone, sc.projected, st.keys, pages);
        }
        strata::muse_glimmer::muse_index_scores<<<(pages + 127) / 128, 128, 0, stream>>>(
            sc.projected, st.keys, sc.ranks, pages, st.cone, st.scores);
        strata::muse_glimmer::muse_index_mask<<<1, 256, 0, stream>>>(
            sc.ranks, sc.page_mask, pages, st.cone);
        return sc.page_mask;
    }
};

} // namespace strata::glimmer
