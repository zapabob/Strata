#pragma once
// Metadata for dense, possibly sliced, raw GGUF matrices. No engine objects.
#include "universal_cpu_isa.h"

#include <cstdint>
#include <limits>
#include <span>
#include <stdexcept>

namespace hakua {
struct MatrixLayout {
    int type;
    std::int64_t columns, rows, slices;
    std::size_t row_bytes, slice_bytes, bytes;

    // Shape order is [input, output, slice, ...]. Trailing singleton axes
    // must not flatten the expert/head dimension into the output rows.
    static MatrixLayout checked(std::uint32_t type, std::span<const std::uint64_t> shape) {
        if (type > INT32_MAX || shape.empty() || shape.size() > 4)
            throw std::invalid_argument("invalid matrix type or rank");
        std::uint64_t n = 1;
        for (auto d : shape) {
            if (d == 0 || d > (SIZE_MAX / sizeof(float)) / n)
                throw std::invalid_argument("invalid matrix extent");
            n *= d;
        }
        const auto cols = static_cast<std::int64_t>(shape[0]);
        const auto rows = shape.size() > 1 ? static_cast<std::int64_t>(shape[1]) : 1;
        const auto slices = static_cast<std::int64_t>(n / shape[0]) / rows;
        const auto stride = strata_cpu_quant_row_bytes(static_cast<int>(type), cols);
        if (!stride || n / shape[0] > SIZE_MAX / stride)
            throw std::invalid_argument("unsupported matrix type or partial row");
        const auto plane = static_cast<std::size_t>(rows) * stride;
        return {static_cast<int>(type), cols, rows, slices, stride, plane,
                plane * static_cast<std::size_t>(slices)};
    }
};
}  // namespace hakua
