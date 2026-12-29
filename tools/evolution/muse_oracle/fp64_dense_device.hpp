#pragma once
#include "fp64_dense.hpp"
#include <memory>

namespace dense_audit {
// Matrix data are always packed. Upload inputs once, then consume disjoint
// output-row tiles in increasing order, retaining only one tile on the card.
class Device {
    struct Storage;
    std::unique_ptr<Storage> state_;
public:
    explicit Device(int gpu);
    ~Device();
    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;
    void input(const Batch& x);
    void tile(unsigned type, std::span<const uint8_t> packed, int offset, int rows, Batch& out);
    void self_test();
};
} // namespace dense_audit
