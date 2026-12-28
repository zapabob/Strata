// engine/src/universal_gguf/universal_gpu.hpp
// Pure-native CUDA 13.5 Multi-GPU + VRAM/RAM Hybrid Universal GGUF Runner interface.
#pragma once

#include "universal_config.hpp"
#include "strata/spec/julietta_draft.hpp"
#include "universal_ple.hpp"

#include <cstdint>
#include <memory>
#include <vector>

namespace strata::universal {

struct ScanOptions {
    bool enabled = false;
    bool audit = false;
    bool greedy = false;
    bool batch = false;
    bool ahead = false;
    bool report = false;
    const spec::JuliettaDraft* draft = nullptr;  // borrowed only during construction
    int hot_pages = 0;
    bool fast_batch = false;
    int log_factor = 0;
    bool graph = false;
    int suffix = 0;
    bool verify_only = false;
};

class GpuUniversalRunner {
public:
    GpuUniversalRunner(const GgufModel& model, const ModelConfig& cfg,
                       int64_t max_ctx, const std::vector<int>& gpu_ids,
                       bool optimize_glm54 = false, ScanOptions options = {});
    // Consumes the confirmed token and returns the verified prefix plus one target token.
    std::vector<int32_t> decode_block(int32_t token, int64_t pos, int64_t limit);
    int prefill_block(const int32_t* input, int64_t pos, int64_t remaining);
    int32_t greedy_token() const;
    ~GpuUniversalRunner();

    GpuUniversalRunner(const GpuUniversalRunner&) = delete;
    GpuUniversalRunner& operator=(const GpuUniversalRunner&) = delete;

    /// Attach the n-gram (PLE/Engram) sidecar; the runner injects its per-layer token
    /// embedding at every configured layer of the forward. Optional; off when not attached.
    void attach_ple(std::shared_ptr<PleSidecar> ple);

    void reset_state();
    void forward_token(int32_t token_id, int64_t pos, std::vector<float>& logits_out,
                       int32_t next_token_hint = -1, bool need_logits = true);
    std::string summary() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace strata::universal
