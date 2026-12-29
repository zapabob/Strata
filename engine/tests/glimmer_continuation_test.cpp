// Pure CPU regression for the real Glimmer suffix state and the shared Muse lookup.
#undef NDEBUG
#include <cassert>
#include "glimmer_suffix_prefill.hpp"
#include "../src/muse_glimmer/muse_history.hpp"
#include <cstdio>
#include <random>

using namespace strata::glimmer;

static void equal_peek(const SuffixDrafter& a, const SuffixDrafter& b, int32_t anchor) {
    assert(a.history_size() == b.history_size());
    assert(a.sam_state_count() == b.sam_state_count());
    assert(a.cursor_pos() == b.cursor_pos());
    for (int width : {2, 4, 8, 16, 32, 64}) {
        const auto x = a.peek_result(anchor, width), y = b.peek_result(anchor, width);
        assert(x.draft_tokens == y.draft_tokens && x.width == y.width &&
               x.tentative_cursor == y.tentative_cursor && x.from_gen == y.from_gen &&
               x.from_cursor == y.from_cursor && x.matched_ctx_len == y.matched_ctx_len);
    }
}

int main() {
    std::mt19937 rng(5981);
    SuffixDrafter a, b;
    for (int n : {0, 4, 1023, 1024, 2047, 2048, 2049, 8192, 32768}) {
        std::vector<int32_t> ids;
        for (int i=0; i<n; ++i) ids.push_back(static_cast<int32_t>(rng()%103));
        a.set_max_tokens(2048);
        b.set_max_tokens(2048);
        for (bool enabled : {false,true}) {
            const int32_t first = n ? ids[n/3] : 2;
            a.reset(ids,first);
            SuffixPrefill p(b,ids,ids.size(),enabled);
            assert(p.started() == (enabled && n>=1024 && n<2048));
            p.finish(first);
            equal_peek(a,b,first);
            for (int i=1; i<=50; i++) {
                const int32_t tok = n ? ids[(n/3+i)%n] : i;
                a.commit(1,&tok);
                b.commit(1,&tok);
                equal_peek(a,b,tok);
            }
            { SuffixPrefill cancel(b,ids,ids.size(),enabled); }
            b.reset({5,6},7);
            assert(b.history_size()==3);
        }
    }
    SuffixDrafter lookup;
    lookup.reset({1,2,3,1,2},3);
    assert(!lookup.peek_muse(3,16,16,100).from_muse);
    lookup.reset({1,2,3,1,2,3,1,2},3);
    const auto base = lookup.peek_result(3,16);
    const auto pred = lookup.peek_muse(3,16,16,100);
    assert(pred.width==8 && pred.draft_tokens==std::vector<int32_t>({1,2,3,1,2,3,1}));
    assert(lookup.peek_muse(3,16,4,100).draft_len==3);
    assert(lookup.peek_muse(3,16,1,100).draft_len==0);
    assert(!lookup.peek_muse(2,8,16,100));
    assert(lookup.peek_result(3,16).draft_tokens==base.draft_tokens && lookup.history_size()==9);
    lookup.note_suffix_outcome(0);
    assert(!lookup.peek_muse(3,16,16,100));
    lookup.tick_dflash_round(); lookup.tick_dflash_round();
    assert(lookup.peek_muse(3,16,16,100));
    const int32_t correction = 95;
    lookup.commit(1,&correction);
    assert(!lookup.peek_muse(correction,8,16,100));
    lookup.reset({1,2,3,4,5,6,9,1,2},3);
    assert(!lookup.peek_muse(3,8,16,100).from_muse);
    lookup.reset({1,-1,3,1,-1,3,1,-1},3);
    assert(!lookup.peek_muse(3,8,16,100));
    lookup.reset({1,100,3,1,100,3,1,100},3);
    assert(!lookup.peek_muse(3,8,16,100));
    std::vector<int32_t> c{7,8,9,7,8,9};
    std::vector<int64_t> out(8);
    assert(strata::muse_glimmer::muse_history_proposal(c,out));
    assert(out==std::vector<int64_t>({9,7,8,9,7,8,9,7}));
    for(int i=0; i<8; ++i) {
        auto check=out;
        for(int j=0; j<7; ++j) check[j]=out[j+1];
        check[i]=101;
        assert(strata::muse_glimmer::muse_verified_prefix(out,check)==size_t(i+1));
    }
    std::puts("PASS suffix prefill equivalence, cancellation, capacity, stale anchor, period, cooldown, invalid ID, correction");
}
