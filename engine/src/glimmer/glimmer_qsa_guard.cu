#include "glimmer_qsa_guard.cuh"
#include "../muse_glimmer/muse_index.cuh"
#include <math_constants.h>
#include <stdexcept>

namespace strata::glimmer::qsa {
namespace {

__device__ float warp_sum(float value) {
    for (int step = 16; step; step /= 2)
        value += __shfl_xor_sync(0xffffffffu, value, step);
    return value;
}

// Keep packed signed bytes in VRAM. The row scale is common to all products.
__global__ void project_rows(const std::int8_t* weights, const float* scales,
                             const float* input, float* out, const int* cursor) {
    const int row = blockIdx.x;
    if (cursor && row < queries && *cursor < first_position) return;
    const int token = blockIdx.y;
    const float* x = input + static_cast<std::size_t>(token) * hidden;
    const std::int8_t* w = weights + row * hidden;
    float value = 0;
    for (int j = threadIdx.x; j < hidden; j += blockDim.x)
        value = fmaf(float(w[j]), x[j], value);
    const int lane = threadIdx.x % 32;
    __shared__ float sums[8];
    value = warp_sum(value);
    if (!lane) sums[threadIdx.x / 32] = value;
    __syncthreads();
    if (threadIdx.x < 32) {
        value = warp_sum(lane < 8 ? sums[lane] : 0.f);
        if (!lane) out[static_cast<std::size_t>(token) * gridDim.x + row] = value * scales[row];
    }
}

// The live cursor, mask and decision stay on the GPU even on graph replay.
// A page with all calibrated logits still below zero contributes exactly 0
// after ReLU. Bound the change by ||dq||_1 ||k||_infinity for each head.
// Keep a generous FP32 margin (more than 2 * gamma_128), reject overflow
// risk, and never carry an uncertain bound through a discontinuity.
__global__ void prepare(const float* query, Calibration cal, Control* ctrl,
                        bool cone, Window limit, const int* cursor) {
    const int pos = cursor ? *cursor : limit.pages * page_tokens - 1;
    const int end = pos < first_position ? 0 : (pos + 1 - keep_recent) / page_tokens;
    const int t = threadIdx.x;
    if (!t) {
        ctrl->count = max(0, end - sink_pages);
        if (!cone || !end || pos != ctrl->last_position + 1 || end < ctrl->prior_end)
            ctrl->prior_end = 0;
        ctrl->last_position = pos;
    }
    if (!cone || !end) return;
    __shared__ double motion[heads], offset[heads];
    const int h = t / 32;
    const int lane = t % 32;
    double change = 0, magnitude = 0;
    for (int d = lane; d < dim; d += 32) {
        const int i = h * dim + d;
        const double a = query[i], b = ctrl->previous[i];
        change += fabs(a - b);
        magnitude += fabs(a) + fabs(b);
        ctrl->previous[i] = query[i];
    }
    for (int s = 16; s; s /= 2) {
        change += __shfl_xor_sync(0xffffffffu, change, s);
        magnitude += __shfl_xor_sync(0xffffffffu, magnitude, s);
    }
    if (!lane) {
        const double gain = fabs(double(cal.gain[h]));
        const double bias = fabs(double(cal.bias[h]));
        motion[h] = magnitude < 1e15 && gain < 1e5 && bias < 1e32
            ? gain * (change + 0.00006103515625 * magnitude) : CUDART_INF;
        offset[h] = 0.00006103515625 * bias + 1e-28;
    }
    __syncthreads();
    if (!t) {
        double m = 0, b = 0;
        for (int i = 0; i < heads; ++i) {
            m = fmax(m, motion[i]);
            b = fmax(b, offset[i]);
        }
        ctrl->motion = m;
        ctrl->offset = b;
    }
}

// Use the same position-aware index vectors as the native Muse path. These
// scores estimate relevance for selection, not the target attention weights.
__global__ void score_pages(const float* query, const float* keys, Calibration calibration,
                            std::uint64_t* ranks, int far_end, Control* ctrl, Bound* bounds) {
    if (ctrl) far_end = sink_pages + ctrl->count;
    const int page = sink_pages + int(blockIdx.x * 8 + threadIdx.x / 32);
    if (page >= far_end) return;
    const int lane = threadIdx.x % 32;
    if (bounds && page < ctrl->prior_end) {
        const Bound prior = bounds[page];
        const double radius = ctrl->motion * double(prior.key_max) + ctrl->offset;
        if (prior.key_max < 1e15f && double(prior.peak) < -radius) {
            if (!lane) {
                // Force an actual refresh before any further temporal skip.
                bounds[page].peak = CUDART_INF_F;
                ranks[page] = ~std::uint32_t(page);
                atomicAdd(&ctrl->totals.skipped, 1ull);
            }
            return;
        }
    }
    const float* key = keys + static_cast<std::size_t>(page) * dim;
    float score = 0.f, peak = -CUDART_INF_F, largest = 0;
    if (bounds) {
        for (int j = lane; j < dim; j += 32)
            largest = fmaxf(largest, fabsf(key[j]));
        for (int step = 16; step; step /= 2)
            largest = fmaxf(largest, __shfl_xor_sync(0xffffffffu, largest, step));
    }
    for (int h = 0; h < heads; ++h) {
        float dot = 0.f;
        for (int j = lane; j < dim; j += 32)
            dot = fmaf(query[h * dim + j], key[j], dot);
        const float scaled = fmaf(warp_sum(dot), calibration.gain[h], calibration.bias[h]);
        // Never allow fmaxf to silently discard a NaN and raise confidence.
        peak = isfinite(scaled) ? fmaxf(peak, scaled) : CUDART_INF_F;
        score += isfinite(scaled) ? fmaxf(0.f, scaled) : CUDART_INF_F;
    }
    if (!lane && bounds) bounds[page] = {peak, largest};
    if (!lane)
        ranks[page] = (std::uint64_t(__float_as_uint(score)) << 32) | ~std::uint32_t(page);
}

__global__ void guard_mask(const std::uint64_t* ranks, std::uint8_t* mask, Window w,
                           Control* ctrl, int* ordered, const int* cursor) {
    if (cursor) {
        const int tokens = *cursor + 1;
        w.pages = tokens / page_tokens;
        w.far_end = sink_pages + ctrl->count;
        if (ctrl->count <= far_budget) {
            if (!threadIdx.x) ordered[0] = 0;
            return;
        }
    }
    constexpr int block = 256;
    __shared__ double total[block], kept[block];
    __shared__ float weakest[block], best_dropped[block];
    const int t = threadIdx.x;
    double sum = 0, accepted = 0;
    float lo = CUDART_INF_F, hi = 0;
    for (int p = sink_pages + t; p < w.far_end; p += block) {
        const float value = __uint_as_float(static_cast<unsigned>(ranks[p] >> 32));
        sum += value;
        if (mask[p]) {
            accepted += value;
            lo = fminf(lo, value);
        } else {
            hi = fmaxf(hi, value);
        }
    }
    total[t] = sum;
    kept[t] = accepted;
    weakest[t] = lo;
    best_dropped[t] = hi;
    __syncthreads();
    for (int stride = block / 2; stride; stride /= 2) {
        if (t < stride) {
            total[t] += total[t + stride];
            kept[t] += kept[t + stride];
            weakest[t] = fminf(weakest[t], weakest[t + stride]);
            best_dropped[t] = fmaxf(best_dropped[t], best_dropped[t + stride]);
        }
        __syncthreads();
    }
    const bool invalid = !isfinite(total[0]) || !(total[0] > 0);
    const bool tied = weakest[0] <= best_dropped[0];
    const bool weak = kept[0] < total[0] * required_mass;
    const bool full = invalid || tied || weak;
    if (t == 0 && ctrl) {
        ctrl->prior_end = w.far_end;
        auto& c = ctrl->totals;
        ++c.decisions;
        if (invalid) ++c.invalid;
        else if (tied) ++c.tied;
        else if (weak) ++c.weak;
        else {
            ++c.sparse;
            c.omitted += w.far_end - sink_pages - far_budget;
        }
    }
    for (int p = t; p <= w.pages; p += block)
        if (full || p < sink_pages || p >= w.far_end) mask[p] = 1;
    if (!ordered) return;
    if (full) {
        if (!t) ordered[0] = 0;
        return;
    }
    // Prefix sums preserve chronological order. Only the 512 far pages
    // need an index. Sink and recent pages are contiguous by definition.
    __shared__ int base[8], emitted;
    if (!t) {
        emitted = 0;
        ordered[0] = w.far_end - sink_pages - far_budget;
    }
    const int lane = t & 31, warp = t / 32;
    for (int i = sink_pages; i < w.far_end; i += block) {
        const int page = i + t;
        const bool keep = page < w.far_end && mask[page];
        const unsigned bits = __ballot_sync(0xffffffffu, keep);
        if (!lane) base[warp] = __popc(bits);
        __syncthreads();
        if (!t) {
            for (int k = 0; k < 8; ++k) {
                const int count = base[k];
                base[k] = emitted;
                emitted += count;
            }
        }
        __syncthreads();
        if (keep) ordered[1 + base[warp] + __popc(bits & ((1u << lane) - 1u))] = page;
        __syncthreads();
    }
}

void checked_launch() {
    const cudaError_t result = cudaGetLastError();
    if (result != cudaSuccess) throw std::runtime_error(cudaGetErrorString(result));
}

} // namespace

void project_i8(const std::int8_t* weights, const float* scales, const float* x,
                float* out, int count, int tokens, cudaStream_t stream, const int* cursor) {
    if ((cursor && (count != rows || tokens != 1)) || (count != rows && count != dim) || tokens < 1 || tokens > 65535)
        throw std::invalid_argument("invalid Muse QSA projection shape");
    project_rows<<<dim3(count, tokens), 256, 0, stream>>>(weights, scales, x, out, cursor);
    checked_launch();
}

void select(const float* query, const float* keys, Calibration calibration, Window w,
            std::uint64_t* ranks, std::uint8_t* mask, cudaStream_t stream,
            Control* ctrl, Bound* bounds, int* ordered, const int* cursor) {
    if ((bounds && !ctrl) || (cursor && (!ctrl || !ordered)))
        throw std::invalid_argument("incomplete Muse QSA control");
    if (!w.needs_selection() || w.far_end > w.pages)
        throw std::invalid_argument("invalid Muse QSA history window");
    const int count = w.far_end - sink_pages;
    if (ctrl) {
        prepare<<<1, heads * 32, 0, stream>>>(query, calibration, ctrl, bounds != nullptr, w, cursor);
        checked_launch();
    }
    score_pages<<<(count + 7) / 8, 256, 0, stream>>>(query, keys, calibration, ranks, w.far_end, ctrl, bounds);
    checked_launch();
    // The ranker's sentinel at far_end is part of the pinned window.
    muse_glimmer::muse_index_mask<<<1, 256, 0, stream>>>(
        ranks + sink_pages, mask + sink_pages, count, nullptr, ctrl ? &ctrl->count : nullptr);
    checked_launch();
    guard_mask<<<1, 256, 0, stream>>>(ranks, mask, w, ctrl, ordered, cursor);
    checked_launch();
}

} // namespace strata::glimmer::qsa
