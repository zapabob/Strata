// Standalone FP64 product. Compile without fast math or a production dequantizer.
#include <cuda_runtime.h>
#include "fp64_dense_device.hpp"
#include "../../../engine/tests/muse_glimmer/fp64_weight.hpp"
#include <iostream>

namespace dense_audit {
namespace {
void gpu_check(cudaError_t status, const char* operation) {
    if (status != cudaSuccess)
        throw std::runtime_error(std::string(operation) + ": " + cudaGetErrorString(status));
}
template<class T> struct Buffer {
    T* data = nullptr;
    explicit Buffer(size_t count) {
        gpu_check(cudaMalloc(reinterpret_cast<void**>(&data), count * sizeof(T)), "allocate audit tile");
    }
    ~Buffer() { if (data) cudaFree(data); }
    Buffer(const Buffer&) = delete;
    Buffer& operator=(const Buffer&) = delete;
};

constexpr int threads = 256, lanes = 4;
constexpr size_t weight_capacity = size_t(tile_rows) * (max_input / threads) * 210;

// One thread per coordinate within a 256-element GGUF block. A block of
// threads covers one weight row and up to four independent input vectors.
template<unsigned Type, int Bytes>
__global__ void dot(const uint8_t* weights, const double* x, double* output, int n, int cols) {
    __shared__ double sums[lanes][threads];
    const int j = int(threadIdx.x);
    const int first = int(blockIdx.y) * lanes;
    const int blocks = cols / threads;
    const uint8_t* row = weights + size_t(blockIdx.x) * blocks * Bytes;
    double acc[lanes]{};
    for (int b = 0; b < blocks; ++b) {
        const double a = muse_audit::scalar(Type, row + b * Bytes, j);
        #pragma unroll
        for (int i = 0; i < lanes; ++i)
            if (first + i < n)
                acc[i] = __fma_rn(a, x[(first+i)*cols + b*threads + j], acc[i]);
    }
    #pragma unroll
    for (int i = 0; i < lanes; ++i) sums[i][j] = acc[i];
    for (int stride = threads / 2; stride; stride /= 2) {
        __syncthreads();
        if (j < stride) {
            #pragma unroll
            for (int i = 0; i < lanes; ++i)
                sums[i][j] = __dadd_rn(sums[i][j], sums[i][j+stride]);
        }
    }
    if (j == 0)
        for (int i = 0; i < lanes && first + i < n; ++i)
            output[(first+i)*gridDim.x + blockIdx.x] = sums[i][0];
}
} // namespace

struct Device::Storage {
    Buffer<uint8_t> weights{weight_capacity};
    Buffer<double> input{size_t(max_rows)*max_input};
    Buffer<double> output{size_t(max_rows)*tile_rows};
    int n = 0, cols = 0;
};

Device::Device(int gpu) {
    gpu_check(cudaSetDevice(gpu), "select audit GPU");
    cudaDeviceProp props{};
    int driver = 0, runtime = 0;
    char pci[32]{};
    gpu_check(cudaGetDeviceProperties(&props, gpu), "query audit device");
    gpu_check(cudaDeviceGetPCIBusId(pci, int(sizeof pci), gpu), "query PCI");
    gpu_check(cudaDriverGetVersion(&driver), "query driver API");
    gpu_check(cudaRuntimeGetVersion(&runtime), "query runtime");
    std::cout << "gpu=" << gpu << " name=" << props.name << " pci=" << pci << " sm=" << props.major
              << props.minor << " cuda_headers=" << CUDART_VERSION << " runtime=" << runtime
              << " driver_api=" << driver << " device_buffer_bytes="
              << weight_capacity + size_t(max_rows)*(max_input + tile_rows)*sizeof(double) << std::endl;
    state_ = std::make_unique<Storage>();
    gpu_check(cudaMemcpyToSymbol(muse_audit::gpu_iq4, muse_audit::iq4, sizeof(muse_audit::iq4)), "IQ4 grid");
    gpu_check(cudaMemcpyToSymbol(muse_audit::gpu_grid, muse_audit::grid, sizeof(muse_audit::grid)), "IQ3 grid");
}
Device::~Device() = default;

void Device::input(const Batch& x) {
    require(x.rows > 0 && x.rows <= max_rows && x.cols > 0 && x.cols <= max_input &&
            x.cols % threads == 0 && x.data.size() == size_t(x.rows)*x.cols, "product input shape");
    finite(x.data, "product input");
    state_->n = x.rows;
    state_->cols = x.cols;
    gpu_check(cudaMemcpy(state_->input.data, x.data.data(), x.data.size()*sizeof(double),
                         cudaMemcpyHostToDevice), "FP64 input");
}
void Device::tile(unsigned type, std::span<const uint8_t> packed, int offset, int rows, Batch& out) {
    auto& s = *state_;
    const auto kind = muse_audit::format(type);
    require(s.n > 0 && kind.width == threads && rows > 0 && rows <= tile_rows &&
            out.rows == s.n && offset >= 0 && offset <= out.cols-rows &&
            packed.size() == size_t(rows)*(s.cols/threads)*kind.bytes && packed.size() <= weight_capacity,
            "projection tile shape");
    gpu_check(cudaMemcpy(s.weights.data, packed.data(), packed.size(), cudaMemcpyHostToDevice), "packed tile");
    const dim3 grid(unsigned(rows), unsigned((s.n+lanes-1)/lanes));
    switch (type) {
    case 12: dot<12,144><<<grid,threads>>>(s.weights.data,s.input.data,s.output.data,s.n,s.cols); break;
    case 13: dot<13,176><<<grid,threads>>>(s.weights.data,s.input.data,s.output.data,s.n,s.cols); break;
    case 14: dot<14,210><<<grid,threads>>>(s.weights.data,s.input.data,s.output.data,s.n,s.cols); break;
    case 21: dot<21,110><<<grid,threads>>>(s.weights.data,s.input.data,s.output.data,s.n,s.cols); break;
    case 23: dot<23,136><<<grid,threads>>>(s.weights.data,s.input.data,s.output.data,s.n,s.cols); break;
    default: throw std::runtime_error("unsupported dense projection");
    }
    gpu_check(cudaGetLastError(), "FP64 matvec");
    gpu_check(cudaMemcpy2D(out.data.data()+offset, size_t(out.cols)*sizeof(double),
                           s.output.data, size_t(rows)*sizeof(double), size_t(rows)*sizeof(double),
                           s.n, cudaMemcpyDeviceToHost), "FP64 output");
}

void Device::self_test() {
    // Nonuniform scales and codes. Powers of two make each sample dot exactly
    // representable, independent of the host/device reduction order.
    Batch x(5, 512);
    for (size_t i = 0; i < x.data.size(); ++i) x.data[i] = double(int(i % 97)-48) / 64;
    input(x);
    for (unsigned type : {12u, 13u, 14u, 21u, 23u}) {
        const auto f = muse_audit::format(type);
        const size_t stride = 2*f.bytes;
        std::vector<uint8_t> bytes(3*stride);
        for (size_t j = 0; j < bytes.size(); ++j) bytes[j] = uint8_t(37*j + 9);
        for (int b = 0; b < 6; ++b) {
            uint8_t* block = bytes.data()+b*f.bytes;
            const int shift = type == 14 ? 208 : 0;
            block[shift] = 0;
            block[shift+1] = uint8_t(b % 2 ? 188 : 56);
            if (type == 12 || type == 13) { block[2] = 0; block[3] = 48; }
        }
        Batch out(5, 7);
        std::fill(out.data.begin(), out.data.end(), -1.0);
        tile(type, bytes, 2, 3, out);
        for (int r = 0; r < x.rows; ++r) {
            require(out[r][1] == -1 && out[r][5] == -1, "tile wrote outside requested output");
            for (int c = 0; c < 3; ++c) {
                double expected = 0;
                for (int j = 0; j < x.cols; ++j)
                    expected += x[r][j] * muse_audit::at(f, bytes.data()+c*stride, j);
                require(out[r][2+c] == expected, "FP64 tile self-test mismatch for " + std::string(f.name));
            }
        }
    }
    std::cout << "PASS FP64 tiled GPU products, five formats, 75 dots, tail lane and row bounds" << std::endl;
}
} // namespace dense_audit
