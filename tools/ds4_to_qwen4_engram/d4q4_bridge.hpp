#pragma once
#include "d4q4_qwen4_ngram.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace strata::d4q4 {
// Only a map for the actual source vocabulary and the 1214 layout may
// address its fixed-size pair of Q8 tables. The source IDs are not DSE1 IDs.
inline bool compatible_1214(const d4q4_map_t& m, uint32_t vocab) {
    if (!vocab || m.qwen4_vocab_size!=vocab || m.ds4_vocab_size!=129280 ||
        m.ngram!=4 || m.heads!=8 || m.hd!=256 || m.nl!=2 || m.cols!=24 || m.pad!=2 ||
        !m.multipliers || !m.primes || !m.offsets || !m.prime_recips || !m.qwen4_entries ||
        !m.utf8_blob || !m.trie_nodes || !m.trie_node_count || !m.trie_edges) return false;
    for (unsigned l=0; l<2; ++l) {
        const int64_t limit=l ? 384016682 : 384006168;
        int64_t next=0;
        for (unsigned col=0; col<24; ++col) {
            const auto i=l*24+col;
            if (m.offsets[i]!=next || m.primes[i]<=0 || m.primes[i]>limit-next) return false;
            next+=m.primes[i];
        }
        if (next!=limit) return false;
    }
    return true;
}

inline bool complete_utf8(std::string_view s) {
    const auto* b=reinterpret_cast<const unsigned char*>(s.data());
    for (size_t i=0;i<s.size();) {
        const unsigned c=b[i++];
        if (c<128) continue;
        if (c<194 || c>244) return false;
        const unsigned n=c<224 ? 1 : c<240 ? 2 : 3;
        if (s.size()-i<n || (c==224 && b[i]<160) || (c==237 && b[i]>=160) ||
            (c==240 && b[i]<144) || (c==244 && b[i]>=144)) return false;
        for (unsigned j=0;j<n;++j) if ((b[i++]&192)!=128) return false;
    }
    return true;
}

// Bound work to the last eight committed IDs. Reset at special tokens,
// reject an incomplete character and never reuse an earlier step's output.
template<typename Id>
bool last_lookup(const d4q4_map_t& m, const Id* ids, size_t n, d4q4_dse1_lookup_t& result) {
    result={};
    if (!ids || !n) return false;
    const size_t begin=n>8 ? n-8 : 0;
    d4q4_stream_t st{};
    d4q4_stream_init(&st,&m);
    d4q4_step_out_t step{};
    std::string text;
    for (size_t i=begin;i<n;++i) {
        const auto tid=static_cast<uint64_t>(ids[i]);
        if (tid>=m.qwen4_vocab_size) return false;
        const auto& e=m.qwen4_entries[tid];
        if (e.flags&D4Q4_FLAG_IS_SPECIAL) {
            d4q4_stream_init(&st,&m);
            text.clear();
            continue;
        }
        if (!e.utf8_len || e.utf8_len>D4Q4_MAX_WINDOW ||
            uint64_t(e.utf8_offset)+e.utf8_len>m.utf8_blob_len) return false;
        text.append(reinterpret_cast<const char*>(m.utf8_blob+e.utf8_offset),e.utf8_len);
        d4q4_stream_push(&st,static_cast<int32_t>(tid),&step);
    }
    if (!st.hist_len || !complete_utf8(text)) return false;
    // The streamed per-call lookup array stores at most eight emissions.
    // The tail of actual history also works after a boundary resegmentation.
    d4q4_hash_dse1_at(&m,st.ctok_hist,st.hist_len,st.hist_len-1,&result);
    return result.cols==24 && result.nl==2 && result.ctok>=0;
}
} // namespace strata::d4q4
