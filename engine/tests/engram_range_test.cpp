#undef NDEBUG
#include <cassert>
#include <fstream>
#include <iostream>
#include "strata/engram_hf_q8.hpp"
#include "../../tools/ds4_to_qwen4_engram/d4q4_nvme_cache.hpp"
#include "../../tools/ds4_to_qwen4_engram/d4q4_rank.hpp"
using namespace strata::engram_hf;

int main(int argc,char** argv) {
    assert(valid(start,272) && valid(second,272) && valid(bytes-272,272));
    assert(!valid(0,272) && !valid(start+1,272) && !valid(start,0) && !valid(bytes,272));
    assert(!valid(second-272,544) && !valid(bytes-272,544) && !valid(start,65*272));
    assert(!valid(UINT64_MAX,272) && !valid(start,UINT64_MAX));
    assert(exact_range(206,L"bytes 192-463/208902215392",start,272));
    assert(!exact_range(200,L"bytes 192-463/208902215392",start,272));
    assert(!exact_range(206,L"bytes 192-464/208902215392",start,272));
    assert(!exact_range(206,L"bytes 192-463/208902215391",start,272));
#ifdef _WIN32
    std::wstring h,p;
    assert(detail::redirect_target(L"https://cas-bridge.xethub.hf.co/a?b",h,p));
    assert(!detail::redirect_target(L"http://huggingface.co/a",h,p));
    assert(!detail::redirect_target(L"https://hf.co.example.org/a",h,p));
    assert(!detail::redirect_target(L"https://example.org@a.hf.co/a",h,p));
    assert(!detail::redirect_target(L"https://127.0.0.1/a",h,p));
    assert(!detail::redirect_target(L"https://test.hf.co/a\r\nb",h,p));
#endif
    auto& r=reader();
    unsigned char out[272]{};
    assert(!r.read(0,sizeof out,out) && r.transfers()==0);
    std::cout<<"PASS range alignment, layer bounds, overflow, status, endpoints, offline default\n";
    if (argc==1) return 0;
    if ((argc!=3 && argc!=4) || std::string(argv[1])!="--online") return 2;
    if (!r.open()) {
        std::cerr<<"header unavailable or wrong, requests="<<r.transfers()<<" errors="<<r.failures()<<'\n';
        return 1;
    }
    for (const auto pos : {start,second,bytes-row_bytes}) {
        if (!r.read(pos,sizeof out,out)) return 1;
        unsigned char expected[272]{};
        std::ifstream in(std::string(argv[2])+"/engram-row-"+std::to_string(pos)+".bin",std::ios::binary);
        assert(in.read(reinterpret_cast<char*>(expected),sizeof expected));
        assert(!std::memcmp(out,expected,sizeof out));
    }
    assert(r.received()==start+3*272 && !r.failures());
    strata::d4q4::NvmeQ8RowCache l1,l14;
    assert(l1.init(source,start,512) && l14.init(source,second,512));
    float a[256],b[256];
    assert(l1.fetch_row(0,a));
    auto calls=r.transfers();
    assert(l1.fetch_row(0,b) && !std::memcmp(a,b,sizeof a) && calls==r.transfers());
    assert(!l1.fetch_row(rows[0],b) && !l14.fetch_row(-1,b) && calls==r.transfers());
    std::cout<<"PASS bounded cache hit, no cross-layer access\n";
    if (argc==4) {
        strata::d4q4::RankedMap rank;
        d4q4_map_t m{};
        assert(rank.load(argv[3],202048,m,true));
        // Public synthetic test inputs only. Do not replay a user's prompt here.
        const int ids[]={1024,8134};
        d4q4_dse1_lookup_t out{};
        assert(rank.lookup(m,ids,2,out));
        float x[2][6144]{},y[2][6144]{};
        auto n=r.received();
        assert(l1.fetch_token(out.row_ids[0],x[0]) && l14.fetch_token(out.row_ids[1],x[1]));
        calls=r.transfers();
        assert(l1.fetch_token(out.row_ids[0],y[0]) && l14.fetch_token(out.row_ids[1],y[1]));
        assert(!std::memcmp(x,y,sizeof x) && calls==r.transfers());
        for (auto& layer:x) for (auto v:layer) assert(std::isfinite(v));
        assert(r.received()-n==48*row_bytes && !r.failures());
        d4q4_map_free(&m);
        std::cout<<"PASS 48 HF rows with real Muse Q4D4, cold_payload="<<r.received()-n<<" warm_payload=0\n";
    }
    std::cout<<"PASS three independent byte comparisons, body_bytes="<<r.received()<<" requests="<<r.transfers()<<'\n';
}
