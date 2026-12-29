// Run directly for a GPU vs C17/FP64 check. Optional second argument is a
// directory of external binary measurements, never an executable or plugin.
#include "strata/kv/resident_cuda.hpp"
#include "resident_data.hpp"
#include "strata/kv/gqa_panel.hpp"
#include <cuda_fp16.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using strata::kv::ResidentCache;
using strata::kv::ProbePolicy;
namespace fs = std::filesystem;
constexpr int H=2, Q=16, D=SR_DIM, B=SR_BLOCK, Pages=512, W=SR_PAGES, R=SR_SPARSE;

void require(bool ok,const char* msg) {
    if (!ok) throw std::runtime_error(msg);
}
void require(bool ok,const std::string& msg) { require(ok,msg.c_str()); }
void ck(cudaError_t e) { if(e!=cudaSuccess)throw std::runtime_error(cudaGetErrorString(e)); }

struct Stream {
    cudaStream_t st{};
    Stream() { ck(cudaStreamCreateWithFlags(&st,cudaStreamNonBlocking)); }
    ~Stream() { cudaStreamDestroy(st); }
    Stream(const Stream&)=delete;
    void operator=(const Stream&)=delete;
};

struct Floats {
    float* p{};
    size_t n;
    explicit Floats(size_t count) : n(count) { ck(cudaMalloc(reinterpret_cast<void**>(&p),n*sizeof(float))); }
    explicit Floats(const std::vector<float>& x) : Floats(x.size()) {
        ck(cudaMemcpy(p,x.data(),n*sizeof(float),cudaMemcpyHostToDevice));
    }
    std::vector<float> read() const {
        std::vector<float> v(n);
        ck(cudaMemcpy(v.data(),p,n*sizeof(float),cudaMemcpyDeviceToHost));
        return v;
    }
    ~Floats() { cudaFree(p); }
    Floats(const Floats&)=delete;
    void operator=(const Floats&)=delete;
};

template<typename T> std::vector<T> load(const std::string& file, size_t n) {
    std::ifstream in(file,std::ios::binary);
    require(in.good() && fs::file_size(file)==n*sizeof(T),"bad trace extent: "+file);
    std::vector<T> result(n);
    in.read(reinterpret_cast<char*>(result.data()),std::streamsize(n*sizeof(T)));
    require(in.good(),"truncated trace: "+file);
    return result;
}

struct Error {
    uint64_t count=0, bad=0;
    double mx=0, ss=0;
    template<class A,class Z> void add(A x, Z y, double tol=0) {
        const double d=std::abs(double(x)-double(y));
        require(std::isfinite(d),"nonfinite output");
        ++count;
        if (d>tol) ++bad;
        mx=std::max(mx,d);ss+=d*d;
    }
    void log(const char* name) const {
        std::cout<<name<<" count="<<count<<" outside="<<bad<<" max_abs="<<mx
                 <<" rmse="<<(count?std::sqrt(ss/double(count)):0)<<"\n";
    }
};

struct Audit {
    Error slots, rank, ages, codes, scales, boxes, hot, scores, attention, prompt;
    Error cpu_slots, cpu_rank, cpu_scores;
    uint64_t frames=0, moves=0;
    bool report() const {
        std::cout<<"frames="<<frames<<" transfers="<<moves<<"\n";
        slots.log("external_slots");rank.log("external_rank");ages.log("external_age");
        codes.log("external_codes");scales.log("external_scales");boxes.log("external_boxes");
        hot.log("external_hot");scores.log("external_score");
        cpu_slots.log("cpu_slots");cpu_rank.log("cpu_rank");cpu_scores.log("fp64_score");
        attention.log("fp64_sparse");prompt.log("fp64_causal_prompt");
        return !(slots.bad||rank.bad||ages.bad||codes.bad||scales.bad||boxes.bad||
                 hot.bad||scores.bad||cpu_slots.bad||cpu_rank.bad||cpu_scores.bad||attention.bad||prompt.bad);
    }
};

float to_float(uint16_t bits) { __half_raw h;h.x=bits;return __half2float(__half(h)); }

void verify_payload(const strata::kv::ResidentSnapshot& s,const std::string& stem,int n,Audit& a) {
    for(int v=0;v<2;v++) {
        const auto& host=v?s.values:s.keys;
        const auto& gain=v?s.value_scale:s.key_scale;
        const auto& bound=v?s.high:s.low;
        const auto& scale=v?s.high_scale:s.low_scale;
        const auto& slab=v?s.hot_values:s.hot_keys;
        auto gold=load<int8_t>(stem+(v?".v":".k"),host.size());
        auto gs=load<float>(stem+(v?".vs":".ks"),gain.size());
        auto limits=load<int8_t>(stem+(v?".max":".min"),bound.size());
        auto ls=load<float>(stem+(v?".hi":".lo"),scale.size());
        auto gh=load<uint16_t>(stem+(v?".hotv":".hotk"),slab.size());
        for(int h=0;h<H;++h) {
            for(int b=0;b<(n-1)/B;++b) {
                const int id=h*Pages+b;
                a.boxes.add(scale[id],ls[id]);
                for(int i=0;i<D;++i) a.boxes.add(bound[id*D+i],limits[id*D+i]);
                for(int row=id*B;row<(id+1)*B;++row) {
                    a.scales.add(gain[row],gs[row]);
                    for(int i=0;i<D;++i) {
                        const int offset=row*D+i;
                        if(host[offset]!=gold[offset] && !a.codes.bad)
                            std::cout<<"first code mismatch "<<stem<<" axis="<<v<<" row="<<row<<" component="<<i
                                     <<" native="<<int(host[offset])<<" external="<<int(gold[offset])<<'\n';
                        a.codes.add(host[offset],gold[offset]);
                    }
                }
            }
            for(int j=h*W;j<(h+1)*W;++j) if(s.pages[j]>=0) {
                for(int r=0;r<B && s.pages[j]*B+r<n;++r)
                    for(int i=(j*B+r)*D;i<(j*B+r+1)*D;++i) a.hot.add(slab[i],gh[i]);
            }
        }
    }
}

void verify_attention(const strata::kv::ResidentSnapshot& s,const float* qs,int n,
                      const std::vector<float>& got, Audit& a) {
    for(int h=0;h<H;++h) {
        std::vector<float> k,v;
        for(int j=h*W;j<(h+1)*W;++j) if(s.pages[j]>=0) {
            for(int r=0;r<B && s.pages[j]*B+r<n;++r)
                for(int i=(j*B+r)*D;i<(j*B+r+1)*D;++i) {
                    k.push_back(to_float(s.hot_keys[i]));v.push_back(to_float(s.hot_values[i]));
                }
        }
        require(!k.empty() && k.size()<=SR_HOT*D,"invalid active count");
        for(int q=h*(Q/H);q<(h+1)*(Q/H);++q) {
            double out[D];
            require(sr_attention(qs+q*D,D,k.data(),v.data(),k.size(),out,D)==SR_OK,"attention shape");
            for(int i=0;i<D;++i)a.attention.add(out[i],got[q*D+i],3e-5);
        }
    }
}

void replay(const std::array<int,5>& spec,const fs::path& traces,int device,Audit& a,bool window=false) {
    const auto [n,steps,mode,succ,chunk] = spec;
    auto tag=std::string("ref-")+std::to_string(device);
    for(int x:spec)tag+="-"+std::to_string(x);
    const auto mismatch=[&](){return a.slots.bad+a.rank.bad+a.ages.bad+a.hot.bad+a.boxes.bad+
                                    a.codes.bad+a.scales.bad+a.scores.bad+a.cpu_rank.bad+a.cpu_slots.bad;};
    const auto initial=mismatch();
    Stream stream;
    fixture::Data data(n,H,D,Q/H,steps,mode);
    Floats k(data.k),v(data.v),q(data.q),out(Q*D);
    ResidentCache cache({Pages*B,H,Q,D},stream.st,succ!=0,window?ProbePolicy::Rotate256:ProbePolicy::AllBounds);
    if(!chunk) cache.seed(k.p,v.p,n);
    else for(int start=0;start<n;start+=chunk)
        cache.extend(k.p+start*H*D,v.p+start*H*D,std::min(n-start,chunk));
    sr_head reference[H]{};
    for(auto& head:reference)require(sr_seed(&head,n,chunk)==SR_OK,"seed shape");
    for(int t=0;t<=steps;++t) {
        ++a.frames;
        const std::string stem=(traces/tag/std::to_string(t)).string();
        const int pos=n+t-1;
        if(t) {
            cache.append(k.p+pos*H*D,v.p+pos*H*D);
            if(pos%B==0) for(auto& head:reference)require(sr_advance(&head,pos,t)==SR_OK,"advance");
        }
        const bool payload=t==0||t==steps;
        auto before=cache.snapshot(payload);
        for(int h=0;h<H;++h)for(int j=0;j<W;++j)
            a.cpu_slots.add(reference[h].page[j],before.pages[h*W+j]);
        if(!traces.empty()) {
            auto pages=load<int32_t>(stem+".before",H*W);
            for(int j=0;j<H*W;++j)a.slots.add(before.pages[j],pages[j]);
            if(payload)verify_payload(before,stem,n+t,a);
        }
        cache.attend(q.p+t*Q*D,out.p);
        cache.predict(q.p+t*Q*D);
        auto s=cache.snapshot(false);
        if(payload)verify_attention(before,data.q.data()+t*Q*D,n+t,out.read(),a);
        const int end=pos/B-SR_LOCAL+1;
        for(int h=0;h<H;++h) {
            std::array<float,Pages> dense{};
            unsigned first=SR_SINK,count=unsigned(std::max(0,end-int(SR_SINK)));
            if(window) require(sr_window(n+t,t+1,&first,&count)==SR_OK,"probe window");
            for(int b=int(first);b<int(first+count);++b) {
                const int id=h*Pages+b;
                if(!payload) {dense[b]=s.scores[id];continue;}
                double dot=0;
                float gains[2]={before.low_scale[id],before.high_scale[id]};
                require(sr_score(data.q.data()+(t*Q+h*(Q/H))*D,Q/H*D,before.low.data()+id*D,
                                 before.high.data()+id*D,D,gains,&dot)==SR_OK,"FP64 score");
                a.cpu_scores.add(dot,s.scores[id],6e-5);
                dense[b]=float(dot);
            }
            sr_selection choose{};
            require((window?sr_select_window:sr_select)(&reference[h],dense.data(),dense.size(),n+t,t+1,succ,&choose)==SR_OK,"select");
            for(unsigned j=0;j<choose.ranked_count;++j)a.cpu_rank.add(choose.ranked[j],s.ranked[h*R+j]);
            for(int j=0;j<W;++j)a.cpu_slots.add(reference[h].page[j],s.pages[h*W+j]);
        }
        if(!traces.empty()) {
            auto after=load<int32_t>(stem+".after",H*W);
            auto age=load<int64_t>(stem+".seen",H*W);
            auto ranked=load<int32_t>(stem+".top",H*R);
            auto sc=load<float>(stem+".scores",H*Pages);
            for(int h=0;h<H;++h) {
                for(int b=SR_SINK;b<end;++b)a.scores.add(s.scores[h*Pages+b],sc[h*Pages+b],6e-5);
                for(int j=0;j<std::min(int(R),end-int(SR_SINK));++j)a.rank.add(s.ranked[h*R+j],ranked[h*R+j]);
                for(int j=h*W;j<(h+1)*W;++j){a.ages.add(s.last[j],age[j]);a.slots.add(s.pages[j],after[j]);}
            }
        }
    }
    auto r=cache.metrics();
    require(r.fetch_blocks<=uint64_t(H*SR_CAP*(steps+1)) && r.length==uint32_t(n+steps),"cap/length");
    a.moves+=r.fetch_blocks;
    if(window) {
        require(r.index_reads<=uint64_t(H)*(steps+1)*SR_PROBES*2*(D+4),"index budget");
        require(r.host_bytes==r.payload.pinned_bytes+r.payload.index_bytes,"bounded host bytes");
    }
    require(r.payload.hot_bytes==4194304 && r.payload.index_bytes==532480 &&
            r.payload.pinned_bytes==8519680,"profile byte count");
    if(initial!=mismatch())std::cout<<"mismatch "<<tag<<" delta="<<mismatch()-initial<<"\n";
}

void prompt_check(Audit& a) {
    Stream stream;
    ResidentCache cache({2048,H,Q,D},stream.st);
    constexpr int history=269,n=11;
    fixture::Data data(history+n,H,D,Q/H,n,0);
    Floats k(data.k),v(data.v),q(data.q),out(n*Q*D);
    cache.extend(k.p,v.p,history);
    cache.prompt(q.p,k.p+history*H*D,v.p+history*H*D,n,out.p);
    auto s=cache.snapshot(true);
    auto got=out.read();
    for(int h=0;h<H;++h) {
        std::vector<float> keys,values;
        for(int j=0;j<history;++j) {
            const int row=h*2048+j;
            for(int i=0;i<D;++i) {
                keys.push_back(s.keys[row*D+i]*s.key_scale[row]);
                values.push_back(s.values[row*D+i]*s.value_scale[row]);
            }
        }
        for(int j=0;j<n;++j) {
            for(int i=0;i<D;++i) {
                keys.push_back(data.k[((history+j)*H+h)*D+i]);
                values.push_back(data.v[((history+j)*H+h)*D+i]);
            }
            for(int head=h*(Q/H);head<(h+1)*(Q/H);++head) {
                const size_t off=(j*Q+head)*D;
                double expected[D];
                require(sr_attention(data.q.data()+off,D,keys.data(),values.data(),keys.size(),expected,D)==0,"prompt");
                for(int i=0;i<D;++i)a.prompt.add(expected[i],got[off+i],3e-5);
            }
        }
    }
    cache.predict(q.p);
    bool duplicate=false;
    try{cache.predict(q.p);}catch(const std::logic_error&){duplicate=true;}
    require(duplicate,"duplicate query accepted");
    cache.reset();
    auto clear=cache.snapshot(true);
    require(std::all_of(clear.pages.begin(),clear.pages.end(),[](auto j){return j==-1;}) &&
            std::all_of(clear.keys.begin(),clear.keys.end(),[](auto j){return j==0;}) && cache.size()==0,
            "state leaked after reset");
    bool overflow=false;
    try{cache.extend(k.p,v.p,2049);}catch(const std::invalid_argument&){overflow=true;}
    require(overflow && cache.size()==0,"oversize input");
}

// Each CSV row times one stream-ordered layer, including bounded prefetch
// and its dependency on the next token. The counters are payload sizes.
// They do not count PCIe transaction headers, cache lines or model weights.
struct Timer {
    cudaEvent_t first{}, last{};
    Timer(){ck(cudaEventCreate(&first));ck(cudaEventCreate(&last));}
    ~Timer(){cudaEventDestroy(first);cudaEventDestroy(last);}
    Timer(const Timer&)=delete;
    void operator=(const Timer&)=delete;
    void begin(cudaStream_t s){ck(cudaEventRecord(first,s));}
    double end(cudaStream_t s){
        ck(cudaEventRecord(last,s));ck(cudaEventSynchronize(last));
        float ms=0;ck(cudaEventElapsedTime(&ms,first,last));return 1000.0*ms;
    }
};

void sweep(int device,bool window) {
    constexpr int steps=80, warmup=16;
    Stream stream;
    Timer timer;
    const auto policy=window?ProbePolicy::Rotate256:ProbePolicy::AllBounds;
    size_t fixed_bytes=0;
    std::cout<<"gpu,n,repeat,steps,hot,index,arena,pinned,read,write,fetch_pages,index_read,"
               "us_per_step,dense_head0_max_abs,dense_head0_rmse\n";
    for(int n: {2048,4096,8192,16384,32768,65536,131072,int(SR_MAX_CONTEXT)}) {
        fixture::Data data(n,H,D,Q/H,steps,0);
        Floats k(data.k),v(data.v),q(data.q),out(Q*D);
        const sr_geometry cfg{uint32_t(n),H,Q,D};
        ResidentCache cache(cfg,stream.st,true,policy);
        std::vector<float> hk(size_t(n)*D),hv(hk.size());
        for(int t=0;t<n;++t) {
            std::copy_n(data.k.data()+t*H*D,D,hk.data()+t*D);
            std::copy_n(data.v.data()+t*H*D,D,hv.data()+t*D);
        }
        std::array<double,D> exact{};
        require(sr_attention(data.q.data()+steps*Q*D,D,hk.data(),hv.data(),hk.size(),exact.data(),D)==SR_OK,
                "dense reference failed");
        auto step=[&](int i) {
            const int row=(n-steps+i-1)*H*D;
            cache.append(k.p+row,v.p+row);
            cache.attend(q.p+i*Q*D,out.p);
            cache.predict(q.p+i*Q*D);
        };
        for(int rep=0;rep<5;rep++) {
            cache.reset();cache.seed(k.p,v.p,n-steps);
            for(int i=1;i<=warmup;++i) step(i);
            const auto before=cache.metrics();
            timer.begin(stream.st);
            for(int i=warmup+1;i<=steps;++i) step(i);
            cache.wait();
            const double us=timer.end(stream.st)/(steps-warmup);
            const auto after=cache.metrics();
            require(ResidentCache::required_device_bytes(cfg,policy)==after.device_bytes,"plan vs allocation");
            if (!fixed_bytes)fixed_bytes=after.device_bytes;
            if (window) require(fixed_bytes==after.device_bytes,"growing device allocation");
            auto y=out.read();
            Error error;
            for(int f=0;f<D;++f) error.add(exact[f],y[f]);
            require(after.length==unsigned(n) && after.rounds==steps,"sweep did not decode all rows");
            require(after.fetch_blocks-before.fetch_blocks<=uint64_t(steps-warmup)*H*SR_CAP,
                    "prefetch budget exceeded");
            std::cout<<device<<','<<n<<','<<rep<<','<<(steps-warmup)<<','<<after.payload.hot_bytes
                     <<','<<after.payload.index_bytes<<','<<after.device_bytes<<','<<after.host_bytes
                     <<','<<after.fetched_bytes-before.fetched_bytes<<','<<after.written_bytes-before.written_bytes
                     <<','<<after.fetch_blocks-before.fetch_blocks<<','<<after.index_reads-before.index_reads<<','<<us<<','<<error.mx
                     <<','<<std::sqrt(error.ss/D)<<'\n';
        }
    }
}

// An unpredicted switch of topic can make an absent page dominate softmax.
// A successful fetch for the *next* step cannot repair the current output.
void abrupt_query() {
    constexpr int n=4096, needle=(SR_SINK+5)*B;
    std::vector<float> keys(n*D),vals(n*D),query(D);
    keys[needle*D]=64;vals[needle*D]=1;query[0]=16;
    std::array<double,D> ref{};
    require(sr_attention(query.data(),D,keys.data(),vals.data(),keys.size(),ref.data(),D)==SR_OK,
            "adversarial reference");
    Stream stream;
    Floats k(keys),v(vals),q(query),y(D);
    ResidentCache cache({n+1,1,1,D},stream.st);
    cache.seed(k.p,v.p,n);
    cache.attend(q.p,y.p);
    ck(cudaStreamSynchronize(stream.st));
    float missed=y.read()[0];
    cache.predict(q.p);
    cache.append(k.p,v.p);
    cache.attend(q.p,y.p);
    cache.metrics();
    const float recovered=y.read()[0];
    require(ref[0]>.99999 && missed==0 && recovered>.99999f,"unexpected absent-page behavior");
    std::cout<<"abrupt_dense="<<ref[0]<<" abrupt_sparse="<<missed<<" following_sparse="<<recovered<<"\n";
}

// Exercise the exact layer coordinator used by the Q36 engine. Poison the
// shared Q buffer immediately after a layer returns, as the next layer can.
void sequence_check() {
    using strata::kv::ResidentSequence;
    struct Layer { bool attn; };
    constexpr int n=263;
    const std::array<Layer,3> model{{{true},{false},{true}}};
    fixture::Data data(n,1,D,1,n,0);
    Stream stream;
    Floats k(data.k),v(data.v),q(data.q),out(n*D),next(D);
    for(bool rotate: {false,true}) {
        ResidentSequence seq;
        auto cost=seq.plan({4096,1,1,D},rotate,2,3);
        require(cost.hot==4194304 && cost.device>cost.hot && cost.host>cost.hot,"layer allocation");
        seq.allocate(model,stream.st);
        auto rejected=[&](auto op){
            try{op();}catch(const std::logic_error&){return true;}
            return false;
        };
        require(rejected([&]{seq.apply(1,0,1,q.p,k.p,v.p,next.p);}),"recurrent layer accepted");
        require(rejected([&]{seq.apply(2,1,1,q.p,k.p,v.p,next.p);}),"history gap accepted");
        std::vector<float> first;
        for(int epoch=0;epoch<3;++epoch) {
            seq.reset(epoch==2);
            for(size_t layer: {0,2}) {
                ck(cudaMemcpyAsync(q.p,data.q.data(),q.n*sizeof(float),cudaMemcpyHostToDevice,stream.st));
                seq.apply(layer,0,n,q.p,k.p,v.p,out.p);
                ck(cudaMemsetAsync(q.p,0,q.n*sizeof(float),stream.st));
            }
            seq.finish(n);
            auto results=out.read();
            require(std::equal(results.begin(),results.begin()+D,data.v.begin()),"first row saw future tokens");
            for(size_t layer: {0,2}) seq.apply(layer,n,1,k.p,k.p+n*D,v.p+n*D,next.p);
            seq.finish(n+1);
            auto decoded=next.read();
            require(std::all_of(decoded.begin(),decoded.end(),[](float x){return std::isfinite(x);}),"nonfinite decode");
            if(!epoch)first=decoded;
            else require(decoded==first,"history changed after reset");
            require(rejected([&]{seq.apply(0,n,1,k.p,k.p,v.p,next.p);}),"silent rewind");
        }
        seq.reset(false);
        ck(cudaMemsetAsync(q.p,0xff,D*sizeof(float),stream.st));
        for(size_t layer: {0,2})seq.apply(layer,0,1,q.p,k.p,v.p,next.p);
        bool failed=false;
        try{seq.finish(1);}catch(const std::runtime_error&){failed=true;}
        require(failed,"nonfinite CUDA input escaped chunk validation");
        seq.reset(true);
        for(size_t layer: {0,2})seq.apply(layer,0,1,k.p,k.p,v.p,next.p);
        seq.finish(1);
    }
    std::cout<<"sequence_checks=pass\n";
}

// The small ring crosses physical slot 7 between logical positions 7 and 8.
// Each row has one nonzero coordinate, exactly representable in INT8 and FP16.
// A missing sqrt(256/width) would bias the analytic full-history softmax.
void gqa_check() {
    constexpr int cap=8,heads=2;
    for(unsigned width: {128u,256u}) {
        Stream stream;
        strata::kv::GqaPanel panel({2048,1,heads,width},cap,{0,1,0,1},stream.st,true);
        std::vector<__half> k(cap*width,__float2half_rn(0)),v(k);
        std::vector<float> q(cap*heads*width);
        for(int i=0;i<cap*heads;++i) q[i*width]=(i%heads==0)?3.f:-3.f;
        Floats keys(cap*width/2),values(cap*width/2),queries(q),out(q.size());
        for(int epoch=0;epoch<2;++epoch) {
            int pos=0;
            for(int rows: {7,4,1,8,1}) {
                for(int layer: {1,3}) {
                    const float sign=layer==1?1.f:-1.f;
                    for(int i=0;i<rows;++i) {
                        int row=(pos+i)%cap;
                        k[row*width]=__float2half_rn(float(pos+i));
                        v[row*width]=__float2half_rn(sign*float((pos+i)%2));
                    }
                    ck(cudaMemcpyAsync(keys.p,k.data(),k.size()*sizeof(__half),cudaMemcpyHostToDevice,stream.st));
                    ck(cudaMemcpyAsync(values.p,v.data(),v.size()*sizeof(__half),cudaMemcpyHostToDevice,stream.st));
                    panel.apply(layer,pos,rows,queries.p,keys.p,values.p,out.p);
                    ck(cudaStreamSynchronize(stream.st));
                    auto result=out.read();
                    for(int t=0;t<rows;++t)for(int h=0;h<heads;++h) {
                        double z=0,numerator=0;
                        for(int j=0;j<=pos+t;++j) {
                            const double w=std::exp((h==0?3.0:-3.0)*j/std::sqrt(double(width)));
                            z+=w; numerator+=w*sign*(j%2);
                        }
                        const int offset=(t*heads+h)*int(width);
                        require(std::abs(result[offset]-numerator/z)<3e-6,"GQA scale, position or layer mismatch");
                        for(unsigned d=1;d<width;++d)require(result[offset+d]==0,"GQA padding escaped");
                    }
                }
                pos+=rows;
                panel.finish(pos);
            }
        }
    }
    std::cout<<"gqa_widths=128,256 ring_wrap=pass\n";
}
} // namespace

int main(int argc,char** argv) try {
    if(argc>3)throw std::invalid_argument("usage: resident_cuda_test [device] [trace directory|--sweep|--window]");
    int device=argc>1?std::stoi(argv[1]):0;
    fs::path traces=argc>2?fs::path(argv[2]):fs::path{};
    if(argc==1) {
        int devices=0;
        const auto rc=cudaGetDeviceCount(&devices);
        if(rc==cudaErrorNoDevice || rc==cudaErrorInsufficientDriver || (rc==cudaSuccess && !devices))return 77;
        ck(rc);
    }
    ck(cudaSetDevice(device));
    cudaDeviceProp p{};ck(cudaGetDeviceProperties(&p,device));
    if(traces=="--sweep" || traces=="--window"){sweep(device,traces=="--window");return 0;}
    std::cout<<"device="<<device<<" name="<<p.name<<" SM="<<p.major<<p.minor
             <<" external="<<!traces.empty()<<"\n";
    Audit a;
    for(auto spec:std::array{
        std::array{4095,4,0,1,0},
        std::array{4095,4,0,0,0},
        std::array{4096,7,1,1,0},
        std::array{4096,7,1,0,0},
        std::array{7937,14,0,1,0},
        std::array{33,2,0,1,0},
        std::array{2047,4,0,1,0},
        std::array{2048,3,1,1,0},
        std::array{2049,3,0,1,0},
        std::array{4095,4,0,1,127},
        std::array{4103,2,3,1,0},
        std::array{3200,2,2,1,0},
        std::array{63,4,0,1,0},
        std::array{255,4,0,1,0},
        std::array{1025,2,0,1,0},
        std::array{16,2,0,1,0},
        std::array{1,2,0,1,0}
    })replay(spec,traces,device,a);
    prompt_check(a);
    abrupt_query();
    sequence_check();
    gqa_check();
    if(!a.report())return 2;
    Audit bounded;
    replay({7937,14,0,1,0},{},device,bounded,true);
    replay({7937,7,1,0,127},{},device,bounded,true);
    std::cout<<"rotate256"<<'\n';
    return bounded.report()?0:2;
} catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<"\n";return 1;}
