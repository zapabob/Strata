#pragma once
// Companion to the unmodified Q4D4 v2 wire prefix. A bounded causal source
// suffix is re-tokenized with the vocabulary and merge ranks of the target.
#include "d4q4_bridge.hpp"
#include <array>
#include <cstring>
#include <fstream>
#include <limits>
#include <unordered_map>
#include <vector>

namespace strata::d4q4 {
class RankedMap {
    struct Span { uint32_t lo,hi,flag; };
    struct Merge { uint32_t rank,symbol; };
    struct Point { uint32_t cp,flag; size_t offset; };
    enum : unsigned { Letter=1, Mark=2, Number=4, PunctSymbol=8, Space=16 };
    std::array<uint32_t,256> bytes_{};
    std::vector<int32_t> compressed_;
    std::vector<Span> categories_;
    std::unordered_map<uint64_t,Merge> ranks_;
    static uint64_t pair(uint32_t left,uint32_t right) {
        return (uint64_t(left)<<32)|right;
    }

    uint32_t category(uint32_t cp) const {
        auto it=std::lower_bound(categories_.begin(),categories_.end(),cp,
                                [](const Span& r,uint32_t c){return r.hi<c;});
        return it!=categories_.end() && it->lo<=cp ? it->flag : 0;
    }

    static bool cjk(uint32_t cp) {
        return (cp>=0x4e00 && cp<=0x9fa5) || (cp>=0x3040 && cp<=0x30ff);
    }
    static bool newline(uint32_t c) { return c==10 || c==13; }
    static bool latin(uint32_t c) { return (c>='A' && c<='Z') || (c>='a' && c<='z'); }
    // The final pass operates independently inside each non-numeric, non-CJK
    // span of the pack's three-pass DeepSeek3 pretokenizer.
    static size_t match(const std::vector<Point>& p,size_t i,size_t last) {
        size_t k=i;
        if (p[i].cp>=33 && p[i].cp<=126 && !latin(p[i].cp) && !(p[i].flag&Number) &&
            i+1<last && latin(p[i+1].cp)) {
            ++k;
            while (k<last && latin(p[k].cp)) ++k;
            return k;
        }
        if (!newline(p[i].cp) && !(p[i].flag&(Letter|PunctSymbol)) &&
            i+1<last && (p[i+1].flag&(Letter|Mark))) ++k;
        if (p[k].flag&(Letter|Mark)) {
            while (k<last && (p[k].flag&(Letter|Mark))) ++k;
            return k;
        }
        if (p[i].cp==' ' && i+1<last && (p[i+1].flag&PunctSymbol)) ++k;
        if (p[k].flag&PunctSymbol) {
            while (k<last && (p[k].flag&PunctSymbol)) ++k;
            while (k<last && newline(p[k].cp)) ++k;
            return k;
        }
        if (p[i].flag&Space) {
            size_t split=0;
            while (k<last && (p[k].flag&Space)) {
                if (newline(p[k].cp)) split=k+1;
                ++k;
            }
            if (split) return split;
            return k<last && k>i+1 ? k-1 : k;
        }
        return i;
    }

    void piece(std::string_view s,std::vector<int32_t>& ids) const {
        std::vector<uint32_t> q;
        q.reserve(s.size());
        for (unsigned char ch:s) q.push_back(bytes_[ch]);
        // At most eight source tokens. Reconsider both neighboring pairs
        // after a merge, with the first occurrence winning a rank tie.
        while (q.size()>1) {
            Merge best{UINT32_MAX,0};
            size_t at=0;
            for (size_t j=1;j<q.size();++j) {
                const auto it=ranks_.find(pair(q[j-1],q[j]));
                if (it!=ranks_.end() && it->second.rank<best.rank) {
                    best=it->second; at=j;
                }
            }
            if (!at) break;
            q[at-1]=best.symbol;
            q.erase(q.begin()+at);
        }
        for (const auto id:q) ids.push_back(compressed_[id]);
    }

    bool tokenize(std::string_view s,std::vector<int32_t>& ids) const {
        if (!ready() || s.empty() || s.size()>4096 || !complete_utf8(s)) return false;
        std::vector<Point> p;
        for (size_t i=0;i<s.size();) {
            const auto pos=i;
            uint32_t c=static_cast<uint8_t>(s[i++]);
            if (c>=128) {
                unsigned n=c<224 ? 1 : c<240 ? 2 : 3;
                c&=0x7fU>>(n+1);
                while (n--) c=(c<<6)|(static_cast<uint8_t>(s[i++])&63);
            }
            p.push_back({c,category(c),pos});
        }
        const auto len=p.size();
        p.push_back({0,0,s.size()});
        auto emit=[&](size_t a,size_t b){
            piece(s.substr(p[a].offset,p[b].offset-p[a].offset),ids);
        };
        for (size_t i=0;i<len;) {
            const size_t begin=i;
            if (p[i].flag&Number) {
                do {++i;} while (i<len && (p[i].flag&Number) && i-begin<3);
                emit(begin,i);
            } else if (cjk(p[i].cp)) {
                do {++i;} while (i<len && cjk(p[i].cp));
                emit(begin,i);
            } else {
                size_t end=i+1;
                while (end<len && !(p[end].flag&Number) && !cjk(p[end].cp)) ++end;
                size_t pending=i;
                while (i<end) {
                    const size_t b=match(p,i,end);
                    if (b==i) { ++i; continue; }
                    if (i>pending) emit(pending,i);
                    emit(i,b);
                    pending=i=b;
                }
                if (pending<i) emit(pending,i);
            }
        }
        return !ids.empty();
    }

    bool parse(const uint8_t* data,size_t n) {
        if (n<20 || std::memcmp(data,"DSBPE001",8)) return false;
        size_t pos=8;
        auto word=[&](){
            uint32_t v;
            std::memcpy(&v,data+pos,sizeof v);
            pos+=4;
            return v;
        };
        const auto vocab=word(), merges=word(), ranges=word();
        if (vocab!=129280 || !merges || merges>2*vocab || !ranges || ranges>16384 ||
            n!=20u+1024u+4u*vocab+12u*merges+12u*ranges) return false;
        for (auto& id:bytes_) {
            id=word();
            if (id>=vocab) return false;
        }
        compressed_.resize(vocab);
        for (auto& c:compressed_) {
            const auto id=word();
            if (id>=vocab) return false;
            c=static_cast<int32_t>(id);
        }
        ranks_.reserve(merges);
        for (uint32_t i=0;i<merges;++i) {
            const auto l=word(),r=word(),id=word();
            if (l>=vocab || r>=vocab || id>=vocab ||
                !ranks_.emplace(pair(l,r),Merge{i,id}).second) return false;
        }
        categories_.reserve(ranges);
        for (uint32_t i=0;i<ranges;++i) {
            const Span entry{word(),word(),word()};
            if (entry.lo>entry.hi || entry.hi>0x10ffff ||
                !entry.flag || entry.flag>16 || (entry.flag&(entry.flag-1)) ||
                (i && categories_.back().hi>=entry.lo)) return false;
            categories_.push_back(entry);
        }
        return pos==n;
    }
public:
    bool ready() const { return !categories_.empty(); }
    // Inspect lengths before invoking the v2 loader. Host-only data, bounded
    // even if an incorrect adapter is selected from a file chooser.
    static constexpr size_t max_bytes=64u<<20;
    bool load(const uint8_t* buf,size_t len,uint32_t vocab,d4q4_map_t& m,bool required) {
        if (!buf || len<36 || len>max_bytes || !vocab || vocab>1000000) return false;
        uint32_t h[9]{};
        std::memcpy(h,buf,36);
        if (std::memcmp(buf,"Q4D4",4) || h[1]!=2 || h[2]!=vocab || h[3]!=129280 ||
            h[4]!=2 || h[5]!=4 || h[6]!=8 || h[7]!=256 || h[8]!=2) return false;
        size_t pos=36+(8+48+48)*8+size_t(vocab)*24;
        for (const size_t unit : {size_t(1),size_t(12),size_t(8)}) {
            if (pos>len || len-pos<4) return false;
            uint32_t count{};
            std::memcpy(&count,buf+pos,4);
            pos+=4;
            if (!count || count>(len-pos)/unit) return false;
            pos+=unit*count;
        }
        RankedMap candidate;
        if (pos<len && !candidate.parse(buf+pos,len-pos)) return false;
        if (required && !candidate.ready()) return false;
        if (d4q4_map_load_mem(buf,pos,&m)!=0) return false;
        if (!compatible_1214(m,vocab)) { d4q4_map_free(&m); return false; }
        *this=std::move(candidate);
        return true;
    }
    bool load(const char* path,uint32_t vocab,d4q4_map_t& m,bool required) {
        std::ifstream f(path,std::ios::binary|std::ios::ate);
        if (!f || f.tellg()<=0 || uint64_t(f.tellg())>max_bytes) return false;
        std::vector<uint8_t> data(static_cast<size_t>(f.tellg()));
        return f.seekg(0) && f.read(reinterpret_cast<char*>(data.data()),data.size()) &&
               load(data.data(),data.size(),vocab,m,required);
    }
    template<class Id>
    bool lookup(const d4q4_map_t& map,const Id* src,size_t n,d4q4_dse1_lookup_t& result) const {
        if (!ready()) return last_lookup(map,src,n,result);
        result={};
        if (!src || !n) return false;
        std::string bytes;
        for (size_t i=n>8?n-8:0;i<n;++i) {
            const uint64_t id=static_cast<uint64_t>(src[i]);
            if (id>=map.qwen4_vocab_size) return false;
            const auto& e=map.qwen4_entries[id];
            if (e.flags&D4Q4_FLAG_IS_SPECIAL) { bytes.clear(); continue; }
            if (!e.utf8_len || bytes.size()+e.utf8_len>4096 ||
                uint64_t(e.utf8_offset)+e.utf8_len>map.utf8_blob_len) return false;
            bytes.append(reinterpret_cast<const char*>(map.utf8_blob+e.utf8_offset),e.utf8_len);
        }
        std::vector<int32_t> ids;
        if (!tokenize(bytes,ids)) return false;
        d4q4_hash_dse1_at(&map,ids.data(),ids.size(),ids.size()-1,&result);
        return result.cols==24 && result.nl==2 && result.ctok>=0;
    }
};
} // namespace strata::d4q4
