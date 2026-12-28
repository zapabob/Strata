// Fuse the residual update with the next RMSNorm. Keep the native 256-thread
// reduction, sequential warp totals and precise fmaf semantics.
__global__ void add_and_norm(float* x, const float* delta, float* y, const float* norm,
                             int width, float residual_scale, float eps, bool add_one) {
    const int row=blockIdx.x*width;
    const int t=threadIdx.x;
    __shared__ float total[8];
    float sum=0.f;
    for (int j=t; j<width; j+=256) {
        float v=x[row+j];
        if (delta) {
            v=fmaf(residual_scale,delta[row+j],v);
            x[row+j]=v;
        }
        sum=fmaf(v,v,sum);
    }
    #pragma unroll
    for (int i=16; i; i>>=1) sum+=__shfl_down_sync(0xffffffff,sum,i);
    if (!(t&31)) total[t/32]=sum;
    __syncthreads();
    if (!t) {
        float all=0.f;
        #pragma unroll
        for (int i=0; i<8; ++i) all+=total[i];
        total[0]=rsqrtf(all/float(width)+eps);
    }
    __syncthreads();
    const float inv=total[0];
    for (int j=t; j<width; j+=256)
        y[row+j]=x[row+j]*inv*(add_one ? 1.f+norm[j] : norm[j]);
}

// Shared weights for the small dense-Q8_0 verifier. Keep one warp per row,
// lane order, FP32 accumulator and reduction tree identical to native GEMV.
struct Q8Projection {
    const uint8_t* bytes;
    float* out;
    int rows;
};

template<int Tile,int Columns=0>
__global__ void project_q8_tiles(const float* __restrict__ x, Q8Projection a,
                                Q8Projection b, Q8Projection c, int width, int n) {
    int row = blockIdx.x*4 + (threadIdx.x>>5);
    const int lane = threadIdx.x & 31;
    Q8Projection p = a;
    if (row>=a.rows) {
        row -= a.rows;
        p = b;
        if (row>=b.rows) {
            row -= b.rows;
            p = c;
        }
    }
    if (row>=p.rows) return;
    const int start = blockIdx.y*Tile;
    const int blocks = Columns ? Columns/32 : width/32;
    const auto* w = p.bytes+size_t(row)*blocks*34;
    float sums[Tile] = {};
    #pragma unroll
    for (int j=0; j<blocks; ++j) {
        const uint8_t* block = w+j*34;
        const float d = __half2float(*reinterpret_cast<const __half*>(block));
        const float weight = d*static_cast<float>(static_cast<int8_t>(__ldg(block+2+lane)));
        #pragma unroll
        for (int t=0; t<Tile; ++t) {
            if (start+t<n) sums[t] = fmaf(weight,x[(start+t)*width+j*32+lane],sums[t]);
        }
    }
    #pragma unroll
    for (int t=0; t<Tile; ++t) {
        if (start+t>=n) break;
        #pragma unroll
        for (int offset=16; offset; offset>>=1)
            sums[t] += __shfl_down_sync(0xffffffff,sums[t],offset);
        if (!lane) p.out[(start+t)*p.rows+row] = sums[t];
    }
}

inline void project_q8_rows(cudaStream_t stream, const float* x, int width, int n,
                            Q8Projection a, Q8Projection b={}, Q8Projection c={}) {
    const int blocks = (a.rows+b.rows+c.rows+3)/4;
    if (n==1 && width==576) project_q8_tiles<1,576><<<blocks,128,0,stream>>>(x,a,b,c,width,n);
    else if (n==1 && width==1536) project_q8_tiles<1,1536><<<blocks,128,0,stream>>>(x,a,b,c,width,n);
    else if (n==1) project_q8_tiles<1><<<blocks,128,0,stream>>>(x,a,b,c,width,n);
    else if (n==2 && width==576) project_q8_tiles<2,576><<<blocks,128,0,stream>>>(x,a,b,c,width,n);
    else if (n==2 && width==1536) project_q8_tiles<2,1536><<<blocks,128,0,stream>>>(x,a,b,c,width,n);
    else if (n==2) project_q8_tiles<2><<<blocks,128,0,stream>>>(x,a,b,c,width,n);
    else if (n<=4) project_q8_tiles<4><<<blocks,128,0,stream>>>(x,a,b,c,width,n);
    else project_q8_tiles<8><<<dim3(blocks,(n+7)/8),128,0,stream>>>(x,a,b,c,width,n);
    ck(cudaGetLastError(),"Julietta shared projection");
}
