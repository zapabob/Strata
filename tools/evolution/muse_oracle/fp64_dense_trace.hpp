#pragma once
#include "fp64_dense.hpp"
#include "../../../engine/tests/muse_glimmer/fp64_gguf.hpp"
#include <charconv>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <string_view>

namespace dense_audit {
inline int integer(std::string_view text, int lo, int hi) {
    int value = 0;
    const auto r = std::from_chars(text.data(), text.data()+text.size(), value);
    require(r.ec == std::errc{} && r.ptr == text.data()+text.size() && value >= lo && value <= hi,
            "integer outside audit bounds");
    return value;
}

// Do not count a second label or an alias of the same directory as another measurement.
inline void distinct_traces(const std::filesystem::path& a, const std::filesystem::path& b) {
    require(std::filesystem::is_directory(a) && std::filesystem::is_directory(b) &&
            !std::filesystem::equivalent(a, b), "trace directories must be different");
}
inline std::ifstream source_file(const std::filesystem::path& path, uint64_t bytes) {
    require(std::filesystem::is_regular_file(path) && std::filesystem::file_size(path) == bytes,
            "missing or incorrectly sized trace " + path.filename().string());
    std::ifstream in(path, std::ios::binary);
    in.exceptions(std::ios::badbit | std::ios::failbit);
    return in;
}
inline std::vector<int> parse_ids(std::string_view line, bool generated) {
    constexpr std::string_view space = " \t\r\n";
    auto trim = [&]() {
        line.remove_prefix(std::min(line.size(), line.find_first_not_of(space)));
        if (!line.empty()) line = line.substr(0, line.find_last_not_of(space)+1);
    };
    if (line.starts_with("\xef\xbb\xbf")) line.remove_prefix(3);
    trim();
    if (generated && line.starts_with("gen:")) {
        line.remove_prefix(4);
        trim();
    }
    // Reject empty CSV fields, since silently dropping one changes positions.
    const bool csv = line.find(',') != std::string_view::npos;
    std::vector<int> ids;
    while (!line.empty()) {
        require(ids.size() < max_steps, "too many token IDs");
        const size_t end = line.find_first_of(" \t\r\n,");
        ids.push_back(integer(line.substr(0, end), 0, muse_audit::VOC-1));
        if (end == std::string_view::npos) break;
        line.remove_prefix(end);
        trim();
        if (csv) {
            require(line.starts_with(','), "mixed token separators");
            line.remove_prefix(1);
            trim();
            require(!line.empty(), "trailing comma in token list");
        }
    }
    require(!ids.empty(), "empty token list");
    return ids;
}
inline std::vector<int> token_file(const std::filesystem::path& path, bool generated) {
    const auto size = std::filesystem::file_size(path);
    require(size > 0 && size <= 4096, "bad token file size");
    auto file = source_file(path, size);
    std::string line(size_t(size), '\0');
    file.read(line.data(), std::streamsize(size));
    return parse_ids(line, generated);
}

inline void read_row(std::istream& in, Row dst) {
    std::vector<float> temp(dst.size());
    require(bool(in.read(reinterpret_cast<char*>(temp.data()), std::streamsize(temp.size()*sizeof(float)))),
            "short trace row");
    std::copy(temp.begin(), temp.end(), dst.begin());
    finite(dst, "production trace");
}
inline Batch read_batch(const std::filesystem::path& path, int steps, int cols) {
    Batch x(steps, cols);
    auto in = source_file(path, x.data.size()*sizeof(float));
    for (int r = 0; r < steps; ++r) read_row(in, x[r]);
    return x;
}

struct Trace {
    std::string name;
    bool cpu;
    std::filesystem::path dir;
    std::vector<int> teacher, generated;
    bool has_embedding = false;
    std::vector<Batch> cpu_rows;
    explicit Trace(std::string label, bool cpu_only, const std::filesystem::path& path)
        : name(std::move(label)), cpu(cpu_only), dir(path) {
        require(!name.empty() && name.size() <= 32 &&
                name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")
                == std::string::npos && name != "reference", "invalid trace label");
        teacher = token_file(dir/"tokens.txt", false);
        generated = token_file(dir/"gen.txt", true);
        if (cpu) load_cpu();
        else {
            int count = 0;
            for (int i = 0; i < steps(); ++i)
                count += std::filesystem::is_regular_file(layer_file(i, -1));
            require(count == 0 || count == steps(), "partial layer -1 trace");
            has_embedding = count == steps();
            for (int layer = has_embedding ? -1 : 0; layer < muse_audit::L; ++layer)
                for (int i = 0; i < steps(); ++i)
                    require(std::filesystem::file_size(layer_file(i, layer)) == muse_audit::N * sizeof(float),
                            "CUDA hidden size mismatch in " + layer_file(i, layer).filename().string());
            require(std::filesystem::file_size(dir/"logits.f32") ==
                    size_t(steps())*muse_audit::VOC*sizeof(float), "CUDA logits size mismatch");
        }
    }
    int steps() const { return int(teacher.size()); }
    std::filesystem::path layer_file(int pos, int layer) const {
        return dir/("step" + std::to_string(pos) + "_layer" + std::to_string(layer) + ".f32");
    }
    void load_cpu() {
        // strata_trace.cpp appends the embedding, every hidden row, then the logits per position.
        using namespace muse_audit;
        auto file = source_file(dir/"cpu.f32", size_t(steps())*((L+1)*N + VOC)*sizeof(float));
        for (int l = -1; l <= L; ++l) cpu_rows.emplace_back(steps(), l == L ? VOC : N);
        for (int i = 0; i < steps(); ++i)
            for (auto& x : cpu_rows) read_row(file, x[i]);
        has_embedding = true;
    }
    Batch read(int layer) const {
        require(layer >= (has_embedding ? -1 : 0) && layer <= muse_audit::L, "bad trace layer");
        if (cpu) return cpu_rows.at(size_t(layer+1));
        if (layer == muse_audit::L) return read_batch(dir/"logits.f32", steps(), muse_audit::VOC);
        Batch x(steps(), muse_audit::N);
        for (int i = 0; i < steps(); ++i) {
            auto file = source_file(layer_file(i, layer), muse_audit::N*sizeof(float));
            read_row(file, x[i]);
        }
        return x;
    }
};

// Accumulate squared errors, not a mean of per-position RMSE values.
// Ties retain the first position and coordinate in causal order.
struct Aggregate {
    size_t n = 0, unequal = 0, coordinate = 0;
    int worst_position = -1;
    double max_abs = 0, squares = 0, reference = 0, actual = 0;
    void add(int position, View ref, View observed, const Error& e) {
        if (worst_position == -1 || e.max_abs > max_abs) {
            worst_position = position;
            coordinate = e.worst;
            max_abs = e.max_abs;
            reference = ref[coordinate];
            actual = observed[coordinate];
        }
        n += ref.size();
        unequal += e.unequal;
        squares += e.squares;
        require(std::isfinite(squares), "aggregate error overflow");
    }
    double rmse() const {
        require(n > 0, "empty metric aggregate");
        return std::sqrt(squares/double(n));
    }
};

inline int first_mismatch(const std::vector<int>& a, const std::vector<int>& b) {
    const auto p = std::mismatch(a.begin(), a.end(), b.begin(), b.end());
    return p.first == a.end() && p.second == b.end() ? -1 : int(p.first-a.begin());
}
inline int first_eos(const std::vector<int>& ids, int eos) {
    const auto it = std::find(ids.begin(), ids.end(), eos);
    return it == ids.end() ? -1 : int(it-ids.begin());
}
inline std::ofstream output_file(const std::filesystem::path& path) {
    require(!std::filesystem::exists(path), "output already exists");
    std::ofstream out(path, std::ios::binary);
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out << std::setprecision(17);
    return out;
}
} // namespace dense_audit
