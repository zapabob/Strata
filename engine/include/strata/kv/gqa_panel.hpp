#pragma once
#include "strata/kv/sequence.hpp"
#include <memory>
#include <vector>

namespace strata::kv {

// FP16 key/value ring written by a model's own QK norm and RoPE kernel.
// Supports 128- and 256-wide GQA. Only global layers belong in the mask.
// Lifetime and device match the caller's stream. No parameter sharing between GPUs.
class GqaPanel final {
public:
    // The geometry's dim is the model width, not the internal slab width.
    GqaPanel(sr_geometry model, int capacity, const std::vector<unsigned char>& global,
             cudaStream_t foreground, bool rotate);
    GqaPanel(const GqaPanel&) = delete;
    GqaPanel& operator=(const GqaPanel&) = delete;
    ~GqaPanel();
    void apply(size_t layer, int position, int rows, const float* query, const void* ring_k,
               const void* ring_v, float* result);
    void finish(int end);
    ResidentSequence::Cost cost() const noexcept;
private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};
} // namespace strata::kv
