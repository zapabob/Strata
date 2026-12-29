// CPU contract for the Universal raw codec. No model, GPU, or network needed.
#include "universal_ple.hpp"
#include "../../tests/core/gguf_fixture.hpp"
#include <chrono>
#include <filesystem>
#include <iterator>
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace {
void check(bool ok, const char* name) {
    if (!ok) throw std::runtime_error(name);
}

constexpr int types[] = {41, 43, 142, 143, 144, 145, 146, 147, 148, 149};
constexpr int sizes[] = {18, 1, 34, 28, 34, 26, 30, 42, 50, 58};

void geometry() {
    for (size_t i = 0; i < std::size(types); ++i) {
        const int type = types[i];
        const int width = type == 43 ? 1 : 128;
        int elements = 0, bytes = 0;
        check(strata_cpu_quant_block_info(type, &elements, &bytes) &&
                  elements == width && bytes == sizes[i], "block geometry");
        check(strata::block_geometry(type, elements, bytes) &&
                  elements == width && bytes == sizes[i], "GGUF block geometry");
        check(strata_cpu_quant_row_bytes(type, 3 * width) == size_t(3 * sizes[i]), "row size");
        if (type == 43) continue;
        uint8_t src[128]{};
        float dst[129]{};
        dst[0] = -42;
        check(!strata_cpu_quant_row_bytes(type, 127) && !strata_cpu_dequant_row(type, src, dst, 129) &&
                  dst[0] == -42, "partial row must not write");
    }
    check(!strata_cpu_quant_row_bytes(0, INT64_MAX), "row byte overflow");
    check(!strata_cpu_quant_supported(255), "unknown format");
}

void directory() {
    using strata::TensorInfo;
    using strata::universal::validate_universal_directory;
    // All 27 pre-existing raw formats, ordered independently of the C dispatch.
    for (int t : {0,1,2,3,6,7,8,10,11,12,13,14,16,17,18,19,20,21,22,23,29,30,34,35,39,40,42}) {
        validate_universal_directory({{"weight", {256}, uint32_t(t), 0}},
                                     strata_cpu_quant_row_bytes(t, 256), 32);
    }
    const TensorInfo table{"per_layer_token_embd.weight", {32, 2}, 43, 0};
    const TensorInfo projection{"projection", {128, 2}, 41, 64};
    validate_universal_directory({projection, table}, 100, 32);
    auto reject = [](const std::vector<TensorInfo>& tensors, uint64_t bytes, uint64_t align,
                     const char* reason) {
        try {
            validate_universal_directory(tensors, bytes, align);
        } catch (const std::runtime_error& ex) {
            check(std::string(ex.what()).find(reason) != std::string::npos, "directory rejection reason");
            return;
        }
        throw std::runtime_error("accepted malformed or transformed weights");
    };
    reject({table, projection}, 99, 32, "projection");
    reject({table, projection}, 100, 24, "alignment");
    reject({table}, 64, 131072, "alignment");
    reject({table, {"alias", {128}, 143, 32}}, 64, 32, "overlapping");
    reject({{"bad", {128}, 142, 4}}, 38, 32, "alignment");
    reject({{"partial", {64, 2}, 41, 0}}, 18, 32, "partial");
    reject({{"zero", {0, 2}, 43, 0}}, 64, 32, "zero");
    reject({{"wrap", {128, UINT64_MAX}, 142, 0}}, UINT64_MAX, 32, "wrap");
    reject({{"wrap", {128}, 142, UINT64_MAX - 31}}, UINT64_MAX, 32, "wrap");
    reject({{"unknown", {128}, UINT32_MAX, 0}}, 128, 32, "unsupported");
    for (uint32_t t = 144; t <= 149; ++t)
        reject({{"rotated", {128}, t, 0}}, 128, 32, "Gyro");
}

void ple_boundaries(const std::filesystem::path& path) {
    const std::vector<fixture::Kv> metadata{
        fixture::str("general.architecture", "fixture"),
        fixture::u32("fixture.ple.ngram_size", 3),
        fixture::u64s("fixture.ple.layer_multipliers", {1, 4, 16}),
        fixture::u64s("fixture.ple.head_vocab_sizes", {257}),
        fixture::u64s("fixture.ple.head_offsets", {0}),
    };
    fixture::write(path, metadata, {{"per_layer_token_embd.weight", {1, 257}, 43, 1, 0, {}}});
    const strata::GgufModel model({path.string()});
    strata::universal::PleSidecar side;
    std::string error;
    if (!side.open(model, {}, error)) throw std::runtime_error(error);
    check(side.heads() == 1 && side.ngram_size() == 3, "unexpected PLE fixture shape");
    side.set_end_tokens({91, 92});
    // State the two expected predecessors explicitly so the reference never scans history.
    const auto expect = [&](const std::vector<int32_t>& tokens, int32_t previous, int32_t older,
                            const char* name) {
        uint64_t row = UINT64_MAX;
        side.row_indices(tokens.data(), int64_t(tokens.size()) - 1, tokens.back(), &row);
        const auto mixed = uint64_t(tokens.back()) ^ (uint64_t(previous) << 2) ^ (uint64_t(older) << 4);
        check(row == mixed % 257, name);
    };
    expect({0}, -1, -1, "PLE position zero");
    expect({3, 91, 7}, -1, -1, "PLE immediate EOS");
    expect({3, 91, 5, 92, 7}, -1, -1, "PLE latest EOS");
    expect({91, 3, 92, 0, 7}, 0, -1, "PLE EOS at window edge and real zero token");
    expect({91, 4, 0, 7}, 0, 4, "PLE EOS outside window");
    expect({4, 0, 91}, 0, 4, "PLE current EOS does not cut itself");
}

void split_directory() {
    namespace fs = std::filesystem;
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path dir = "universal-gguf-test-" + std::to_string(stamp);
    check(fs::create_directory(dir), "cannot create fixture directory");
    const auto first = dir / "head.gguf", second = dir / "body.gguf";
    const fixture::Tensor table{"per_layer_token_embd.weight", {32, 2}, 43, 1, 0, {}};
    const auto run = [&](std::vector<fixture::Kv> head, const std::vector<fixture::Kv>& body,
                         const char* rejected_key = nullptr) {
        head.push_back(fixture::str("general.architecture", "fixture"));
        std::vector<std::string> paths{first.string()};
        if (body.empty()) {
            fixture::write(first, head, {table});
        } else {
            fixture::write(first, head, {}); // Metadata only. The second shard omits architecture.
            fixture::write(second, body, {table});
            paths.push_back(second.string());
        }
        try {
            strata::universal::validate_universal_storage(strata::GgufModel(paths));
        } catch (const std::runtime_error& ex) {
            if (!rejected_key || std::string(ex.what()).find(rejected_key) == std::string::npos) throw;
            return;
        }
        check(!rejected_key, "accepted malformed split metadata");
    };
    auto head = fixture::split_keys(0, 2, 1);
    auto body = fixture::split_keys(1, 2, 1);
    run({}, {});
    run(fixture::split_keys(0, 1, 1), {});
    run(head, body);
    run({fixture::u16("split.no", 1)}, {}, "split");
    run(fixture::split_keys(1, 1, 1), {}, "split.no");
    run(fixture::split_keys(0, 0, 1), {}, "split.count");
    run(fixture::split_keys(0, 1, 2), {}, "split.tensors.count");
    run(fixture::split_keys(0, 2, 2), body, "split.tensors.count");
    for (size_t i = 0; i < body.size(); ++i) {
        auto wrong = body;
        wrong[i] = fixture::u32(body[i].key, body[i].u);
        run(head, wrong, body[i].key.c_str());
    }
    head.pop_back();
    run(head, body, "split.tensors.count");
    body.pop_back();
    run(head, body, "split.tensors.count");
    ple_boundaries(first);
    check(fs::remove(first) && fs::remove(second) && fs::remove(dir), "fixture cleanup");
}

void fp8() {
    uint8_t src[256]{};
    float dst[256]{};
    for (int i = 0; i < 256; ++i) src[i] = uint8_t(i);
    check(strata_cpu_dequant_row(43, src, dst, 256) == 1, "F8_E4M3 row");
    for (int i = 0; i < 256; ++i) {
        const int e = (i & 127) >> 3, m = i & 7;
        if ((i & 127) == 127) { check(std::isnan(dst[i]), "F8_E4M3 null value"); continue; }
        const float a = e == 0 ? std::ldexp(float(m), -9) : std::ldexp(1.0f + m / 8.0f, e - 7);
        check(std::abs(dst[i]) == a && std::signbit(dst[i]) == (i >= 128), "F8_E4M3 finite or zero");
    }
}

void signs_and_trits() {
    uint8_t src[34] = {0, 60};
    float dst[128]{};
    std::fill_n(src + 2, 32, uint8_t{0xe4});
    check(strata_cpu_dequant_row(41, src, dst, 128) == 1, "Q1_0 row");
    for (int i = 0; i < 128; ++i) check(dst[i] == ((0xe4 & (1 << (i % 8))) ? 1 : -1), "Q1_0 bits");
    check(strata_cpu_dequant_row(142, src, dst, 128) == 1, "PQ2_0 row");
    for (int i = 0; i < 128; ++i) check(dst[i] == float(i % 4 - 1), "PQ2_0 codes");
    for (int j = 0; j < 26; ++j) src[j] = uint8_t(13 * j + 7);
    src[26] = 0;
    src[27] = 188;
    check(strata_cpu_dequant_row(143, src, dst, 128) == 1, "PTQ1_0 row");
    int block = 0, out = 0;
    for (int width : {16, 8, 2}) {
        int radix = 3;
        const int digits = width == 2 ? 4 : 5;
        for (int k = 0; k < digits; ++k, radix *= 3)
            for (int j = 0; j < width; ++j)
                check(dst[out++] == float(1 - (radix * src[block + j] / 256) % 3), "PTQ1_0 trits");
        block += width;
    }
    check(out == 128, "PTQ1_0 output count");
}

void trellis() {
    // Binary16 results of a scalar bit-at-a-time walk, including the circular seam.
    constexpr int indices[] = {0, 1, 2, 3, 5, 83, 126, 127};
    constexpr uint16_t expected[][8] = {
        {0x3b9b, 0x39e3, 0x39f4, 0x411a, 0x3ccb, 0x3fd0, 0x3a2f, 0xb958},
        {0xb4ee, 0x3b5f, 0xb5dd, 0x3e4d, 0x38f9, 0xaf8b, 0xbd82, 0x3886},
        {0xb2d3, 0xbd8e, 0x367d, 0xbb76, 0xc02d, 0xb9ba, 0xbd82, 0x3886},
        {0x3d7c, 0xbd31, 0x40d8, 0x3f49, 0x3926, 0x348c, 0x3945, 0x3b80},
        {0x386f, 0xc2a5, 0xafd4, 0x3655, 0x3d1d, 0xbcb0, 0x3945, 0x3b80},
        {0x3d33, 0x3f4b, 0x3ebd, 0xbbe8, 0xbb78, 0xb9ba, 0x3945, 0x3b80},
    };
    for (size_t k = 0; k < std::size(expected); ++k) {
        const int t = 144 + int(k);
        uint8_t src[58] = {0, 60};
        float dst[128]{};
        const size_t bytes = strata_cpu_quant_row_bytes(t, 128);
        for (size_t j = 2; j < bytes; ++j) src[j] = uint8_t(29 * (j - 2) + 93);
        check(strata_cpu_dequant_row(t, src, dst, 128) == 1, "trellis row");
        for (size_t i = 0; i < std::size(indices); ++i)
            check(dst[indices[i]] == strata_fp16_to_f32_c(expected[k][i]), "trellis state/codeword");
    }
}

void dot_rows() {
    for (size_t i = 0; i < std::size(types); ++i) {
        // Three blocks cross the CPU dot tile and exercise a short final tile.
        uint8_t src[384]{};
        float dst[384]{};
        float x[384]{};
        if (types[i] == 43) {
            std::fill_n(src, 384, uint8_t{0x38});
        } else {
            for (int block = 0; block < 3; ++block)
                src[block * sizes[i] + (types[i] == 143 ? 27 : 1)] = uint8_t(60 + block);
        }
        check(strata_cpu_dequant_row(types[i], src, dst, 384) == 1, "multi-block row");
        x[383] = 1;
        check(dst[383] != 0 && strata_cpu_vec_dot_q(types[i], src, x, 384) == dst[383], "one-hot dot");
    }
}
} // namespace

int main() try {
    strata_cpu_isa_init();
    geometry();
    directory();
    split_directory();
    fp8();
    signs_and_trits();
    trellis();
    dot_rows();
    std::printf("PASS Universal CPU raw formats, directory, split metadata, PLE, 256 FP8 codes and dot (%s)\n",
                strata_cpu_isa_name());
    return 0;
} catch (const std::exception& ex) {
    std::fprintf(stderr, "FAIL %s\n", ex.what());
    return 1;
}
