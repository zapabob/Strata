// Private to universal_gpu.cu. JTD1 is a hint. The target decides every ID.
using DraftView = spec::JuliettaDraft::View;
__global__ void propose_jtd(DraftView w, int a, int b, int c, int* choice, int step = 0,
                            const int* prior = nullptr) {
    if (prior) {
        // Final three IDs assuming all four candidates AND the bonus match.
        a=prior[5]; b=prior[7]; c=prior[9];
    }
    if (a<0 || b<0 || c<0) {
        if (!threadIdx.x) choice[2*step+1]=-1;
        return;
    }
    // Previous candidates live on device. An abstention terminates the chain.
    for (int i=0; i<step; ++i) {
        a=b; b=c; c=choice[2*i+1];
        if (c<0) {
            if (!threadIdx.x) choice[2*step+1]=-1;
            return;
        }
    }
    choice += 2*step;
    __shared__ float features[32], scores[1025];
    const int t = threadIdx.x;
    const int idx[] = {w.index[a], w.index[b], w.index[c]};
    if (idx[0]<0 || idx[1]<0 || idx[2]<0) {
        if (!t) choice[1] = -1;
        return;
    }
    if (t < 32) {
        float x = w.bias[t];
        for (int j = 0; j < 48; ++j)
            x = fmaf(w.hidden[t*48+j], w.embedding[16*idx[j/16]+j%16], x);
        features[t] = isfinite(x) ? fmaxf(x,0.f) : x;
    }
    __syncthreads();
    for (int i = t; i <= w.count; i += blockDim.x) {
        float v = w.offset[i];
        for (int j = 0; j < 32; ++j) v = fmaf(w.head[i*32+j],features[j],v);
        scores[i] = v;
    }
    __syncthreads();
    if (!t) {
        int best = -1;
        float x = -INFINITY, y = -INFINITY;
        for (int i = 0; i <= w.count; ++i) {
            float v = scores[i];
            if (!isfinite(v)) { choice[1] = -1; return; }
            if (v > x) { y = x; x = v; best = i; }
            else y = fmaxf(y,v);
        }
        choice[1] = spec::julietta_confident(best,w.count,x,y) ? w.ids[best] : -1;
    }
}

__device__ inline bool wins(const float* logits, int a, int b) {
    return logits[a] > logits[b] || (logits[a] == logits[b] && a < b);
}

__global__ void verify_greedy(const float* logits, int n, bool proposed, int* choice) {
    __shared__ int ids[256];
    const int t = threadIdx.x;
    int candidate = proposed ? choice[1] : -1;
    int best = candidate >= 0 ? candidate : 0;
    bool invalid = false;
    for (int i = t; i < n; i += 256) {
        invalid |= !isfinite(logits[i]);
        if (wins(logits,i,best)) best = i;
    }
    if (__syncthreads_or(invalid)) {
        if (!t) choice[0] = -1;
        return;
    }
    // Unanimous verification can omit the reduction. Misses retain the real winner.
    if (__syncthreads_and(best == candidate)) {
        if (!t) choice[0] = candidate;
        return;
    }
    ids[t] = best;
    for (int stride = 128; stride; stride /= 2) {
        __syncthreads();
        if (t < stride && wins(logits,ids[t+stride],ids[t])) ids[t] = ids[t+stride];
    }
    if (!t) choice[0] = ids[0];
}

// Unsigned monotone key for finite FP32 scores. +0 and -0 tie, then the
// smallest ID wins. Zero marks padding; all ones poisons a nonfinite target.
using RankedId = unsigned long long;
__device__ __forceinline__ RankedId score_id(float x, int id) {
    if (!isfinite(x)) return ~RankedId(0);
    const unsigned bits=x==0.f ? 0u : __float_as_uint(x);
    const unsigned ordered=bits&0x80000000u ? ~bits : bits^0x80000000u;
    return (RankedId(ordered)<<32) | ~unsigned(id);
}

__device__ __forceinline__ int ranked_id(RankedId key) {
    return !key || key==~RankedId(0) ? -1 : int(~unsigned(key));
}

__device__ __forceinline__ RankedId warp_best(RankedId key) {
#pragma unroll
    for(int offset=16;offset;offset>>=1) key=max(key,__shfl_xor_sync(0xffffffffu,key,offset));
    return key;
}

// Every lane receives the answer and may immediately reuse the same buffer.
template<int Warps>
__device__ __forceinline__ RankedId block_best(RankedId key,RankedId* warp) {
    const int t=threadIdx.x;
    key=warp_best(key);
    if (!(t&31)) warp[t/32]=key;
    __syncthreads();
    key=warp_best((t&31)<Warps ? warp[t&31] : 0ull);
    __syncthreads();
    return key;
}

constexpr int target_parts=128;
__global__ void top1_parts(const float* logits, int vocab, RankedId* partial) {
    __shared__ RankedId warp[8];
    const int row=blockIdx.y;
    RankedId best=0;
    for(int id=int(blockIdx.x)*256+threadIdx.x;id<vocab;id+=256*target_parts)
        best=max(best,score_id(logits[size_t(row)*vocab+id],id));
    best=block_best<8>(best,warp);
    if (!threadIdx.x) partial[row*target_parts+blockIdx.x]=best;
}

__global__ void top1_ids(const RankedId* partial, int* plan) {
    __shared__ RankedId warp[target_parts/32];
    const RankedId best=block_best<target_parts/32>(partial[blockIdx.x*target_parts+threadIdx.x],warp);
    if (!threadIdx.x) plan[2*blockIdx.x]=ranked_id(best);
}

inline void parallel_top1(const float* logits,int vocab,int rows,float* scratch,int* plan,
                          cudaStream_t stream) {
    // The completed transformer no longer uses its activation scratch. Each
    // row needs at least 256 float slots; the caller checks this guarantee.
    auto* partial=reinterpret_cast<RankedId*>(scratch);
    top1_parts<<<dim3(target_parts,rows),256,0,stream>>>(logits,vocab,partial);
    top1_ids<<<rows,target_parts,0,stream>>>(partial,plan);
}
