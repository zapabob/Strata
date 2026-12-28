#pragma once
#include "muse_qk.cuh"
#include <cuda_fp16.h>
#include <cstdint>
#if defined(__CUDACC__) && !defined(__HIPCC__)
namespace strata::muse_glimmer {
namespace {
// Some mixed IQ4_XS files keep selected dense projections in Q6_K.
// The 256 weights share a binary16 scale and sixteen signed group scales.
template<int Tile>
__global__ void k_muse_q6k(const uint8_t* weights, const float* x, float* y, int cols) {
    extern __shared__ float sh[];
    const int t=int(threadIdx.x);
    const int ip=t/128, group=(t/32)%4, lane=t%32;
    const int nb=cols/256;
    const auto* row=weights+size_t(blockIdx.x)*nb*210;
    x+=size_t(blockIdx.y)*Tile*cols;
    float sum[Tile]{};
    for (int b=0;b<nb;++b) {
        const auto* block=row+b*210;
        const int lo=(block[64*ip+32*(group%2)+lane]>>(4*(group/2)))&15;
        const int hi=(block[128+32*ip+lane]>>(2*group))&3;
        const float scale=__half2float(*reinterpret_cast<const __half*>(block+208))*
                          float(static_cast<int8_t>(block[192+t/16]));
        const float value=scale*float(lo+16*hi-32);
#pragma unroll
        for (int r=0;r<Tile;++r) sum[r]+=value*x[r*cols+256*b+t];
    }
#pragma unroll
    for (int r=0;r<Tile;++r) {
        // Separate scratch regions for the original 256-way reduction trees.
        const float v=block_sum(sum[r],sh+r*256);
        if (!t) y[(size_t(blockIdx.y)*Tile+r)*gridDim.x+blockIdx.x]=v;
    }
}
}
}
#endif
