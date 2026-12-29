// Bounded reads from a single protected Dense GGUF. Never map the full file.
#pragma once
#include "fp64_dense_device.hpp"
#include "../../../engine/tests/muse_glimmer/fp64_weight.hpp"
#ifdef _WIN32
#include "../../../engine/src/muse_glimmer/muse_io_guard.hpp"
#ifdef _MSC_VER
// The shared guard inspects _wgetenv before any device workers start. This
// process never changes its environment. Keep /WX active in audit code.
#pragma warning(push)
#pragma warning(disable: 4996)
#endif
#include "../../../engine/src/muse_glimmer/muse_file_guard.hpp"
#ifdef _MSC_VER
#pragma warning(pop)
#endif
#include "../../../engine/src/muse_glimmer/direct_read.hpp"
#endif
#include <filesystem>
#include <streambuf>

namespace dense_audit {
namespace fs = std::filesystem;
namespace ma = muse_audit;
using Bytes = std::vector<uint8_t>;

class File {
#ifdef _WIN32
    strata::muse_glimmer::MuseIoGuard io_;
    strata::muse_glimmer::MuseFileGuard guard_;
    strata::muse_glimmer::DirectRead reader_;
#else
    std::ifstream file_;
#endif
    uint64_t size_ = 0;
public:
    uint64_t consumed = 0;
    explicit File(const fs::path& path) {
        require(fs::is_regular_file(path), "expected a local GGUF file");
#ifdef _WIN32
        require(bool(io_), "Muse I/O guard unavailable");
        require(guard_.protect(path), "cannot exclusively protect model");
        LARGE_INTEGER n{};
        require(GetFileSizeEx(guard_.shards().at(0), &n) && n.QuadPart > 0, "invalid model size");
        size_ = uint64_t(n.QuadPart);
#else
        file_.open(path, std::ios::binary);
        file_.exceptions(std::ios::badbit | std::ios::failbit);
        size_ = fs::file_size(path);
#endif
        require(size_ > 0 && size_ <= INT64_MAX, "unsupported file size");
    }
    uint64_t size() const { return size_; }
    void read(uint64_t offset, std::span<uint8_t> dst) {
        require(offset <= size_ && dst.size() <= size_ - offset &&
                dst.size() <= (32u << 20) && !dst.empty(), "invalid model byte range");
#ifdef _WIN32
        size_t received = 0;
        reader_.visit(guard_.shards().at(0), offset, dst.size(),
            [&](const uint8_t* data, size_t n) {
                require(n <= dst.size()-received, "direct read overrun");
                std::memcpy(dst.data()+received, data, n);
                received += n;
            });
        require(received == dst.size(), "partial direct model read");
#else
        file_.seekg(std::streamoff(offset));
        file_.read(reinterpret_cast<char*>(dst.data()), std::streamsize(dst.size()));
#endif
        consumed += dst.size();
    }
};

// Header::parse needs the model's true file length, then reads just a bounded
// prefix. Reuse the same protected file object for that prefix and all weights.
class HeaderBuffer final : public std::streambuf {
    File& model_;
    Bytes buffer_;
    uint64_t next_ = 0;
    int_type underflow() override {
        if (next_ == model_.size()) return traits_type::eof();
        const auto n = size_t(std::min<uint64_t>(model_.size()-next_, buffer_.size()));
        model_.read(next_, std::span<uint8_t>(buffer_).first(n));
        next_ += n;
        auto* first = reinterpret_cast<char*>(buffer_.data());
        setg(first, first, first+n);
        return traits_type::to_int_type(*first);
    }
    pos_type seekoff(off_type off, std::ios_base::seekdir dir, std::ios_base::openmode mode) override {
        if (!(mode & std::ios_base::in) || off != 0) return pos_type(-1);
        if (dir == std::ios_base::cur)
            return pos_type(off_type(next_) - (gptr() ? egptr()-gptr() : 0));
        if (dir != std::ios_base::end && dir != std::ios_base::beg) return pos_type(-1);
        next_ = dir == std::ios_base::end ? model_.size() : 0;
        setg(nullptr, nullptr, nullptr);
        return pos_type(off_type(next_));
    }
    pos_type seekpos(pos_type pos, std::ios_base::openmode mode) override {
        return pos == pos_type(0) ? seekoff(0, std::ios_base::beg, mode) : pos_type(-1);
    }
public:
    explicit HeaderBuffer(File& model) : model_(model), buffer_(4u << 20) {}
};

inline ma::Directory inventory(File& file) {
    HeaderBuffer buffer(file);
    std::istream stream(&buffer);
    auto d = ma::Header(stream).parse();
    ma::validate_muse(d);
    return d;
}
inline Shape shape(const ma::Directory& d) {
    const auto param = [&](const char* key) { return d.meta.at(std::string("muse-glimmer.") + key); };
    Shape s{ma::N, ma::H, ma::KH, ma::D, ma::FF, ma::VOC,
            int(param("attention.sliding_window")), param("attention.layer_norm_rms_epsilon"),
            param("rope.freq_base"), param("logit_scale"), param("final_logit_softcapping")};
    s.validate();
    return s;
}

class Weights {
    Device& gpu_;
    File& file_;
    const ma::Directory& dir_;
    Bytes packed_;
    void decode_row(const ma::Tensor& t, int row, Row dst) {
        require(row >= 0 && uint64_t(row) < t.rows && t.cols() == dst.size(), "bad row " + t.name);
        packed_.resize(size_t(t.row_bytes));
        file_.read(t.start + uint64_t(row)*t.row_bytes, packed_);
        for (size_t i = 0; i < dst.size(); ++i) dst[i] = ma::at(t.kind, packed_.data(), i);
    }
public:
    Weights(Device& gpu, File& file, const ma::Directory& dir) : gpu_(gpu), file_(file), dir_(dir) {}
    Vec vector(const std::string& name) {
        const auto& t = dir_.tensor(name);
        require(t.rows == 1 && t.kind.id == 0 && t.cols() <= ma::N, "bad norm tensor " + name);
        Vec result(size_t(t.cols()));
        decode_row(t, 0, result);
        return result;
    }
    Batch embed(const std::vector<int>& ids, double epsilon) {
        Batch x(int(ids.size()), ma::N);
        const auto& t = dir_.tensor("token_embd.weight");
        for (int r = 0; r < x.rows; ++r) {
            decode_row(t, ids[r], x[r]);
            rms(x[r], epsilon);
        }
        return x;
    }
    Batch project(const std::string& name, const Batch& input, int out_cols) {
        const auto& t = dir_.tensor(name);
        require(t.cols() == uint64_t(input.cols) && t.rows == uint64_t(out_cols) &&
                t.row_bytes <= uint64_t(max_input/256)*210, "bad matrix " + name);
        Batch output(input.rows, out_cols);
        gpu_.input(input);
        for (int r = 0; r < out_cols; r += tile_rows) {
            const int n = std::min(tile_rows, out_cols-r);
            packed_.resize(size_t(n)*t.row_bytes);
            file_.read(t.start + uint64_t(r)*t.row_bytes, packed_);
            gpu_.tile(t.kind.id, packed_, r, n, output);
        }
        finite(output.data, name);
        return output;
    }
};
} // namespace dense_audit
