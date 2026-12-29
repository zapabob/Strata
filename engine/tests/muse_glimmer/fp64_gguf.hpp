#pragma once
// A bounded, independent GGUF v3 reader for the mixed-weight audit.
// No external struct layouts or file-reader APIs are used. Validation finishes
// before a model allocation or any call into the CUDA runtime.
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace muse_audit {
using byte = std::uint8_t;
using u64 = std::uint64_t;
using u32 = std::uint32_t;
inline void check(bool ok, const std::string& why) {
    if (!ok) throw std::runtime_error(why);
}
inline u64 mul(u64 a, u64 b) {
    if (b && a > UINT64_MAX / b) throw std::runtime_error("product overflow");
    return a * b;
}
inline u64 add(u64 a, u64 b) {
    if (a > UINT64_MAX - b) throw std::runtime_error("sum overflow");
    return a + b;
}
inline u64 aligned(u64 x, u64 n) { return add(x, n-1) & ~(n-1); }

struct Format { u32 id, width, bytes; const char* name; };
constexpr Format types[] = {
    {0,1,4,"F32"}, {1,1,2,"F16"}, {2,32,18,"Q4_0"},
    {3,32,20,"Q4_1"}, {6,32,22,"Q5_0"}, {7,32,24,"Q5_1"},
    {8,32,34,"Q8_0"}, {10,256,84,"Q2_K"}, {11,256,110,"Q3_K"},
    {12,256,144,"Q4_K"}, {13,256,176,"Q5_K"}, {14,256,210,"Q6_K"},
    {16,256,66,"IQ2_XXS"}, {17,256,74,"IQ2_XS"}, {18,256,98,"IQ3_XXS"},
    {19,256,50,"IQ1_S"}, {20,32,18,"IQ4_NL"}, {21,256,110,"IQ3_S"},
    {22,256,82,"IQ2_S"}, {23,256,136,"IQ4_XS"}, {29,256,56,"IQ1_M"},
    {30,1,2,"BF16"}, {34,256,54,"TQ1_0"}, {35,256,66,"TQ2_0"},
    {39,32,17,"MXFP4"}, {40,64,36,"NVFP4"}, {41,128,18,"Q1_0"},
    {42,64,18,"Q2_0"},
    {43,1,1,"F8_E4M3"}, {142,128,34,"PQ2_0"}, {143,128,28,"PTQ1_0"},
    {144,128,34,"TQ2_T"}, {145,128,26,"TQK6"}, {146,128,30,"TQK7"},
    {147,128,42,"TQP5"}, {148,128,50,"TQP6"}, {149,128,58,"TQP7"},
};
inline Format format(u32 id) {
    for (const auto& f : types) if (id == f.id) return f;
    throw std::runtime_error("unsupported GGUF tensor type " + std::to_string(id));
}
struct Tensor {
    std::string name;
    u32 rank{};
    std::array<u64,4> dims{1,1,1,1};
    Format kind{};
    u64 rows{}, row_bytes{}, blocks{}, bytes{}, offset{}, start{}, end{};
    u64 cols() const { return dims[0]; }
};
struct Directory {
    u64 file_bytes{}, data_start{}, alignment{32};
    std::map<std::string, Tensor> tensors;
    std::string arch;
    std::map<std::string,double> meta;
    std::vector<byte> sliding;
    const Tensor& tensor(const std::string& name) const {
        auto it = tensors.find(name);
        if (it == tensors.end()) throw std::runtime_error("missing tensor " + name);
        return it->second;
    }
    void write(const std::string& name) const {
        std::ofstream out(name);
        out.exceptions(std::ios::failbit | std::ios::badbit);
        out << "name,type,id,rank,ne0,ne1,ne2,ne3,relative_offset,data_start,start,blocks,row_bytes,bytes,end_exclusive,file_bytes,alignment\n";
        for (const auto& [key,t] : tensors) {
            out << key << ',' << t.kind.name << ',' << t.kind.id << ',' << t.rank;
            for (auto d : t.dims) out << ',' << d;
            out << ',' << t.offset << ',' << data_start << ',' << t.start << ',' << t.blocks << ','
                << t.row_bytes << ',' << t.bytes << ',' << t.end << ',' << file_bytes << ',' << alignment << '\n';
        }
        out.close();
    }
};

class Header {
    std::istream& file;
    u64 size{}, p{}, declared{};
    static constexpr u64 max_header = 256ull << 20;
    void room(u64 n) const {
        if (p > size || n > size - p || p > max_header || n > max_header-p)
            throw std::runtime_error("truncated or oversized GGUF header at " + std::to_string(p));
    }
    void bytes(void* buf, u64 n) {
        room(n);
        if (n && !file.read(static_cast<char*>(buf), static_cast<std::streamsize>(n)))
            throw std::runtime_error("short header read");
        p += n;
    }
    void skip(u64 n) {
        room(n);
        // A seek per vocabulary item is prohibitive on Windows.
        char scratch[4096];
        while (n) {
            const auto chunk = std::min<u64>(n, sizeof scratch);
            bytes(scratch, chunk);
            n -= chunk;
        }
    }
    template<class T> T get() { T x{}; bytes(&x, sizeof(T)); return x; }
    std::string str(u64 max) {
        u64 n = get<u64>();
        room(n);
        check(n && n <= max, "invalid GGUF name length");
        std::string s(size_t(n), '\0');
        bytes(s.data(), n);
        check(s.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-/") == std::string::npos,
              "unsupported character in identifier");
        return s;
    }
    static u32 unit(u32 t) {
        constexpr u32 fields[] = {1,1,2,2,4,4,4,1,0,0,8,8,8};
        if (t >= std::size(fields)) throw std::runtime_error("unknown metadata type");
        return fields[t];
    }
    void value(Directory& dir, const std::string& key) {
        const u32 t = get<u32>();
        if (key == "split.no" || key == "split.count") {
            check(t == 2, "expected UINT16");
            dir.meta[key] = get<std::uint16_t>();
        } else if (key == "split.tensors.count") {
            check(t == 5, "expected INT32");
            auto n = get<std::int32_t>();
            check(n > 0, "nonpositive tensor count");
            dir.meta[key] = n;
        } else if (key == "general.alignment") {
            check(t == 4, "alignment must be UINT32");
            dir.alignment = get<u32>();
            check(dir.alignment >= 8 && dir.alignment <= 65536 &&
                  !(dir.alignment & (dir.alignment - 1)), "unsupported GGUF alignment");
        } else if (key == "general.architecture") {
            check(t == 8, "architecture must be STRING");
            dir.arch = str(128);
        } else if (t == 9) {
            const u32 el = get<u32>();
            const u64 n = get<u64>();
            check(n <= (1ull << 24) && el != 9, "oversized or nested metadata array");
            if (key == "muse-glimmer.attention.sliding_window_pattern") {
                check(el == 7 && n == 52, "invalid Muse SWA pattern");
                dir.sliding.resize(size_t(n));
                bytes(dir.sliding.data(), n);
                for (auto flag : dir.sliding) check(flag <= 1, "invalid SWA bool");
            } else if (el == 8) {
                room(mul(n,8));
                for (u64 i=0;i<n;++i) skip(get<u64>());
            } else skip(mul(n, unit(el)));
        } else if (t == 8) skip(get<u64>());
        else if (t == 4) dir.meta[key] = get<u32>();
        else if (t == 6) dir.meta[key] = get<float>();
        else skip(unit(t));
    }
public:
    // For a remote header, declared is the verified HTTP Content-Range total.
    // Metadata reads must stay within the downloaded prefix.
    explicit Header(std::istream& f, u64 total=0) : file(f), declared(total) {
        static_assert(std::endian::native == std::endian::little);
        const auto end = file.seekg(0,std::ios::end).tellg();
        check(end >= 0, "GGUF stream not seekable");
        size = u64(end);
        file.seekg(0);
    }
    Directory parse() {
        Directory d;
        d.file_bytes = declared ? declared : size;
        check(size <= d.file_bytes && d.file_bytes <= INT64_MAX, "invalid declared length");
        check(get<u32>() == 0x46554747 && get<u32>() == 3, "expected little-endian GGUF v3");
        u64 nt = get<u64>(), nm = get<u64>();
        check(nt <= 65536 && nm <= 65536, "invalid GGUF counts");
        room(add(mul(nt,33),mul(nm,14)));
        std::set<std::string> keys;
        for (u64 i=0;i<nm;++i) {
            std::string k = str(65535);
            check(keys.insert(k).second,"duplicate metadata key " + k);
            try { value(d,k); }
            catch(const std::exception& e) { throw std::runtime_error(k + ": " + e.what()); }
        }
        for (u64 i=0;i<nt;++i) {
            Tensor a;
            a.name = str(64);
            try {
                a.rank = get<u32>();
                check(a.rank >= 1 && a.rank <= 4, "invalid rank");
                a.rows = 1;
                for (u32 j=0;j<a.rank;++j) {
                    a.dims[j] = get<u64>();
                    check(a.dims[j] && a.dims[j] <= INT64_MAX, "invalid dimension");
                    if (j) a.rows = mul(a.rows, a.dims[j]);
                }
                a.kind = format(get<u32>());
                check(a.cols() % a.kind.width == 0, "row not block-aligned");
                check(mul(a.rows, a.cols()) <= SIZE_MAX / sizeof(float), "tensor element count overflow");
                a.row_bytes = mul(a.cols()/a.kind.width, a.kind.bytes);
                a.blocks = mul(a.rows, a.cols()/a.kind.width);
                a.bytes = mul(a.rows, a.row_bytes);
                a.offset = get<u64>();
                check(a.offset % d.alignment == 0, "unaligned tensor");
                check(d.tensors.emplace(a.name,a).second, "duplicate tensor");
            } catch(const std::exception& e) { throw std::runtime_error(a.name + ": " + e.what()); }
        }
        d.data_start = aligned(p, d.alignment);
        // Some split files keep the model metadata in shard 0 with no tensor data.
        // Never generalize that exception to a standalone file or a missing body.
        if (!nt) {
            check(!d.arch.empty() && d.meta.contains("split.no") && d.meta.at("split.no")==0 &&
                  d.meta.contains("split.count") && d.meta.at("split.count")>1 &&
                  d.meta.contains("split.tensors.count") && d.data_start==d.file_bytes,
                  "invalid empty shard");
        }
        if (declared) check(d.data_start==size, "inexact header range");
        std::vector<const Tensor*> order;
        for (auto& [name, a] : d.tensors) {
            try {
                a.start = add(d.data_start,a.offset);
                a.end = add(a.start,a.bytes);
                check(a.end <= d.file_bytes, "truncated tensor");
            } catch(const std::exception& e) { throw std::runtime_error(name + ": " + e.what()); }
            order.push_back(&a);
        }
        std::sort(order.begin(),order.end(),[](auto a, auto b){return a->start < b->start;});
        for (size_t j=1;j<order.size();++j)
            check(order[j-1]->end <= order[j]->start,
                  "overlap " + order[j-1]->name + " / " + order[j]->name);
        return d;
    }
};

// Shard numbers are zero-based. Accept omission of the architecture only on
// later shards. Each local offset has already been checked against *its* file.
inline void validate_parts(const std::vector<Directory>& parts) {
    check(!parts.empty() && parts.size() <= 65535, "bad split size");
    const auto& head=parts.front();
    check(!head.arch.empty(), "missing primary architecture");
    std::set<std::string> names;
    u64 expected=0;
    for (size_t i=0; i<parts.size(); ++i) {
        const auto& d=parts[i];
        check(!d.tensors.empty() || (i==0 && d.meta.contains("split.count") &&
              d.meta.at("split.count")>1 && d.file_bytes==d.data_start),
              "invalid empty shard");
        check(d.arch.empty() || d.arch==head.arch, "architecture conflict");
        if (parts.size()==1 && !d.meta.count("split.no") && !d.meta.count("split.count") &&
            !d.meta.count("split.tensors.count")) return;
        auto field=[&](const std::string& key) {
            const auto it=d.meta.find(key);
            check(it!=d.meta.end(), "missing " + key);
            return u64(it->second);
        };
        check(field("split.count")==parts.size(), "wrong split.count");
        check(field("split.no")==i, "wrong split.no");
        auto n=field("split.tensors.count");
        if (!i) expected=n;
        check(n==expected && n>0 && n<=(1u<<24), "wrong split.tensors.count");
        for (const auto& [name,t] : d.tensors)
            check(names.insert(name).second, "duplicate tensor across shards " + name);
    }
    check(names.size()==expected, "missing or extra split tensors");
}

constexpr int N = 6656, L = 52, D = 128, H = 32, KH = 2, QW = H*D, KW = KH*D, FF = 19968, VOC = 202048;
inline void validate_muse(const Directory& d) {
    check(d.arch == "muse-glimmer" && d.tensors.size() == 3+14*L, "expected Dense 30B Muse-Glimmer");
    validate_parts({d});
    auto param = [&](std::string name, double expected) {
        auto it = d.meta.find("muse-glimmer."+name);
        check(it != d.meta.end() && it->second == expected, "unsupported Muse parameter " + name);
    };
    param("block_count",L); param("embedding_length",N); param("feed_forward_length",FF);
    param("attention.head_count",H); param("attention.head_count_kv",KH);
    param("attention.key_length",D); param("attention.value_length",D);
    param("attention.sliding_window",2048);
    param("rope.freq_base",500000);
    param("final_logit_softcapping",20);
    param("attention.layer_norm_rms_epsilon",1e-5f);
    param("logit_scale",0.1961161345243454f);
    check(d.sliding.size() == L, "missing Muse SWA pattern");
    auto shape = [&](const std::string& name, u64 c, u64 r=1) {
        const auto& t = d.tensor(name);
        // Exporters may explicitly store trailing singleton dimensions.
        check(t.cols()==c && t.dims[1]==r && t.dims[2]==1 && t.dims[3]==1,
              "bad shape " + name);
        // The dense Muse graph only admits this subset even if a directory
        // is readable by the general audit.
        const auto id=t.kind.id;
        const bool matrix=id==12 || id==13 || id==14 || id==21 || id==23;
        check(r==1 ? id==0 : matrix, "unexpected weight encoding " + name);
    };
    shape("token_embd.weight",N,VOC);
    shape("output_norm.weight",N);
    shape("output.weight",N,VOC);
    for (int l=0;l<L;++l) {
        check(bool(d.sliding[l]) == ((l%4)!=3), "unexpected sliding-window layer " + std::to_string(l));
        const auto b="blk."+std::to_string(l)+".";
        for (auto suffix : {"attn_norm","ffn_norm","post_attention_norm","post_ffw_norm"}) shape(b+suffix+".weight",N);
        for (auto suffix : {"attn_q_norm","attn_k_norm"}) shape(b+suffix+".weight",D);
        for (auto suffix : {"attn_q","attn_gate"}) shape(b+suffix+".weight",N,QW);
        for (auto suffix : {"attn_k","attn_v"}) shape(b+suffix+".weight",N,KW);
        shape(b+"attn_output.weight",QW,N);
        for (auto suffix : {"ffn_gate","ffn_up"}) shape(b+suffix+".weight",N,FF);
        shape(b+"ffn_down.weight",FF,N);
    }
}
} // namespace muse_audit
