// Local bandwidth calibration for the KV scan study, not an application benchmark.
#include <cuda_runtime.h>
#include <algorithm>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

static void check(cudaError_t e) {
    if (e!=cudaSuccess) throw std::runtime_error(cudaGetErrorString(e));
}

__global__ void stream_read(const uint4* p, uint4* sink, size_t n) {
    uint4 v{};
    const int idx=blockIdx.x*blockDim.x+threadIdx.x;
    for (size_t i=idx; i<n; i+=size_t(blockDim.x)*gridDim.x) {
        const auto a=p[i];
        v.x+=a.x; v.y+=a.y; v.z+=a.z; v.w+=a.w;
    }
    sink[idx]=v;
}

template<typename F>
static void measure(const char* label, size_t bytes, int count, F run) {
    cudaEvent_t begin{},end{};
    check(cudaEventCreate(&begin)); check(cudaEventCreate(&end));
    for (int i=0;i<3;++i) run();
    check(cudaDeviceSynchronize());
    std::vector<double> samples;
    for (int r=0;r<9;++r) {
        check(cudaEventRecord(begin));
        for (int i=0;i<count;++i) run();
        check(cudaEventRecord(end));
        check(cudaEventSynchronize(end));
        float ms=0;
        check(cudaEventElapsedTime(&ms,begin,end));
        samples.push_back(bytes*double(count)/ms/1e6);
    }
    check(cudaEventDestroy(begin)); check(cudaEventDestroy(end));
    std::sort(samples.begin(),samples.end());
    std::printf("%s bytes=%zu reps=%d median_GBs=%.4f lo=%.4f hi=%.4f\n",
                label,bytes,count,samples[4],samples[0],samples[8]);
}

int main(int argc, char** argv) {
    try {
        if (argc!=2) return 2;
        int dev=std::stoi(argv[1]);
        check(cudaSetDevice(dev));
        cudaDeviceProp p{};
        check(cudaGetDeviceProperties(&p,dev));
        int memclk=0;
        check(cudaDeviceGetAttribute(&memclk,cudaDevAttrMemoryClockRate,dev));
        std::printf("device=%d name=%s cc=%d.%d SM=%d L2=%d bus_bits=%d mem_kHz=%d peak_GBs=%.4f\n",
                    dev,p.name,p.major,p.minor,p.multiProcessorCount,p.l2CacheSize,p.memoryBusWidth,
                    memclk,2.*memclk*1e3*p.memoryBusWidth/8./1e9);
        constexpr size_t n=size_t(256)<<20, pin=size_t(64)<<20;
        uint4 *src=nullptr,*dst=nullptr,*host=nullptr;
        check(cudaMalloc(&src,n)); check(cudaMalloc(&dst,n)); check(cudaMallocHost(&host,pin));
        for (size_t i=0;i<pin/sizeof(uint4);++i) {
            auto j=static_cast<unsigned int>(i);
            host[i]=make_uint4(j,~j,j*1664525u+1013904223u,j^0xa6a6a6a6u);
        }
        for (size_t i=0;i<n;i+=pin) check(cudaMemcpy(src+i/sizeof(uint4),host,pin,cudaMemcpyHostToDevice));
        measure("read",n,48,[&]{stream_read<<<p.multiProcessorCount*12,256>>>(src,dst,n/sizeof(uint4));});
        measure("copy_rw",2*n,24,[&]{check(cudaMemcpyAsync(dst,src,n,cudaMemcpyDeviceToDevice));});
        measure("H2D_64M",pin,5,[&]{check(cudaMemcpyAsync(src,host,pin,cudaMemcpyHostToDevice));});
        measure("D2H_64M",pin,5,[&]{check(cudaMemcpyAsync(host,src,pin,cudaMemcpyDeviceToHost));});
        measure("H2D_page",49152,1024,[&]{check(cudaMemcpyAsync(src,host,49152,cudaMemcpyHostToDevice));});
        check(cudaFreeHost(host)); check(cudaFree(src)); check(cudaFree(dst));
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr,"%s\n",e.what());
        return 1;
    }
}
