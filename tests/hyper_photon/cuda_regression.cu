#ifdef _WIN32
#include <stdlib.h>
static inline int setenv(const char* k, const char* v, int) { return _putenv_s(k, v); }
#endif
// Actual production kernel tests. Generate cuda_production_generated.cuh with
// cuda_extract.py, then compile this file with nvcc (commands in cuda_README.md).
#include <cuda_runtime.h>
#include <algorithm>
#include <array>
#include <cassert>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>
#include "cuda_production_generated.cuh"
using namespace strata::kernels;

static void check(cudaError_t code,const char* where) {
    if(code!=cudaSuccess) throw std::runtime_error(std::string(where)+": "+cudaGetErrorString(code));
}
#define CUDA_OK(x) check((x),#x)
#define REQUIRE(x) do { if(!(x)) throw std::runtime_error(std::string("failed: ")+#x); } while(0)

template<class T> struct Device {
    T* p=nullptr;size_t n;
    explicit Device(size_t count):n(count){ CUDA_OK(cudaMalloc((void**)&p,n*sizeof(T))); }
    ~Device(){ if(p)cudaFree(p); }
    Device(const Device&)=delete;
    void put(const std::vector<T>& v){ REQUIRE(v.size()<=n);CUDA_OK(cudaMemcpy(p,v.data(),v.size()*sizeof(T),cudaMemcpyHostToDevice)); }
    std::vector<T> get(){ std::vector<T> v(n);CUDA_OK(cudaMemcpy(v.data(),p,n*sizeof(T),cudaMemcpyDeviceToHost));return v; }
};
static uint32_t bits(float x){ uint32_t b;std::memcpy(&b,&x,4);return b; }
static std::vector<int32_t> make_steps(const std::vector<int>& nbids,int width,int tail=3) {
    std::vector<int32_t> v(nbids.size()*kStepCount);
    for(size_t i=0;i<nbids.size();++i){
        v[i*kStepCount+kStepPos]=nbids[i]*4+tail-1;
        v[i*kStepCount+kStepNKv]=nbids[i]*4+tail;
        v[i*kStepCount+kStepNBid]=nbids[i];
        v[i*kStepCount+kStepWidth]=width;
    }
    return v;
}

__global__ void inspect_group(const float* c,const float* e,const float* r,
                              const float* q,int g,float* result){
    const int lane=threadIdx.x;
    const float4 cv=*reinterpret_cast<const float4*>(c+g*128+lane*4);
    const float4 ev=*reinterpret_cast<const float4*>(e+g*128+lane*4);
    float ub,lb;photon_joint_box_ball_bounds(cv,ev,r[g],q+lane*4,ub,lb);
    if(lane==0){result[0]=lb;result[1]=ub;}
}

static float state_float(const std::vector<unsigned char>& raw,uint64_t off,size_t index){
    float x;std::memcpy(&x,raw.data()+off+index*sizeof(float),sizeof(float));return x;
}
static void check_geometry(const std::vector<unsigned char>& raw,const PhotonLayout& L,
                           const std::vector<float>& keys,int n){
    for(int level=1;level<=2;++level){
        const int per=level==1?16:256;
        const uint64_t co=level==1?L.off_c1:L.off_c2;
        const uint64_t eo=level==1?L.off_e1:L.off_e2;
        const uint64_t ro=level==1?L.off_r1:L.off_r2;
        for(int b=0;b<n;++b){
            const int g=b/per;long double distance2=0;bool finite_key=true;
            for(int d=0;d<128;++d){
                const float x=keys[b*128+d];
                if(!std::isfinite(x)){finite_key=false;continue;}
                const long double df=(long double)x-state_float(raw,co,g*128+d);
                REQUIRE(std::fabs(df)<=(long double)state_float(raw,eo,g*128+d));
                distance2+=df*df;
            }
            if(finite_key)REQUIRE(std::sqrt(distance2)<=(long double)state_float(raw,ro,g));
        }
    }
}

// Actual builder + bound + original baseline kernel on the supplied tiny group.
static void bound_case(const std::string& name,const std::vector<float>& keys,
                       const std::vector<float>& q,bool expect_unknown=false,
                       bool subset_case=false){
    const int n=(int)keys.size()/128,max_blocks=257;
    Device<float> dk(keys.size()),dq(q.size()),dd(128),baseline(max_blocks),result(2);
    Device<int32_t> ds(kStepCount);
    dk.put(keys);dq.put(q);dd.put(std::vector<float>(128,0));ds.put(make_steps({n},4,0));
    const auto L=photon_layout(1,max_blocks);
    Device<unsigned char> state(qsa_photon_state_bytes(max_blocks));
    REQUIRE(qsa_photon_build_coarse(dk.p,0,n,max_blocks,state.p,state.n,nullptr));
    inspect_group<<<1,32>>>(reinterpret_cast<float*>(state.p+L.off_c1),
                           reinterpret_cast<float*>(state.p+L.off_e1),
                           reinterpret_cast<float*>(state.p+L.off_r1),dq.p,0,result.p);
    block_scores_kernel<<<dim3((max_blocks+7)/8,1),256>>>(dk.p,dd.p,dq.p,ds.p,max_blocks,baseline.p);
    CUDA_OK(cudaGetLastError());CUDA_OK(cudaDeviceSynchronize());
    check_geometry(state.get(),L,keys,n);
    const auto b=result.get(),s=baseline.get();
    for(int i=0;i<n;++i){ REQUIRE(b[0]<=s[i] && s[i]<=b[1]); }
    if(expect_unknown){ REQUIRE(b[0]==0&&std::isinf(b[1])); }
    if(subset_case)REQUIRE(s[0]==0.25f);
    std::cout<<name<<": actual CUDA baseline="<<s[0]<<", LB="<<b[0]<<", UB="<<b[1]<<"\n";
}

// Use real state/work public entrypoints, real baseline, and real radix top-k.
// max_blocks=1027 makes the second score row unaligned to a float4 boundary.
static void selection_case(const std::string& name,const std::vector<float>& keys,
                           const std::vector<float>& queries,bool require_pruning=false,
                           bool graph=false){
    const int max_blocks=1027,nq=2,width=61;
    const std::vector<int> nbids{768,1024};
    REQUIRE(keys.size()==1024*128 && queries.size()==nq*4*128);
    Device<float> dk(keys.size()),dq(queries.size()),dd(128),ref(nq*max_blocks),out(nq*max_blocks);
    Device<int32_t> ds(nq*kStepCount),ri(nq*width),oi(nq*width);
    Device<unsigned char> state(qsa_photon_state_bytes(max_blocks)),work(qsa_photon_work_bytes(nq,max_blocks));
    dk.put(keys);dq.put(queries);dd.put(std::vector<float>(128,0));ds.put(make_steps(nbids,width));
    CUDA_OK(cudaMemset(work.p,0xff,work.n));CUDA_OK(cudaMemset(out.p,0x7f,out.n*sizeof(float)));
    REQUIRE(qsa_photon_build_coarse(dk.p,0,1024,max_blocks,state.p,state.n,nullptr));
    CUDA_OK(cudaDeviceSynchronize());
    check_geometry(state.get(),photon_layout(nq,max_blocks),keys,1024);
    block_scores_kernel<<<dim3((max_blocks+7)/8,nq),256>>>(dk.p,dd.p,dq.p,ds.p,max_blocks,ref.p);
    CUDA_OK(cudaGetLastError());CUDA_OK(cudaDeviceSynchronize());
    QsaShapes shape;
    if(graph){
        cudaStream_t st;cudaGraph_t g;cudaGraphExec_t exec;
        CUDA_OK(cudaStreamCreate(&st));
        CUDA_OK(cudaStreamBeginCapture(st,cudaStreamCaptureModeThreadLocal));
        // Deliberately false hint: device n_bid is much greater than one.
        REQUIRE(qsa_block_scores_photon_state(dk.p,dd.p,dq.p,ds.p,nq,nq,max_blocks,width,shape,
                                              out.p,state.p,state.n,work.p,work.n,(void*)st,1));
        CUDA_OK(cudaStreamEndCapture(st,&g));
        CUDA_OK(cudaGraphInstantiate(&exec,g,nullptr,nullptr,0));
        CUDA_OK(cudaGraphLaunch(exec,st));CUDA_OK(cudaStreamSynchronize(st));
        CUDA_OK(cudaGraphExecDestroy(exec));CUDA_OK(cudaGraphDestroy(g));CUDA_OK(cudaStreamDestroy(st));
    }else{
        REQUIRE(qsa_block_scores_photon_state(dk.p,dd.p,dq.p,ds.p,nq,nq,max_blocks,width,shape,
                                              out.p,state.p,state.n,work.p,work.n,nullptr,1));
    }
    block_topk_kernel<<<nq,256>>>(ref.p,ds.p,max_blocks,width,ri.p);
    block_topk_kernel<<<nq,256>>>(out.p,ds.p,max_blocks,width,oi.p);
    CUDA_OK(cudaGetLastError());CUDA_OK(cudaDeviceSynchronize());
    const auto rids=ri.get(),oids=oi.get();REQUIRE(rids==oids);
    const auto rs=ref.get(),os=out.get();int pruned=0;
    for(int qi=0;qi<nq;++qi){
        for(int b=0;b<=nbids[qi];++b){
            const auto i=qi*max_blocks+b;
            if(os[i]<0){++pruned;}else{REQUIRE(bits(os[i])==bits(rs[i]));}
            if(b<2||b+16>=nbids[qi])REQUIRE(bits(os[i])==bits(rs[i]));
        }
        for(int b=nbids[qi]+1;b<max_blocks;++b)REQUIRE(os[qi*max_blocks+b]==-1);
        for(int j=1;j<width;++j)REQUIRE(oids[qi*width+j-1]<oids[qi*width+j]);
    }
    if(require_pruning)REQUIRE(pruned>0);
    REQUIRE(!qsa_block_scores_photon_auto(dk.p,dd.p,dq.p,ds.p,nq,max_blocks,width,shape,out.p,nullptr));
    std::cout<<name<<": exact IDs and surviving score bits; "<<pruned<<" pruned blocks; undersized active_blocks=1 covered\n";
}

static void threshold_case(){
    const int nbid=1024,max_l1=64,max_l2=4;
    Device<int32_t> steps(kStepCount),surv(max_l1),count(1);
    Device<float> lb(max_l1),ub(max_l1),tau1(1),tau2(1),l2(max_l2);
    steps.put(make_steps({nbid},4));
    // A finite L1 cutoff exists. Injected +Inf/NaN L2 cutoff must still keep all.
    lb.put(std::vector<float>(max_l1,10));ub.put(std::vector<float>(max_l1,1));
    for(float bad:{std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()}){
        tau2.put({bad});
        photon_l1_thresh_compact_kernel<<<1,256>>>(lb.p,ub.p,tau2.p,steps.p,max_l1,1,tau1.p,surv.p,count.p);
        CUDA_OK(cudaGetLastError());CUDA_OK(cudaDeviceSynchronize());REQUIRE(count.get()[0]==max_l1);
    }
    // Unknown lower bounds cannot create positive cutoff witnesses.
    l2.put(std::vector<float>(max_l2,std::numeric_limits<float>::infinity()));
    photon_threshold_kernel<<<1,256>>>(l2.p,steps.p,max_l2,256,1,tau2.p);
    CUDA_OK(cudaGetLastError());CUDA_OK(cudaDeviceSynchronize());REQUIRE(tau2.get()[0]==-1);
    l2.put({std::numeric_limits<float>::infinity(),10,9,8});
    photon_threshold_kernel<<<1,256>>>(l2.p,steps.p,max_l2,256,1,tau2.p);
    CUDA_OK(cudaGetLastError());CUDA_OK(cudaDeviceSynchronize());REQUIRE(tau2.get()[0]==10);
    std::cout<<"nonfinite thresholds: actual radix/compaction kernels retain work and sanitize unknown lower witnesses\n";
}

int main(){
    try{
        setenv("STRATA_PHOTON_KV","1",1);setenv("STRATA_PHOTON_ROUTER_EPS","0",1);
        int count=0;CUDA_OK(cudaGetDeviceCount(&count));REQUIRE(count>0);
        cudaDeviceProp prop{};CUDA_OK(cudaGetDeviceProperties(&prop,0));
        std::cout<<"Device: "<<prop.name<<" (sm_"<<prop.major<<prop.minor<<")\n";
        std::vector<float> tiny(2*128,0),q(4*128,0);
        q[0]=q[1]=q[2]=1;tiny[0]=tiny[128]=1e8f;tiny[2]=tiny[130]=-1e8f;tiny[1]=5;tiny[129]=3;
        bound_case("cancellation upper",tiny,q);tiny[1]=7;bound_case("cancellation lower",tiny,q);
        // Same terms in different lanes explicitly exercise the XOR reduction.
        tiny.assign(2*128,0);q.assign(4*128,0);q[0]=q[4]=q[8]=1;
        tiny[0]=tiny[128]=1e8f;tiny[8]=tiny[136]=-1e8f;tiny[4]=5;tiny[132]=3;
        bound_case("cancellation across lanes",tiny,q);
        tiny.assign(128,0);q.assign(4*128,0);const float u=0x1p-23f;
        tiny[0]=0x1p20f;tiny[1]=-0x1p20f;
        q[0]=1+2*u;q[1]=1+u;q[128]=1+3*u;q[129]=1+2*u;
        bound_case("subset rounding",tiny,q,false,true);
        tiny.assign(128,0);q.assign(4*128,0);tiny[0]=FLT_MAX;q[0]=2;
        bound_case("intermediate overflow",tiny,q,true);
        tiny.assign(2*128,0);q.assign(4*128,0);q[0]=1;
        tiny[0]=tiny[1]=FLT_MAX;tiny[128]=tiny[129]=-FLT_MAX;
        bound_case("radius overflow",tiny,q,true);
        tiny.assign(128,0);tiny[0]=std::numeric_limits<float>::denorm_min();
        bound_case("subnormal key",tiny,q,true);
        tiny[0]=std::numeric_limits<float>::quiet_NaN();bound_case("NaN key",tiny,q,true);
        tiny[0]=std::numeric_limits<float>::infinity();bound_case("infinite key",tiny,q,true);
        tiny[0]=1;q[0]=std::numeric_limits<float>::denorm_min();bound_case("subnormal query",tiny,q,true);
        threshold_case();

        std::vector<float> keys(1024*128,0),queries(2*4*128,0);
        for(int b=0;b<1024;++b)keys[b*128]=(b>=64&&b<96)?10:1;
        for(int b=2;b<16;++b)keys[b*128]=-10; // exercise rejection after a negative first head
        queries[0]=1;queries[512]=2;
        selection_case("useful pruning + ties + tail + unaligned nq=2",keys,queries,true);
        selection_case("CUDA graph",keys,queries,true,true);

        // Old erroneous LB from the 7/3 cancellation group incorrectly raised
        // the threshold above the score-one blocks needed to fill this width.
        keys.assign(keys.size(),0);queries.assign(queries.size(),0);
        for(int b=0;b<1024;++b){keys[b*128+1]=1;if(b>=64&&b<80){keys[b*128]=1e8f;keys[b*128+1]=b%2?3:7;keys[b*128+2]=-1e8f;}}
        for(int qi=0;qi<2;++qi)queries[qi*512]=queries[qi*512+1]=queries[qi*512+2]=1;
        selection_case("cancellation lower threshold",keys,queries);

        keys.assign(keys.size(),0);queries.assign(queries.size(),0);
        for(int b=0;b<1024;++b){keys[b*128]=0.1f;if(b>=64&&b<80){keys[b*128]=0x1p20f;keys[b*128+1]=-0x1p20f;}}
        for(int qi=0;qi<2;++qi){queries[qi*512]=1+2*u;queries[qi*512+1]=1+u;queries[qi*512+128]=1+3*u;queries[qi*512+129]=1+2*u;}
        selection_case("subset winner versus 0.2 competitors",keys,queries);

        keys.assign(keys.size(),0);queries.assign(queries.size(),0);
        for(int b=0;b<1024;++b)keys[b*128]=FLT_MAX;
        queries[0]=queries[512]=2;
        selection_case("overflow scores and infinite ties",keys,queries);

        std::mt19937 rng(0x51a7e);
        for(auto& x:keys)x=((int)(rng()%2001)-1000)*0.001f;
        for(auto& x:queries)x=((int)(rng()%2001)-1000)*0.001f;
        selection_case("deterministic 128-dimensional data",keys,queries);
        std::cout<<"PASS: actual production CUDA kernels and state entrypoint.\n";
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
