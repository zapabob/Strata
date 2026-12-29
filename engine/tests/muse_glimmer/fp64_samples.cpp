// Offline test for an ordered set of GGUF block windows, not a model loader.
// Compare Universal C and CUDA to an independent per-coordinate FP64 oracle.
// Also use the Glimmer and Hy4 host decoders on their supported formats.
#include "fp64_weight.hpp"
#ifdef HAKUA_REFERENCE_REV
#include "strata_oracle/reference_rows.hpp"
#else
#include "../../src/glimmer/glimmer_host_dequant.hpp"
#include "strata/hy4flash_gguf/fp8.hpp"
#endif
#include "../../src/universal_gguf/universal_quant_cuda.cuh"
#include "../../src/universal_gguf/universal_cpu_isa.h"
#include <iostream>
#include <charconv>

namespace {
namespace audit = muse_audit;
using audit::check;
void cuda_ok(cudaError_t code) {
    if (code != cudaSuccess) throw std::runtime_error(cudaGetErrorString(code));
}
template<class T> class Buffer {
public:
    T* data{};
    explicit Buffer(size_t count) {cuda_ok(cudaMalloc(reinterpret_cast<void**>(&data), count*sizeof(T)));}
    Buffer(const Buffer&) = delete;
    Buffer& operator=(const Buffer&) = delete;
    ~Buffer() { if (data) cudaFree(data); }
};

struct Sample {
    audit::Format kind;
    int n;
    std::vector<audit::byte> bytes;
};
std::vector<Sample> read_samples(const char* plan, const char* payload) {
    std::ifstream spec(plan);
    std::ifstream packed(payload,std::ios::binary);
    check(spec && packed, "cannot open sample manifest or payload");
    std::vector<Sample> entries;
    for (;;) {
        spec>>std::ws;
        if (spec.eof()) break;
        unsigned index, id, blocks;
        check(bool(spec>>index>>id>>blocks) && index==entries.size() && index<4096, "bad sample index");
        const auto f=audit::format(id);
        check(blocks && blocks<=2048/f.width, "bad block count");
        int elems=0,bytes=0;
        check(strata_cpu_quant_block_info(int(id),&elems,&bytes) &&
              elems==int(f.width) && bytes==int(f.bytes) &&
              strata_cpu_quant_row_bytes(int(id),int64_t(blocks)*elems)==size_t(blocks)*bytes,
              "production layout mismatch");
        Sample w{f,int(blocks*f.width),std::vector<audit::byte>(blocks*f.bytes)};
        check(bool(packed.read(reinterpret_cast<char*>(w.bytes.data()),w.bytes.size())), "short sample");
        for (int i=0;i<w.n;++i) (void)audit::at(f,w.bytes.data(),i);
        entries.push_back(std::move(w));
    }
    check(!entries.empty() && packed.peek()==std::char_traits<char>::eof(), "empty set or trailing bytes");
    return entries;
}
struct Error {
    double max_abs{}, square_sum{};
    int unequal{}, outside{}, nonfinite{}, worst{-1};
    void add(double r,float value,int i) {
        if (!std::isfinite(value)) {++nonfinite; return;}
        const double delta=std::abs(r-double(value));
        if (delta>max_abs || worst<0) {max_abs=delta; worst=i;}
        square_sum+=delta*delta;
        unequal+=r!=value;
        // Compare against one correctly rounded result. Keep every FP64
        // residual even when the rounded FP32 values agree.
        outside+=static_cast<float>(r)!=value;
    }
    void report(std::ostream& out) const {
        out<<','<<max_abs<<','<<square_sum<<','<<unequal<<','<<outside<<','<<nonfinite<<','<<worst;
    }
};
}

int main(int argc,char** argv) try {
#ifdef HAKUA_REFERENCE_REV
    check(argc==7,"usage: hakua_compare DEVICE SPEC DATA OUTPUT.csv OFFICIAL.bin COMPARISON.csv");
    hakua::audit::ReferenceRows reference(argv[5], argv[6]);
    int official_errors = 0;
#else
    check(argc==5,"usage: fp64_samples DEVICE SPEC DATA OUTPUT.csv");
#endif
    int device=-1;
    const std::string number=argv[1];
    auto result=std::from_chars(number.data(),number.data()+number.size(),device);
    check(result.ec==std::errc{} && result.ptr==number.data()+number.size() && device>=0,"bad CUDA device");
    const auto list=read_samples(argv[2],argv[3]);
    strata_cpu_isa_init();
    cuda_ok(cudaSetDevice(device));
    cudaDeviceProp p{};
    int driver=0,runtime=0;
    cuda_ok(cudaGetDeviceProperties(&p,device));
    cuda_ok(cudaDriverGetVersion(&driver));
    cuda_ok(cudaRuntimeGetVersion(&runtime));
    char pci[32]{};
    cuda_ok(cudaDeviceGetPCIBusId(pci,sizeof pci,device));
    std::cout<<"device="<<device<<" name="<<p.name<<" pci="<<pci<<" sm="<<p.major<<p.minor
             <<" driver_api="<<driver<<" runtime="<<runtime<<" headers="<<CUDART_VERSION<<" cpu="<<strata_cpu_isa_name()<<'\n';
    std::ofstream out(argv[4]);
    out.exceptions(std::ios::failbit|std::ios::badbit);
    out<<std::setprecision(17)<<"index,type,n";
    for (auto k:{"cpu","cuda"}) for (auto f:{"max","ss","unequal","outside","nonfinite","worst"})
        out<<','<<k<<'_'<<f;
    out<<",cpu_cuda,gemv_ref,gemv_error,gemv_bound,gemv_failed"
         ",cpu_dot_error,cpu_dot_failed,host_extra,extra_outside,half_outside\n";
    Buffer<audit::byte> src(8192);
    Buffer<float> dest(2048), vx(2048), vy(1);
    Buffer<__half> half_dest(2048);
    namespace uq = strata::universal::cuda;
    for (auto [q,n] : {std::pair<int,int64_t>{255,1}, {12,255}, {144,129}, {41,127},
                       {1,-1}, {0,INT64_MAX}}) {
        check(!uq::dequant_f32(q,src.data,dest.data,n,nullptr) &&
              !uq::dequant_f16(q,src.data,half_dest.data,n,nullptr) &&
              !uq::gemv_f32(q,src.data,vx.data,vy.data,1,n,nullptr,nullptr),
              "illegal GPU geometry accepted");
    }
    int errors=0,dot_errors=0,index=0,total=0;
    for (const auto& w:list) {
        const int n=w.n;
        const int type=int(w.kind.id);
        std::vector<float> cpu(n,NAN), gpu(n), x(n), extra(n,NAN);
        std::vector<__half> halves(n);
        check(w.bytes.size()<=8192, "payload too large");
        check(strata_cpu_dequant_row(type,w.bytes.data(),cpu.data(),n)!=0,"unsupported C format");
#ifndef HAKUA_REFERENCE_REV
        const bool glimmer=type<=30 || type==39 || type==40 || type==42;
        if (glimmer)
            check(strata::glimmer::dequant_row(type,w.bytes.data(),extra.data(),n),
                  "unsupported Glimmer format");
        else if (type==43)
            strata::hy4_flash::dequant_f8_e4m3_row(w.bytes.data(),n,extra.data());
#else
        const bool glimmer=false;
#endif
        cuda_ok(cudaMemcpy(src.data,w.bytes.data(),w.bytes.size(),cudaMemcpyHostToDevice));
        cuda_ok(cudaMemset(dest.data,0xff,n*sizeof(float)));
        check(strata::universal::cuda::dequant_f32(type,src.data,dest.data,n,nullptr),"unsupported GPU format");
        cuda_ok(cudaGetLastError());
        cuda_ok(cudaMemcpy(gpu.data(),dest.data,n*sizeof(float),cudaMemcpyDeviceToHost));
        cuda_ok(cudaMemset(half_dest.data,0xff,n*sizeof(__half)));
        check(uq::dequant_f16(type,src.data,half_dest.data,n,nullptr),"unsupported GPU half format");
        cuda_ok(cudaGetLastError());
        cuda_ok(cudaMemcpy(halves.data(),half_dest.data,n*sizeof(__half),cudaMemcpyDeviceToHost));
        Error a,b;
        int extra_diff=0,half_diff=0;
        double sum=0,absolute=0;
        int diff=0;
        for (int i=0;i<n;++i) {
            const double ref=audit::at(w.kind,w.bytes.data(),i);
            a.add(ref,cpu[i],i);
            b.add(ref,gpu[i],i);
            diff+=cpu[i]!=gpu[i];
#ifndef HAKUA_REFERENCE_REV
            if (glimmer || type==43) extra_diff+=extra[i]!=float(ref);
#endif
            // Production half kernels use FP32 conversion followed by RN-even.
            const auto target=__float2half_rn(float(ref));
            half_diff+=__half2float(halves[i])!=__half2float(target) ||
                       !std::isfinite(__half2float(halves[i]));
            x[i]=float(((i*37+index*17)%127)-63)/64.f;
            sum+=ref*x[i];
            absolute+=std::abs(ref*x[i]);
        }
        // A synthetic 1 x n matrix from contiguous weights, no inference.
        cuda_ok(cudaMemcpy(vx.data,x.data(),n*sizeof(float),cudaMemcpyHostToDevice));
        cuda_ok(cudaMemset(vy.data,0xff,sizeof(float)));
        check(!uq::gemv_checked_f32(type,src.data,w.bytes.size()-1,vx.data,vy.data,1,n,nullptr,nullptr),
              "short GPU GEMV input accepted");
        check(uq::gemv_checked_f32(type,src.data,w.bytes.size(),vx.data,vy.data,1,n,nullptr,nullptr),
              "unsupported GPU dot product");
        cuda_ok(cudaGetLastError());
        float got=NAN;
        cuda_ok(cudaMemcpy(&got,vy.data,sizeof got,cudaMemcpyDeviceToHost));
        const double nu=(n+2)*0x1p-24;
        const double bound=nu/(1-nu)*absolute+(n+2)*double(std::numeric_limits<float>::denorm_min());
        const double err=std::abs(sum-got);
        float host=NAN;
        check(hakua_gemv_f32(type,w.bytes.data(),w.bytes.size(),x.data(),n,&host,1)!=0,
              "unsupported CPU dot product");
#ifdef HAKUA_REFERENCE_REV
        official_errors += reference.compare(index, w, x, cpu, gpu, sum, bound);
#endif
        const double host_error=std::abs(sum-host);
        const bool host_failed=!std::isfinite(host_error) || host_error>bound;
        const bool failed=!std::isfinite(err) || err>bound;
        errors+=a.outside+b.outside+a.nonfinite+b.nonfinite+diff+extra_diff+half_diff;
        dot_errors+=int(failed)+int(host_failed);
        total+=n;
        out<<index++<<','<<w.kind.name<<','<<n;
        a.report(out); b.report(out);
        out<<','<<diff<<','<<sum<<','<<err<<','<<bound<<','<<int(failed)
           <<','<<host_error<<','<<int(host_failed)<<','
#ifdef HAKUA_REFERENCE_REV
           <<"separate"
#else
           <<(glimmer ? "glimmer" : type==43 ? "hy4" : "none")
#endif
           <<','<<extra_diff<<','<<half_diff<<'\n';
    }
    out.close();
#ifdef HAKUA_REFERENCE_REV
    reference.finish();
    std::cout << "official_compare_failures=" << official_errors << '\n';
    errors += official_errors;
#endif
    std::cout<<"windows="<<list.size()<<" elements="<<total<<" decode_failures="<<errors
             <<" dot_failures="<<dot_errors<<'\n';
    return errors||dot_errors ? 1 : 0;
} catch(const std::exception& e) {
    std::cerr<<"FAIL "<<e.what()<<'\n'; return 2;
}
