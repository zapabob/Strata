#pragma once
// engine/include/strata/kernels/photon_sidecar_loader.hpp
// Audited C++20 GGUF v3 Sidecar Loader & Hardened PHOTON Retrofit Primitives for zapabob/Strata.
// Fixes S-CE-1..S-CE-7: ragged children OOB, short salience OOB, NaN/Inf softmax & partial_sort UB,
// 32-byte GGUF alignment, uint64 overflow/truncated-file fuzz safety, exact IEEE 754 FP16 decode.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <numeric>
#include <string>
#include <unordered_set>
#include <vector>

namespace strata::kernels {

struct PhotonSidecarBudget {
    int sink_tokens = 4;
    int local_window_tokens = 64;
    int retrieval_tokens = 64;
    int tool_context_tokens = 768;
    int active_turn_tokens = 512;
};

struct PhotonRetrofitLevelSafe {
    int width = 0;
    int chunk = 4;
    int prefix = 2;
    int rank = 32;
    int pool_heads = 4;
    bool split_pooling = true;

    std::vector<float> chunk_down;      // [rank, chunk * width]
    std::vector<float> chunk_up;        // [width, rank]
    std::vector<float> converter_down;  // [rank, width]
    std::vector<float> converter_up;    // [prefix * width, rank]
    std::vector<float> converter_gate;  // [prefix * width]
    std::vector<float> converter_bias;  // [prefix * width]
    std::vector<float> pool_query;      // [pool_heads * width]
    std::vector<float> salience;        // [width]

    static std::vector<float> matvec(const std::vector<float>& mat, const std::vector<float>& x) {
        if (mat.empty() || x.empty()) return {};
        const size_t cols = x.size();
        if (cols == 0 || (mat.size() % cols) != 0) return {};
        const size_t rows = mat.size() / cols;
        std::vector<float> out(rows, 0.0f);
        for (size_t r = 0; r < rows; ++r) {
            const float* row = mat.data() + r * cols;
            float acc = 0.0f;
            for (size_t c = 0; c < cols; ++c) acc += row[c] * x[c];
            out[r] = std::isfinite(acc) ? acc : 0.0f;
        }
        return out;
    }

    static float rms(const std::vector<float>& v) {
        if (v.empty()) return 1.0f;
        double s = 0.0;
        for (float x : v) {
            if (std::isfinite(x)) s += (double) x * (double) x;
        }
        const double m = s / (double) v.size();
        return (m > 0.0 && std::isfinite(m)) ? (float) std::sqrt(m) : 1.0f;
    }

    std::vector<float> compress(const std::vector<std::vector<float>>& children) const {
        if (width <= 0) return {};
        std::vector<float> result((size_t) width, 0.0f);
        const int n = (int) children.size();
        if (n <= 0) return result;
        // S-CE-1 guard: validate every child has exact length == width
        for (int c = 0; c < n; ++c) {
            if ((int) children[c].size() != width) return result;
        }

        if (!chunk_down.empty() && !chunk_up.empty() && n == chunk &&
            chunk_down.size() == (size_t) rank * (size_t) chunk * (size_t) width &&
            chunk_up.size() == (size_t) width * (size_t) rank) {
            std::vector<float> concat;
            concat.reserve((size_t) chunk * (size_t) width);
            for (const auto& ch : children) concat.insert(concat.end(), ch.begin(), ch.end());
            auto delta = matvec(chunk_up, matvec(chunk_down, concat));
            if ((int) delta.size() == width) result = std::move(delta);
        }

        // S-CE-2 & S-CE-3 guards: validate salience size and handle NaN/Inf scores safely
        const bool use_sal = ((int) salience.size() == width);
        if (!pool_query.empty() && pool_heads > 0 && (int) pool_query.size() == pool_heads * width) {
            const float scale = 1.0f / std::sqrt((float) width);
            std::vector<float> weights((size_t) n, 0.0f), scores((size_t) n, 0.0f);
            for (int h = 0; h < pool_heads; ++h) {
                const float* qh = pool_query.data() + (size_t) h * (size_t) width;
                float mx = -std::numeric_limits<float>::infinity();
                for (int c = 0; c < n; ++c) {
                    float s = 0.0f;
                    for (int d = 0; d < width; ++d) s += children[c][d] * qh[d];
                    if (use_sal) {
                        float sal = 0.0f;
                        for (int d = 0; d < width; ++d) sal += children[c][d] * salience[d];
                        s += sal;
                    }
                    const float sc = s * scale;
                    scores[c] = std::isfinite(sc) ? sc : -1e30f;
                    if (scores[c] > mx) mx = scores[c];
                }
                if (!std::isfinite(mx)) mx = 0.0f;
                float denom = 0.0f;
                for (int c = 0; c < n; ++c) {
                    const float e = std::exp(std::max(-80.0f, scores[c] - mx));
                    scores[c] = std::isfinite(e) ? e : 0.0f;
                    denom += scores[c];
                }
                const bool ok_d = (denom > 1e-12f && std::isfinite(denom));
                const float inv = ok_d ? (1.0f / denom) : (1.0f / (float) n);
                if (split_pooling && (width % pool_heads == 0)) {
                    const int sw = width / pool_heads;
                    for (int c = 0; c < n; ++c) {
                        const float w = ok_d ? (scores[c] * inv) : inv;
                        for (int d = h * sw; d < (h + 1) * sw; ++d) result[d] += w * children[c][d];
                    }
                } else {
                    for (int c = 0; c < n; ++c) {
                        const float w = ok_d ? (scores[c] * inv) : inv;
                        weights[c] += w / (float) pool_heads;
                    }
                }
            }
            if (!(split_pooling && (width % pool_heads == 0))) {
                for (int c = 0; c < n; ++c)
                    for (int d = 0; d < width; ++d) result[d] += weights[c] * children[c][d];
            }
            return result;
        }

        const float inv_n = 1.0f / (float) n;
        for (int c = 0; c < n; ++c)
            for (int d = 0; d < width; ++d) result[d] += children[c][d] * inv_n;
        return result;
    }

    std::vector<std::vector<float>> condition(const std::vector<float>& parent, float target_rms = 1.0f) const {
        if (prefix <= 0 || width <= 0) return {};
        std::vector<std::vector<float>> out((size_t) prefix, std::vector<float>((size_t) width, 0.0f));
        if ((int) parent.size() != width) return out;
        const float inv_rms = 1.0f / std::max(rms(parent), 1e-6f);
        std::vector<float> p_norm((size_t) width);
        for (int d = 0; d < width; ++d) {
            const float v = parent[d] * inv_rms;
            p_norm[d] = std::isfinite(v) ? v : 0.0f;
        }
        std::vector<float> delta;
        if (!converter_down.empty() && !converter_up.empty() &&
            converter_down.size() == (size_t) rank * (size_t) width &&
            converter_up.size() == (size_t) prefix * (size_t) width * (size_t) rank) {
            delta = matvec(converter_up, matvec(converter_down, p_norm));
        }
        for (int s = 0; s < prefix; ++s) {
            for (int d = 0; d < width; ++d) {
                const size_t k = (size_t) s * (size_t) width + (size_t) d;
                const float g = (k < converter_gate.size() && std::isfinite(converter_gate[k])) ? converter_gate[k] : 1.0f;
                const float b = (k < converter_bias.size() && std::isfinite(converter_bias[k])) ? converter_bias[k] : 0.0f;
                const float dl = (k < delta.size() && std::isfinite(delta[k])) ? delta[k] : 0.0f;
                out[s][d] = target_rms * (p_norm[d] * g + dl + b);
            }
        }
        return out;
    }
};

// Exact IEEE 754 binary16 -> binary32 decoder (handles subnormals, -0.0, +/-Inf, NaN cleanly)
inline float fp16_to_fp32(uint16_t h) {
    const uint32_t sign = (uint32_t) (h & 0x8000u) << 16;
    const uint32_t exp  = (h >> 10) & 0x1Fu;
    const uint32_t mant = h & 0x03FFu;
    uint32_t bits = 0;
    if (exp == 0) {
        if (mant == 0) {
            bits = sign;
        } else {
            uint32_t m = mant;
            int e = -14;
            while ((m & 0x0400u) == 0) { m <<= 1; --e; }
            m &= 0x03FFu;
            bits = sign | ((uint32_t) (e + 127) << 23) | (m << 13);
        }
    } else if (exp == 31) {
        bits = sign | 0x7F800000u | (mant << 13);
    } else {
        bits = sign | ((exp + 112u) << 23) | (mant << 13);
    }
    float f = 0.0f;
    std::memcpy(&f, &bits, 4);
    return f;
}

struct PhotonSidecarPack {
    std::string base_sha256;
    int width = 0;
    int chunk = 4;
    int prefix = 2;
    int rank = 32;
    int pool_heads = 4;
    bool split_pooling = true;
    int n_layers = 0;
    int n_levels = 0;
    PhotonSidecarBudget budget;
    // levels[layer_idx][level_idx]
    std::vector<std::vector<PhotonRetrofitLevelSafe>> levels;
};

namespace detail {
inline bool read_exact(const uint8_t* buf, size_t len, size_t& pos, void* dst, size_t n) {
    if (n > len || pos > len - n) return false;
    std::memcpy(dst, buf + pos, n);
    pos += n;
    return true;
}
template <typename T>
inline bool read_pod(const uint8_t* buf, size_t len, size_t& pos, T& out) {
    return read_exact(buf, len, pos, &out, sizeof(T));
}
inline bool read_gguf_str(const uint8_t* buf, size_t len, size_t& pos, std::string& out) {
    uint64_t n = 0;
    if (!read_pod(buf, len, pos, n) || n > (1ull << 24) || n > len - pos) return false;
    out.assign(reinterpret_cast<const char*>(buf + pos), (size_t) n);
    pos += (size_t) n;
    return true;
}
inline bool skip_gguf_val(const uint8_t* buf, size_t len, size_t& pos, uint32_t vtype) {
    switch (vtype) {
        case 0: case 1: case 7: { uint8_t x; return read_pod(buf, len, pos, x); }
        case 2: case 3: { uint16_t x; return read_pod(buf, len, pos, x); }
        case 4: case 5: case 6: { uint32_t x; return read_pod(buf, len, pos, x); }
        case 10: case 11: case 12: { uint64_t x; return read_pod(buf, len, pos, x); }
        case 8: { std::string s; return read_gguf_str(buf, len, pos, s); }
        case 9: {
            uint32_t et = 0; uint64_t cnt = 0;
            if (!read_pod(buf, len, pos, et) || !read_pod(buf, len, pos, cnt) || cnt > (1ull << 20)) return false;
            for (uint64_t i = 0; i < cnt; ++i) if (!skip_gguf_val(buf, len, pos, et)) return false;
            return true;
        }
        default: return false;
    }
}
}  // namespace detail

inline bool load_photon_sidecar_gguf(const std::string& path, PhotonSidecarPack& out, std::string& err,
                                     const std::string& expected_base_sha256 = "", bool reject_nonfinite = true) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) { err = "cannot open sidecar file: " + path; return false; }
    const std::streamsize sz = f.tellg();
    if (sz < 24 || sz > (1ll << 30)) { err = "invalid sidecar file size"; return false; }
    f.seekg(0, std::ios::beg);
    std::vector<uint8_t> buf((size_t) sz);
    if (!f.read(reinterpret_cast<char*>(buf.data()), sz)) { err = "read failed"; return false; }

    size_t pos = 0;
    const size_t len = buf.size();
    char magic[4] = {};
    uint32_t version = 0;
    uint64_t n_tensors = 0, n_kv = 0;
    if (!detail::read_exact(buf.data(), len, pos, magic, 4) || std::memcmp(magic, "GGUF", 4) != 0) {
        err = "bad GGUF magic"; return false;
    }
    if (!detail::read_pod(buf.data(), len, pos, version) || version != 3u) {
        err = "unsupported GGUF version (need v3)"; return false;
    }
    if (!detail::read_pod(buf.data(), len, pos, n_tensors) || !detail::read_pod(buf.data(), len, pos, n_kv)) {
        err = "truncated GGUF header"; return false;
    }
    if (n_tensors > 65536 || n_kv > 4096) {
        err = "excessive tensor or metadata count"; return false;
    }

    uint32_t alignment = 32;
    std::string gtype;
    for (uint64_t i = 0; i < n_kv; ++i) {
        std::string key;
        uint32_t vtype = 0;
        if (!detail::read_gguf_str(buf.data(), len, pos, key) || !detail::read_pod(buf.data(), len, pos, vtype)) {
            err = "truncated metadata key"; return false;
        }
        auto read_u32 = [&](int& dst) -> bool {
            uint32_t v = 0; if (vtype != 4u || !detail::read_pod(buf.data(), len, pos, v)) return false;
            dst = (int) v; return true;
        };
        if (key == "general.type" && vtype == 8u) { if (!detail::read_gguf_str(buf.data(), len, pos, gtype)) { err = "bad general.type"; return false; } }
        else if (key == "general.alignment" && vtype == 4u) { if (!detail::read_pod(buf.data(), len, pos, alignment) || alignment == 0 || alignment > 65536u || (alignment & (alignment - 1)) != 0) { err = "bad alignment"; return false; } }
        else if (key == "photon.base_sha256" && vtype == 8u) { if (!detail::read_gguf_str(buf.data(), len, pos, out.base_sha256)) { err = "bad base_sha256"; return false; } }
        else if (key == "photon.width") { if (!read_u32(out.width)) { err = "bad width"; return false; } }
        else if (key == "photon.chunk") { if (!read_u32(out.chunk)) { err = "bad chunk"; return false; } }
        else if (key == "photon.prefix") { if (!read_u32(out.prefix)) { err = "bad prefix"; return false; } }
        else if (key == "photon.rank") { if (!read_u32(out.rank)) { err = "bad rank"; return false; } }
        else if (key == "photon.pool_heads") { if (!read_u32(out.pool_heads)) { err = "bad pool_heads"; return false; } }
        else if (key == "photon.n_layers") { if (!read_u32(out.n_layers)) { err = "bad n_layers"; return false; } }
        else if (key == "photon.n_levels") { if (!read_u32(out.n_levels)) { err = "bad n_levels"; return false; } }
        else if (key == "photon.split_pooling" && vtype == 7u) { uint8_t b = 0; if (!detail::read_pod(buf.data(), len, pos, b)) return false; out.split_pooling = (b != 0); }
        else { if (!detail::skip_gguf_val(buf.data(), len, pos, vtype)) { err = "unsupported metadata value"; return false; } }
    }

    if (gtype != "photon_sidecar") { err = "general.type != photon_sidecar"; return false; }
    if (!expected_base_sha256.empty() && out.base_sha256 != expected_base_sha256) {
        err = "base_sha256 mismatch"; return false;
    }
    if (out.width <= 0 || out.width > 16384 || out.chunk <= 0 || out.chunk > 64 ||
        out.prefix <= 0 || out.prefix > 64 || out.rank <= 0 || out.rank > 1024 ||
        out.pool_heads <= 0 || out.pool_heads > 64 || out.n_layers <= 0 || out.n_layers > 256 ||
        out.n_levels <= 0 || out.n_levels > 8) {
        err = "invalid photon geometry metadata"; return false;
    }

    struct TInfo { std::string name; uint64_t nelem; uint32_t ggml_type; uint64_t offset; };
    std::vector<TInfo> tinfos;
    std::unordered_set<std::string> seen_names;
    tinfos.reserve((size_t) n_tensors);
    for (uint64_t i = 0; i < n_tensors; ++i) {
        TInfo ti{};
        uint32_t ndim = 0;
        if (!detail::read_gguf_str(buf.data(), len, pos, ti.name) || !detail::read_pod(buf.data(), len, pos, ndim) || ndim == 0 || ndim > 4) {
            err = "bad tensor header"; return false;
        }
        uint64_t nelem = 1;
        for (uint32_t d = 0; d < ndim; ++d) {
            uint64_t dim = 0;
            if (!detail::read_pod(buf.data(), len, pos, dim) || dim == 0 || dim > (1ull << 26)) { err = "bad tensor dim"; return false; }
            if (nelem > (1ull << 28) / dim) { err = "tensor element count overflow"; return false; }
            nelem *= dim;
        }
        ti.nelem = nelem;
        if (!detail::read_pod(buf.data(), len, pos, ti.ggml_type) || !detail::read_pod(buf.data(), len, pos, ti.offset)) {
            err = "truncated tensor type/offset"; return false;
        }
        if (ti.ggml_type != 0u && ti.ggml_type != 1u) { err = "only F32(0) and F16(1) supported in sidecar"; return false; }
        if (!seen_names.insert(ti.name).second) { err = "duplicate tensor name: " + ti.name; return false; }
        tinfos.push_back(std::move(ti));
    }

    const size_t data_base = (pos + (size_t) alignment - 1) & ~((size_t) alignment - 1);
    if (data_base > len) { err = "truncated before tensor data section"; return false; }

    out.levels.assign((size_t) out.n_layers, std::vector<PhotonRetrofitLevelSafe>((size_t) out.n_levels));
    for (int l = 0; l < out.n_layers; ++l) {
        for (int v = 0; v < out.n_levels; ++v) {
            auto& lv = out.levels[l][v];
            lv.width = out.width; lv.chunk = out.chunk; lv.prefix = out.prefix;
            lv.rank = out.rank; lv.pool_heads = out.pool_heads; lv.split_pooling = out.split_pooling;
        }
    }

    for (const auto& ti : tinfos) {
        const uint64_t bpe = (ti.ggml_type == 0u) ? 4ull : 2ull;
        if (ti.nelem > ((uint64_t) len) / bpe) { err = "tensor byte size overflow"; return false; }
        const uint64_t nbytes = ti.nelem * bpe;
        if (ti.offset > (uint64_t) (len - data_base) || nbytes > (uint64_t) (len - data_base) - ti.offset) {
            err = "tensor out of file bounds: " + ti.name; return false;
        }
        const uint8_t* ptr = buf.data() + data_base + (size_t) ti.offset;
        std::vector<float> vals((size_t) ti.nelem);
        if (ti.ggml_type == 0u) {
            std::memcpy(vals.data(), ptr, (size_t) nbytes);
        } else {
            for (size_t k = 0; k < (size_t) ti.nelem; ++k) {
                uint16_t h = 0;
                std::memcpy(&h, ptr + 2 * k, 2);
                vals[k] = fp16_to_fp32(h);
            }
        }
        if (reject_nonfinite) {
            for (float x : vals) {
                if (!std::isfinite(x)) { err = "non-finite weight in tensor: " + ti.name; return false; }
            }
        }
        // Parse "photon.blk.<L>.lvl.<V>.<field>"
        int l = -1, v = -1;
        char field[64] = {};
        int consumed = 0;
        if (std::sscanf(ti.name.c_str(), "photon.blk.%d.lvl.%d.%63s%n", &l, &v, field, &consumed) != 3 ||
            consumed != (int) ti.name.size() ||
            l < 0 || l >= out.n_layers || v < 0 || v >= out.n_levels) {
            err = "bad tensor name: " + ti.name; return false;
        }
        auto& lv = out.levels[l][v];
        const std::string fn(field);
        const size_t W = (size_t) out.width, C = (size_t) out.chunk, P = (size_t) out.prefix, R = (size_t) out.rank, H = (size_t) out.pool_heads;
        auto expect_sz = [&](size_t want) -> bool {
            if (vals.size() == want) return true;
            err = "shape mismatch in tensor: " + ti.name;
            return false;
        };
        if (fn == "chunk_down") { if (!expect_sz(R * C * W)) return false; lv.chunk_down = std::move(vals); }
        else if (fn == "chunk_up") { if (!expect_sz(W * R)) return false; lv.chunk_up = std::move(vals); }
        else if (fn == "converter_down") { if (!expect_sz(R * W)) return false; lv.converter_down = std::move(vals); }
        else if (fn == "converter_up") { if (!expect_sz(P * W * R)) return false; lv.converter_up = std::move(vals); }
        else if (fn == "converter_gate") { if (!expect_sz(P * W)) return false; lv.converter_gate = std::move(vals); }
        else if (fn == "converter_bias") { if (!expect_sz(P * W)) return false; lv.converter_bias = std::move(vals); }
        else if (fn == "pool_query") { if (!expect_sz(H * W)) return false; lv.pool_query = std::move(vals); }
        else if (fn == "salience") { if (!expect_sz(W)) return false; lv.salience = std::move(vals); }
        else { err = "unknown sidecar tensor field: " + ti.name; return false; }
    }
    return true;
}

}  // namespace strata::kernels
