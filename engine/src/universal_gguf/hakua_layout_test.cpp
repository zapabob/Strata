#include "hakua_matrix.hpp"
#include <array>
#include <cstdio>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {
void require(bool valid) {
    if (!valid) throw std::runtime_error("unexpected matrix result");
}

void reject(std::uint32_t type, std::initializer_list<std::uint64_t> dims) {
    try {
        (void)hakua::MatrixLayout::checked(type, {dims.begin(), dims.size()});
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("invalid matrix accepted");
}
}

int main() try {
    strata_cpu_isa_init();
    for (const auto& type : {0u, 1u, 2u, 3u, 6u, 7u, 8u, 10u, 11u, 12u, 13u, 14u,
                             16u, 17u, 18u, 19u, 20u, 21u, 22u, 23u, 29u, 30u, 34u, 35u,
                             39u, 40u, 41u, 42u, 43u, 142u, 143u, 144u, 145u, 146u, 147u, 148u, 149u}) {
        int block = 0, bytes = 0;
        require(strata_cpu_quant_block_info(type, &block, &bytes) != 0);
        const std::array<std::uint64_t, 4> d{std::uint64_t(block) * 3, 2, 7, 1};
        const auto m = hakua::MatrixLayout::checked(type, d);
        require(m.type == int(type) && m.columns == block * 3 && m.rows == 2 && m.slices == 7);
        require(m.row_bytes == size_t(bytes) * 3 && m.slice_bytes == size_t(bytes) * 6 &&
                m.bytes == size_t(bytes) * 42);
        if (block > 1) reject(type, {d[0] - 1, 2});
    }
    reject(0, {});
    reject(UINT32_MAX, {32});
    reject(255, {32, 2});
    reject(12, {128, 2}); // Whole tensor aligned, individual rows partial.
    reject(0, {1, 1, 1, 1, 1});
    reject(30, {32, 0, 2});
    reject(1, {UINT64_MAX, 2});
    reject(0, {1, 1, UINT64_MAX / 8, 3});

    // Two Q8_0 rows, d = 1 and 2, with opposite signs.
    std::array<unsigned char, 68> q{};
    q[1] = 0x3c;
    q[35] = 0x40;
    for (int j = 0; j < 32; ++j) {
        q[2 + j] = 1;
        q[36 + j] = 255;
    }
    std::array<float, 32> x{};
    x.fill(1.f);
    float y[2]{3, 4};
    require(!hakua_gemv_f32(8, q.data(), 67, x.data(), 32, y, 2));
    require(!hakua_gemv_f32(8, q.data(), 68, x.data(), 31, y, 2));
    require(!hakua_gemv_f32(8, q.data(), 68, x.data(), 32, y, 0));
    require(!hakua_gemv_f32(8, q.data(), 68, nullptr, 32, y, 2));
    require(!hakua_gemv_f32(8, q.data(), 68, x.data(), 32, y, SIZE_MAX));
    require(y[0] == 3 && y[1] == 4);
    require(hakua_gemv_f32(8, q.data(), 68, x.data(), 32, y, 2));
    require(y[0] == 32.f && y[1] == -64.f);
    std::printf("hakua native layouts=37 isa=%s\n", strata_cpu_isa_name());
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}
