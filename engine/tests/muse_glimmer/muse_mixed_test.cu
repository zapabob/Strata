// Compare all new mixed-quantization paths against the prefill reference,
// and chronological tiled attention against the production scalar CUDA kernel.
#include "muse_attention.cuh"
#include "muse_q4_rows85.cuh"
#include "muse_q6_batch.cuh"
#include "strata/kernels/iq_kernels.hpp"
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <random>
#include <stdexcept>
#include <vector>

namespace {
using namespace strata::muse_glimmer;
void check(cudaError_t e) {
    if (e!=cudaSuccess) throw std::runtime_error(cudaGetErrorString(e));
}

template<class T> struct Buf {
    T* p=nullptr;
    explicit Buf(size_t n) { check(cudaMalloc(&p,n*sizeof(T))); }
    explicit Buf(const std::vector<T>& h):Buf(h.size()) { check(cudaMemcpy(p,h.data(),h.size()*sizeof(T),cudaMemcpyHostToDevice)); }
    Buf(const Buf&)=delete;
    Buf& operator=(const Buf&)=delete;
    ~Buf() { cudaFree(p); }
};
std::mt19937 rng(172802);
std::vector<float> random_data(size_t n) {
    std::vector<float> a(n);
    for (float& v:a) v=float(int(rng()%16385)-8192)/4096.f;
    return a;
}
std::vector<float> equal(float* ref,float* result,size_t n) {
    check(cudaGetLastError());
    std::vector<float> a(n),b(n);
    check(cudaMemcpy(a.data(),ref,n*4,cudaMemcpyDeviceToHost));
    check(cudaMemcpy(b.data(),result,n*4,cudaMemcpyDeviceToHost));
    for(size_t i=0;i<n;++i) if(!std::isfinite(a[i])||std::memcmp(&a[i],&b[i],4)) {
        std::fprintf(stderr,"first mismatch %zu/%zu ref=%.10g result=%.10g\n",i,n,a[i],b[i]);
        throw std::runtime_error("FP32 bits");
    }
    return a;
}
void matmul(int sm,int type,int k,int m,int rows) {
    const int dim=type==12?144:type==13?176:210;
    std::vector<uint8_t> host(size_t(m)*k/256*dim);
    for(auto& b:host) b=uint8_t(rng());
    for(size_t i=0;i<host.size();i+=dim) {
        __half h[2]={__float2half(float(rng()%1024)/16384.f),__float2half(float(rng()%1024)/8192.f)};
        if(type==14) std::memcpy(&host[i+208],h,2);
        else std::memcpy(&host[i],h,4);
    }
    Buf<uint8_t> w(host), xq(size_t(k/32)*36*rows);
    Buf<float> x(random_data(k*rows)), y(size_t(m)*rows), z(size_t(m)*rows);
    strata::kernels::quantize_q8_1_rows(x.p,rows,k,xq.p,nullptr);
    const auto run=[&](int mode){
        if(type==14) {
            if(!mode) k_muse_q6k<1><<<dim3(m,rows),256,256*4>>>(w.p,x.p,y.p,k);
            else k_muse_q6k<8><<<dim3(m,rows/8),256,8*256*4>>>(w.p,x.p,z.p,k);
        } else if(!mode) {
            for(int i=0;i<rows;i+=8) strata::kernels::iq_mmvq(type,w.p,xq.p+size_t(i)*k/32*36,y.p+size_t(i)*m,k,m,8,nullptr);
        } else {
            auto launch=type==13?(mode==1?&q4_batch::tensor8_rows85<true,true>:&q4_batch::tensor8_rows85<false,true>):
                                 (mode==1?&q4_batch::tensor8_rows85<true>:&q4_batch::tensor8_rows85<false>);
            if(!launch(w.p,xq.p,z.p,k,m,sm,nullptr,nullptr,nullptr,rows/8))
                throw std::runtime_error("shape rejected");
        }
    };
    std::printf("sm%d type=%d columns=%d outputs=%d tokens=%d ",sm,type,k,m,rows);
    run(0);
    const int count=type==14?2:3;
    for(int mode=1;mode<count;++mode) {
        run(mode);
        equal(y.p,z.p,size_t(rows)*m);
    }
    if (type==13 && q4_batch::tensor8_rows85<true,true>(w.p,xq.p,z.p,k,8,sm,nullptr))
        throw std::runtime_error("must not pass invalid Q5_K to Q4_K fallback");
    std::printf("bits_equal=%d",rows*m);
    if(k>=6656) {
        cudaEvent_t a,b;
        check(cudaEventCreate(&a));
        check(cudaEventCreate(&b));
        std::vector<float> samples[3];
        for(int r=-1;r<5;++r) for(int it=0;it<count;++it) {
            const int mode=(r+1+it)%count;
            check(cudaEventRecord(a));
            for(int i=0;i<5;++i) run(mode);
            check(cudaEventRecord(b));
            check(cudaEventSynchronize(b));
            float ms=0;
            check(cudaEventElapsedTime(&ms,a,b));
            if(r>=0) samples[mode].push_back(ms*200);
        }
        for(int i=0;i<count;++i) {
            auto& s=samples[i];
            std::sort(s.begin(),s.end());
            std::printf(" method%d_us=%.3f",i,s[2]);
        }
        check(cudaEventDestroy(a)); check(cudaEventDestroy(b));
    }
    std::puts("");
}

void attention(int sm,int pos,int rows,int tile) {
    constexpr int h=32,k=2,d=128,stride=2*k*d;
    const int n=rows*h*d;
    const auto kv=random_data(size_t(pos+rows)*stride), query=random_data(n), gate=random_data(n);
    Buf<float> c(kv),q(query),g(gate),ref(n),o(n),scores(size_t(rows)*h*muse_attn_stride);
    Buf<float2> state(rows*h);
    k_attention<<<dim3(h,rows),32>>>(q.p,c.p,ref.p,h,k,d,pos,0,k*d,nullptr,g.p,0);
    int start=0;
    while(true) {
        const bool last=pos+rows-start<=tile;
        const int count=last ? pos+rows-start : std::min(tile,pos-start);
        if(count<=0) throw std::runtime_error("empty tile");
        const float* ptr=c.p+size_t(start)*stride;
        const MuseAttentionSpan span{nullptr,nullptr,count-rows,0,k,last?0:count};
        muse_attention_scores<<<dim3((count+7)/8,h,rows),256>>>(q.p,ptr,scores.p,span,d);
        muse_attention_segment<<<dim3(h,rows),128>>>(scores.p,ptr,g.p,o.p,span,state.p,start==0,last);
        if(last) break;
        start+=count;
    }
    auto actual=equal(ref.p,o.p,n);
    // Independent FP64 dense softmax for the last causal row, both KV groups.
    double worst=0;
    for(int head:{0,15,16,31}) {
        const int idx=((rows-1)*h+head)*d,group=head/(h/k);
        std::vector<double> sc(pos+rows);
        for(int p=0;p<pos+rows;++p) {
            for(int j=0;j<d;++j) sc[p]+=double(query[idx+j])*kv[size_t(p)*stride+group*d+j];
            sc[p]/=std::sqrt(double(d));
        }
        const double peak=*std::max_element(sc.begin(),sc.end());
        double sum=0,acc[d]{};
        for(int p=0;p<pos+rows;++p) {
            const double wt=std::exp(sc[p]-peak);
            sum+=wt;
            for(int j=0;j<d;++j) acc[j]+=wt*kv[size_t(p)*stride+(k+group)*d+j];
        }
        for(int j=0;j<d;++j) worst=std::max(worst,std::abs(actual[idx+j]-
            acc[j]/sum/(1.+std::exp(-double(gate[idx+j])))));
    }
    std::printf("sm%d position=%d rows=%d tile=%d bits_equal=%d last_4_heads_fp64_max=%.10g\n",
        sm,pos,rows,tile,n,worst);
    if(worst>1.e-5) throw std::runtime_error("FP64 tolerance");
}
}

int main(int argc,char** argv) try {
    if(argc<2) return 2;
    const int dev=std::atoi(argv[1]);
    check(cudaSetDevice(dev));
    cudaDeviceProp prop{};
    check(cudaGetDeviceProperties(&prop,dev));
    const int sm=10*prop.major+prop.minor;
    if(sm!=86 && sm!=120) return 77;
    for(int type:{12,13,14}) {
        matmul(sm,type,256,16,8);
        matmul(sm,type,768,64,32);
        if(argc==2) {
            matmul(sm,type,6656,4096,8);
            matmul(sm,type,6656,4096,32);
            matmul(sm,type,19968,256,64);
        }
    }
    attention(sm,0,1,1);
    attention(sm,255,8,256);
    attention(sm,257,1,128);
    if(argc==2) {
        attention(sm,2040,32,2048);
        attention(sm,2560,32,256);
        attention(sm,4095,1,2048);
        attention(sm,8191,8,2048);
    }
    check(cudaDeviceSynchronize());
    std::puts("PASS");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"FAIL %s\n",e.what());
    return 1;
}
