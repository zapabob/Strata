// Offline test for an ordered set of GGUF block windows, not a model loader.
// Link the production Universal CUDA translation unit. Glimmer uses its own
// CPU decoder. Only the test reference reads fp64_weight.hpp.
#include "fp64_weight.hpp"
#include "../../src/glimmer/glimmer_host_dequant.hpp"
#include "../../src/universal_gguf/universal_quant_cuda.cuh"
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
        // A half scale times each integer fits in a float significand here.
        // Q4_K/Q5_K can require one rounding in the final subtraction.
        outside+=static_cast<float>(r)!=value;
    }
    void report(std::ostream& out) const {
        out<<','<<max_abs<<','<<square_sum<<','<<unequal<<','<<outside<<','<<nonfinite<<','<<worst;
    }
};
}

int main(int argc,char** argv) try {
    check(argc==5,"usage: fp64_samples DEVICE SPEC DATA OUTPUT.csv");
    int device=-1;
    const std::string number=argv[1];
    auto result=std::from_chars(number.data(),number.data()+number.size(),device);
    check(result.ec==std::errc{} && result.ptr==number.data()+number.size() && device>=0,"bad CUDA device");
    const auto list=read_samples(argv[2],argv[3]);
    cuda_ok(cudaSetDevice(device));
    cudaDeviceProp p{};
    int driver=0,runtime=0;
    cuda_ok(cudaGetDeviceProperties(&p,device));
    cuda_ok(cudaDriverGetVersion(&driver));
    cuda_ok(cudaRuntimeGetVersion(&runtime));
    char pci[32]{};
    cuda_ok(cudaDeviceGetPCIBusId(pci,sizeof pci,device));
    std::cout<<"device="<<device<<" name="<<p.name<<" pci="<<pci<<" sm="<<p.major<<p.minor
             <<" driver_api="<<driver<<" runtime="<<runtime<<" headers="<<CUDART_VERSION<<'\n';
    std::ofstream out(argv[4]);
    out.exceptions(std::ios::failbit|std::ios::badbit);
    out<<std::setprecision(17)<<"index,type,n";
    for (auto k:{"cpu","cuda"}) for (auto f:{"max","ss","unequal","outside","nonfinite","worst"})
        out<<','<<k<<'_'<<f;
    out<<",cpu_cuda,gemv_ref,gemv_error,gemv_bound,gemv_failed\n";
    Buffer<audit::byte> src(8192);
    Buffer<float> dest(2048), vx(2048), vy(1);
    int errors=0,dot_errors=0,index=0,total=0;
    for (const auto& w:list) {
        const int n=w.n;
        const int type=int(w.kind.id);
        std::vector<float> cpu(n,NAN), gpu(n), x(n);
        check(w.bytes.size()<=8192, "payload too large");
        check(strata::glimmer::dequant_row(type,w.bytes.data(),cpu.data(),n),"unsupported CPU format");
        cuda_ok(cudaMemcpy(src.data,w.bytes.data(),w.bytes.size(),cudaMemcpyHostToDevice));
        cuda_ok(cudaMemset(dest.data,0xff,n*sizeof(float)));
        check(strata::universal::cuda::dequant_f32(type,src.data,dest.data,n,nullptr),"unsupported GPU format");
        cuda_ok(cudaGetLastError());
        cuda_ok(cudaMemcpy(gpu.data(),dest.data,n*sizeof(float),cudaMemcpyDeviceToHost));
        Error a,b;
        double sum=0,absolute=0;
        int diff=0;
        for (int i=0;i<n;++i) {
            const double ref=audit::at(w.kind,w.bytes.data(),i);
            a.add(ref,cpu[i],i);
            b.add(ref,gpu[i],i);
            diff+=cpu[i]!=gpu[i];
            x[i]=float(((i*37+index*17)%127)-63)/64.f;
            sum+=ref*x[i];
            absolute+=std::abs(ref*x[i]);
        }
        // A synthetic 1 x n matrix from contiguous weights, no inference.
        cuda_ok(cudaMemcpy(vx.data,x.data(),n*sizeof(float),cudaMemcpyHostToDevice));
        cuda_ok(cudaMemset(vy.data,0xff,sizeof(float)));
        check(strata::universal::cuda::gemv_f32(type,src.data,vx.data,vy.data,1,n,nullptr,nullptr),
              "unsupported GPU dot product");
        cuda_ok(cudaGetLastError());
        float got=NAN;
        cuda_ok(cudaMemcpy(&got,vy.data,sizeof got,cudaMemcpyDeviceToHost));
        const double nu=(n+2)*0x1p-24;
        const double bound=nu/(1-nu)*absolute+(n+2)*double(std::numeric_limits<float>::denorm_min());
        const double err=std::abs(sum-got);
        const bool failed=!std::isfinite(err) || err>bound;
        errors+=a.outside+b.outside+a.nonfinite+b.nonfinite+diff;
        dot_errors+=failed;
        total+=n;
        out<<index++<<','<<w.kind.name<<','<<n;
        a.report(out); b.report(out);
        out<<','<<diff<<','<<sum<<','<<err<<','<<bound<<','<<int(failed)<<'\n';
    }
    out.close();
    std::cout<<"windows="<<list.size()<<" elements="<<total<<" decode_failures="<<errors
             <<" dot_failures="<<dot_errors<<'\n';
    return errors||dot_errors ? 1 : 0;
} catch(const std::exception& e) {
    std::cerr<<"FAIL "<<e.what()<<'\n'; return 2;
}
