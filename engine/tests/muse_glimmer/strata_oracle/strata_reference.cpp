// Test-only CPU executable. None of these upstream implementations enter the native library.
#include "strata/quant/dequant.hpp"
#include "glimmer_host_dequant.hpp"
#include "strata/hy4flash_gguf/fp8.hpp"
#include "../fp64_gguf.hpp"  // Sample framing only, no reference weight arithmetic.
#include <filesystem>
#include <iostream>

namespace {
using muse_audit::check;
using u32 = std::uint32_t;
static_assert(std::endian::native == std::endian::little);
static_assert(sizeof(float) == 4 && std::numeric_limits<float>::is_iec559);

void write_values(std::ostream& out, const std::vector<float>& values) {
    for (const float x : values) check(std::isfinite(x), "nonfinite reference output");
    out.write(reinterpret_cast<const char*>(values.data()), values.size() * sizeof(float));
}
}

int main(int argc, char** argv) try {
    check(argc == 4, "usage: strata_reference SPEC DATA NEW_REFERENCE");
    std::ifstream spec(argv[1]), data(argv[2], std::ios::binary);
    check(spec && data && !std::filesystem::exists(argv[3]), "bad inputs or output exists");
    std::ofstream out(argv[3], std::ios::binary);
    out.exceptions(std::ios::failbit | std::ios::badbit);
    out.write("HKOR0001", 8);
    constexpr char revision[] = HAKUA_REFERENCE_REV;
    static_assert(sizeof(revision) == 41);
    out.write(revision, 40);
    u32 count = 0, covered = 0, common = 0;
    while (true) {
        spec >> std::ws;
        if (spec.eof()) break;
        u32 idx, id, blocks;
        check((spec >> idx >> id >> blocks) && idx == count && count < 4096, "bad sample index");
        const auto f = muse_audit::format(id);
        check(blocks && blocks <= 2048 / f.width, "invalid sample width");
        const auto cols = blocks * f.width;
        const auto bytes = blocks * f.bytes;
        std::vector<std::uint8_t> raw(bytes);
        check(bool(data.read(reinterpret_cast<char*>(raw.data()), bytes)), "truncated input");

        // Do not infer support from a name. These are the decoders of the pinned revision.
        const auto type = static_cast<strata::quant::Type>(id);
        const bool quant = strata::quant::can_dequant(type);
        const bool glimmer = id <= 30 || id == 39 || id == 40 || id == 42;
        const bool hy4 = id == 43;
        const u32 flags = (quant ? 1u : 0u) | (glimmer ? 2u : 0u) | (hy4 ? 4u : 0u);
        const u32 header[] = {idx, id, cols, bytes, flags};
        out.write(reinterpret_cast<const char*>(header), sizeof header);
        // Bind every reference row to the actual sample as well as its dimensions.
        out.write(reinterpret_cast<const char*>(raw.data()), bytes);
        if (quant) {
            const auto* info = strata::quant::type_info(type);
            check(info && info->blck == int(f.width) && info->bytes == f.bytes &&
                  strata::quant::row_bytes(int(id), cols) == bytes, "official block layout differs");
            std::vector<float> values(cols, NAN);
            check(strata::quant::dequant_row(type, raw.data(), values.data(), cols), "official quant failed");
            write_values(out, values);
        }
        if (glimmer || hy4) {
            std::vector<float> values(cols, NAN);
            if (glimmer)
                check(strata::glimmer::dequant_row(int(id), raw.data(), values.data(), int(cols)),
                      "official Glimmer failed");
            else
                strata::hy4_flash::dequant_f8_e4m3_row(raw.data(), cols, values.data());
            write_values(out, values);
        }
        if (flags) ++covered;
        if (quant && glimmer) ++common;
        ++count;
    }
    check(count && data.peek() == std::char_traits<char>::eof(), "empty sample set or trailing data");
    out.write("HKEND001", 8);
    out.close();
    std::cout << "official=" << revision << " windows=" << count << " covered=" << covered
              << " dual=" << common << " unsupported=" << (count - covered) << '\n';
    return 0;
} catch (const std::exception& e) {
    std::cerr << "strata_reference: " << e.what() << '\n';
    return 2;
}
