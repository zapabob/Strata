#pragma once
#include "glimmer_qsa_file.hpp"
#include <cuda_runtime.h>

namespace strata::glimmer::qsa {

struct Counters {
    unsigned long long decisions, sparse, invalid, weak, tied, skipped, omitted;
};

struct Control {
    Counters totals;
    int count, prior_end, last_position;
    float previous[queries];
    double motion, offset;
};

// A negative upper bound for each page can only be used for the next
// contiguous query. Entries are indexed by absolute (never ring) page.
struct Bound { float peak, key_max; };

// Input and output rows have [hidden] and [count] columns respectively.
void project_i8(const std::int8_t* weights, const float* scales, const float* x,
                float* out, int count, int tokens, cudaStream_t stream, const int* cursor = nullptr);

// No device-to-host decision on the decode path. A failed confidence check
// writes an all-ones mask, including the currently open page.
void select(const float* q, const float* keys, Calibration calibration, Window w,
            std::uint64_t* ranks, std::uint8_t* mask, cudaStream_t stream,
            Control* ctrl = nullptr, Bound* bounds = nullptr,
            int* ordered = nullptr, const int* cursor = nullptr);

} // namespace strata::glimmer::qsa
