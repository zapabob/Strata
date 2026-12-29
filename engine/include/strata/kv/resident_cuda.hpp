#pragma once
#include "strata/kv/resident.h"
#include <cuda_runtime_api.h>
#include <cstdint>
#include <memory>
#include <vector>

namespace strata::kv {

enum class ProbePolicy { AllBounds, Rotate256 };

struct ResidentMetrics {
    sr_memory payload{};
    std::uint64_t device_bytes{}, index_reads{}, host_bytes{}, fetch_blocks{}, fetched_bytes{}, written_bytes{};
    std::uint32_t length{}, rounds{};
};

struct ResidentSnapshot {
    std::vector<int32_t> pages, ranked;
    std::vector<uint32_t> last;
    std::vector<float> scores, low_scale, high_scale, key_scale, value_scale;
    std::vector<int8_t> low, high, keys, values;
    std::vector<uint16_t> hot_keys, hot_values;
};

// One CUDA device, one foreground stream and one sequence per layer. Inputs are
// borrowed CUDA float arrays in token/head/dimension order. Keys have already
// received positional rotation. The caller owns the foreground stream and keeps
// it alive until teardown. No host synchronization on append/attend/predict.
class ResidentCache final {
public:
    explicit ResidentCache(sr_geometry shape, cudaStream_t foreground, bool cofetch = true,
                           ProbePolicy policy = ProbePolicy::AllBounds);
    static size_t required_device_bytes(sr_geometry shape, ProbePolicy policy);
    ~ResidentCache();
    ResidentCache(const ResidentCache&) = delete;
    ResidentCache& operator=(const ResidentCache&) = delete;

    // A complete prompt seeds the most recent eligible sparse pages. Chunked
    // prefill starts with empty sparse slots and learns them from the last Q.
    void seed(const float* k, const float* v, int tokens);
    void extend(const float* k, const float* v, int tokens);
    void append(const float* k, const float* v);
    // Consume a single query group using only valid resident rows. Predict must
    // come after this step. It may overlap later layers on the same device.
    void attend(const float* q, float* out);
    void predict(const float* q);
    // Dense causal prompt attention in fixed tiles using the stored history
    // plus the current uncompressed chunk. Does not modify history.
    void prompt(const float* q, const float* k, const float* v, int tokens, float* out);
    void reset();
    void purge();
    void wait();
    // Queue a status copy to one caller-owned pinned int, valid after the
    // foreground stream completes. Zero is success.
    void enqueue_status(int* pinned);
    uint32_t size() const noexcept;
    // Diagnostics synchronize. snapshot(true) additionally copies payloads.
    ResidentMetrics metrics();
    ResidentSnapshot snapshot(bool payload);
private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};

} // namespace strata::kv
