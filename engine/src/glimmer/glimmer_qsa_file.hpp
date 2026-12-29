#pragma once
// Data-only importer for a fixed 52-layer Muse 1.5 auxiliary index. The
// checkpoint supplies rankings, never target weights or executable content.
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace strata::glimmer::qsa {

inline constexpr int hidden = 6656;
inline constexpr int dim = 128;
inline constexpr int heads = 4;
inline constexpr int queries = heads * dim;
inline constexpr int rows = queries + dim;
inline constexpr int globals = 13;
inline constexpr int page_tokens = 4;
inline constexpr int sink_pages = 4;
inline constexpr int keep_recent = 2048;
inline constexpr int far_budget = 512;
inline constexpr int first_position = keep_recent + (sink_pages + far_budget + 1) * page_tokens - 1;
inline constexpr double required_mass = 0.88;
inline constexpr std::size_t layer_bytes = rows * hidden + (rows + 2 * dim + 2 * heads) * sizeof(float);
inline constexpr std::size_t file_bytes = 64 + layer_bytes * globals;
static_assert(sizeof(float) == 4 && file_bytes == 55424992);

struct Window {
    int pages;      // complete pages only
    int far_end;    // exclusive page, before the recent window
    constexpr bool needs_selection() const noexcept { return far_end - sink_pages > far_budget; }
};

constexpr Window window(int tokens) noexcept {
    return {tokens / page_tokens, tokens > keep_recent ? (tokens - keep_recent) / page_tokens : 0};
}

struct Calibration {
    float gain[heads];
    float bias[heads];
};
static_assert(sizeof(Calibration) == 8 * sizeof(float));

inline void read_data(std::istream& f, void* out, std::size_t bytes) {
    if (!f.read(static_cast<char*>(out), static_cast<std::streamsize>(bytes)))
        throw std::runtime_error("truncated SFQSA002 index");
}

inline void validate_header(std::istream& f, std::streamoff bytes) {
    if (bytes != static_cast<std::streamoff>(file_bytes))
        throw std::runtime_error("SFQSA002 length does not match a 13-layer Muse index");
    const std::uint32_t little = 1;
    if (*reinterpret_cast<const unsigned char*>(&little) != 1)
        throw std::runtime_error("SFQSA002 needs a little-endian host");
    char magic[8];
    std::array<std::uint32_t, 14> fields{};
    read_data(f, magic, sizeof(magic));
    read_data(f, fields.data(), sizeof(fields));
    constexpr std::array<std::uint32_t, 14> expected{
        2, globals, hidden, heads, 1, dim, page_tokens, 16, dim, far_budget, 0, 0, 0, 0};
    if (std::memcmp(magic, "SFQSA002", sizeof(magic)) != 0 || fields != expected)
        throw std::runtime_error("unsupported SFQSA002 geometry or extension");
}

struct Layer {
    std::vector<std::int8_t> weights;
    std::array<float, rows> scales;
    std::array<float, 2 * dim> norm_delta;
    Calibration calibration;
    Layer() : weights(rows * hidden) {}

    void read(std::istream& f) {
        // The two row-major matrices have separate tables of per-row scales.
        read_data(f, weights.data(), queries * hidden);
        read_data(f, scales.data(), queries * sizeof(float));
        read_data(f, weights.data() + queries * hidden, dim * hidden);
        read_data(f, scales.data() + queries, dim * sizeof(float));
        read_data(f, norm_delta.data(), sizeof(norm_delta));
        read_data(f, &calibration, sizeof(calibration));
        for (float scale : scales)
            if (!(scale > 0) || !std::isfinite(scale))
                throw std::runtime_error("invalid SFQSA002 row scale");
        for (float& norm : norm_delta) {
            if (!std::isfinite(norm)) throw std::runtime_error("invalid SFQSA002 norm");
            // Muse's own normalization expects the additive deviation from one.
            norm -= 1.0f;
        }
        for (int h = 0; h < heads; ++h)
            if (!std::isfinite(calibration.gain[h]) || !std::isfinite(calibration.bias[h]))
                throw std::runtime_error("invalid SFQSA002 head calibration");
    }
};

} // namespace strata::glimmer::qsa
