// GPU contract tests. Build with the same CUDA toolkit as strata-universal.
#include "strata/spec/julietta_draft.hpp"
#include <cuda_fp16.h>
#include <cuda_runtime.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <vector>

namespace strata::universal {
namespace {
void ck(cudaError_t err, const char* label) {
    if (err!=cudaSuccess) throw std::runtime_error(std::string(label)+": "+cudaGetErrorString(err));
}
constexpr int max_batch = 5;
#include "../src/universal_gguf/gpu_greedy.cuh"
#include "../src/universal_gguf/draft_pipeline.cuh"
#include "../src/universal_gguf/julietta_open.cuh"
#include "../src/universal_gguf/log_page_budget.hpp"

void require(bool ok, const char* msg) {
    if (!ok) throw std::runtime_error(msg);
}

template <typename T> struct Allocation {
    T* p = nullptr;
    explicit Allocation(size_t n) { ck(cudaMalloc(&p,n*sizeof(T)),"alloc"); }
    ~Allocation() { if (cudaFree(p)!=cudaSuccess) std::abort(); }
    Allocation(const Allocation&)=delete;
    Allocation& operator=(const Allocation&)=delete;
};

void prefixes() {
    Allocation<int> src(11), dst(8);
    for (int n=1; n<=5; ++n) {
        for (int wrong=0; wrong<=n; ++wrong) {
            for (int eos=0; eos<=n; ++eos) {
                int plan[11]{}, out[8]{};
                for (int i=0; i<n; ++i) {
                    plan[2*i]=i+1;
                    plan[2*i+1]=(i==wrong ? 99 : i+1);
                }
                ck(cudaMemcpy(src.p,plan,sizeof(plan),cudaMemcpyHostToDevice),"plan");
                commit_prefix<<<1,1>>>(src.p,n,eos+1,dst.p);
                ck(cudaMemcpy(out,dst.p,sizeof(out),cudaMemcpyDeviceToHost),"prefix");
                const int count=std::min({n,wrong+1,eos+1});
                require(out[0]==count,"wrong committed length");
                require(out[1]==std::min({n-1,wrong,count}),"wrong match count");
                require(out[2]==int(n==5 && wrong==5 && eos==5),"stale bonus");
                for (int i=0; i<5; ++i)
                    require(out[3+i]==(i<count ? i+1 : 0),"unverified ID escaped");
            }
        }
    }
}

__global__ void test_open_contract(int* result) {
    __shared__ int history[recent_ids], scratch[draft_threads];
    int t=threadIdx.x;
    for (int i=t; i<recent_ids; i+=draft_threads) history[i]=-9;
    __syncthreads();
    for (int i=t; i<recent_ids; i+=draft_threads)
        history[(i+29)%recent_ids]=(i+29)%7;
    __syncthreads();
    DraftContext wrap{history,285,1,{285%7}};
    const int repeated=copy_proposal(wrap,4,scratch);
    DraftContext reset{history,0,1,{285%7}};
    const int fresh=copy_proposal(reset,2,scratch);
    DraftContext self{history,0,5,{7,7,7,7,7}};
    const int adjacent=copy_proposal(self,4,scratch);
    if (t) return;
    int error=int(repeated!=286%7 || fresh!=-1 || adjacent!=7);
    for (int keep=1; keep<=5; ++keep) {
        int plan[plan_words]{}, verified[verified_words]{};
        for (int j=0; j<keep; ++j) plan[2*j+1]=verified[3+j]=100+j;
        for (int branch=0; branch<branch_width; ++branch) {
            const int at=(keep-1)*branch_width+branch;
            plan[chain_size+at]=verified[2+keep]=400+branch;
            error+=matching_branch(plan,verified,keep)!=at;
            if (keep>1) {
                ++verified[3];
                error+=matching_branch(plan,verified,keep)!=-1;
                --verified[3];
            }
        }
        verified[2+keep]=-1;
        error+=matching_branch(plan,verified,keep)!=-1;
    }
    *result=error;
}

void conditional_contract() {
    Allocation<int> data(1);
    test_open_contract<<<1,draft_threads>>>(data.p);
    int failures=-1;
    ck(cudaMemcpy(&failures,data.p,sizeof(int),cudaMemcpyDeviceToHost),"branch contract");
    require(failures==0,"bad prompt copy or conditional branch");
    // Simulate ring reuse through power-of-two boundaries and long contexts.
    for (int c : {1,2,4,8,16,32,64}) {
        size_t last=0;
        for (size_t p=1;p<=131072;++p) {
            const size_t now=log_page_budget(p,c);
            require(now>=1 && now<=p && now>=last && now<=last+1,"log budget continuity");
            require(now<=size_t(std::ceil(c*std::log2(1.+double(p)))),"log bound");
            last=now;
        }
    }
}

void argmax_and_epoch() {
    Allocation<float> scores(513);
    Allocation<int> plan(2);
    float logits[513]{};
    logits[1]=logits[256]=logits[512]=4.f;
    for (int hint : {-1,1,256,512,5}) {
        int ids[2]={-1,hint};
        ck(cudaMemcpy(scores.p,logits,sizeof(logits),cudaMemcpyHostToDevice),"scores");
        ck(cudaMemcpy(plan.p,ids,sizeof(ids),cudaMemcpyHostToDevice),"hint");
        verify_greedy<<<1,256>>>(scores.p,513,hint>=0,plan.p);
        ck(cudaMemcpy(ids,plan.p,sizeof(ids),cudaMemcpyDeviceToHost),"winner");
        require(ids[0]==1,"tie order");
    }
    {
        constexpr int total=49153;
        Allocation<float> input(5*total),scratch(5*target_parts*2);
        Allocation<int> outputs(10);
        std::vector<float> x(5*total,-100.f);
        x[total-1]=x[657]=x[32768]=7.f;
        x[total+128]=-0.f; x[total+129]=0.f;
        x[2*total+4]=NAN;
        x[3*total+2]=INFINITY;
        x[4*total+total-1]=-0.005f;
        ck(cudaMemcpy(input.p,x.data(),x.size()*sizeof(float),cudaMemcpyHostToDevice),"argmax data");
        ck(cudaMemset(outputs.p,0x5a,10*sizeof(int)),"odd slots");
        parallel_top1(input.p,total,5,scratch.p,outputs.p,nullptr);
        int v[10];
        ck(cudaMemcpy(v,outputs.p,sizeof(v),cudaMemcpyDeviceToHost),"argmax IDs");
        const int truth[]={657,128,-1,-1,total-1};
        for(int i=0;i<5;++i)
            require(v[2*i]==truth[i] && v[2*i+1]==0x5a5a5a5a,"tiled target argmax");
    }
    DraftPipeline p;
    p.init();
    p.expected_generation=p.generation;
    p.expected_id=7;
    p.expected_pos=64;
    require(p.can_reuse(64,7) && !p.can_reuse(63,7) && !p.can_reuse(64,8),"wrong seed key");
    p.invalidate();
    p.expected_pos=64;
    require(!p.can_reuse(64,7),"reused stale generation");
}
} // namespace
} // namespace strata::universal

int main(int argc, char** argv) {
    using namespace strata::universal;
    try {
        if (argc!=2) throw std::invalid_argument("expected device");
        ck(cudaSetDevice(std::stoi(argv[1])),"device");
        prefixes();
        argmax_and_epoch();
        conditional_contract();
        std::printf("GPU %s PASS 90 prefix/EOS cases, 5 ties, 5 tiled top1 cases, position/ID/generation guards, ring/branch controls, 917504 log budgets\n",argv[1]);
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr,"%s\n",e.what());
        return 1;
    }
}
