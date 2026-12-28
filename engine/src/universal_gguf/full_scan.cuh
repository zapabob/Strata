// Private to universal_gpu.cu. One contiguous [post-RoPE K | V] row per token.
constexpr int tile_rows = 64;
constexpr int max_batch = 5;
constexpr int fast_prefill = 16;
struct HostRows {
    std::vector<std::shared_ptr<__half>> pages;
    size_t rows = 0, stride = 0, locked_pages = 0, mirrored = 0;
    size_t offset = 0;
    __half* hot = nullptr;  // owned by Impl, reused only in the target stream
    size_t size() const { return rows*stride; }
    size_t capacity() const { return pages.size()*stride*tile_rows; }
    const __half& operator[](size_t i) const {
        return pages[i/(stride*tile_rows)].get()[i%(stride*tile_rows)];
    }
};
struct ScanState {
    size_t pinned = 0, hot_pages = 0, hot_read = 0, cold_read = 0;
    int log_factor = 0;
    size_t slab_elements = 0, page_count = 0, table_bytes = 0;
    std::vector<__half*> pool, ordered;
    __half** device_order = nullptr;
    int* device_pos = nullptr;
    size_t graph_calls = 0, graph_builds = 0;
    __half* tile = nullptr;
    float *state = nullptr, *audit_pairs = nullptr;
    size_t workspace = 0, h2d = 0, d2h = 0, checked = 0, calls = 0;
    double worst = 0, midpoint_error = 0;
    bool audit = false;
};

__global__ void pack_scan_kv(const float* k, const float* v, __half* dst, int width) {
    const int j = blockIdx.x*blockDim.x + threadIdx.x;
    if (j>=width) return;
    const int i = blockIdx.y;
    dst[2*i*width+j] = __float2half(k[i*width+j]);
    dst[(2*i+1)*width+j] = __float2half(v[i*width+j]);
}

__device__ __forceinline__ void scan_page(const float* q, const __half* tile, float* state, float* out,
                          int heads, int kv, int d, int rows, float scale, bool first, bool last) {
    const int h = blockIdx.x, t = threadIdx.x, lane = t % 32;
    const int offset = h / (heads / kv) * d, width = kv * d;
    // All queries end in the last page. Exclude future rows of the draft.
    const int query = blockIdx.y;
    q += query*heads*d;
    out += query*heads*d;
    if (last) rows -= static_cast<int>(gridDim.y)-1-query;
    float* sums = state + (query*heads+h) * (d + 2);
    __shared__ float weights[tile_rows], factor, denom;
    // Each warp computes one score. No score vector survives the tile.
    for (int r = t / 32; r < rows; r += blockDim.x / 32) {
        float dot = 0;
        for (int j = lane; j < d; j += 32)
            dot = fmaf(q[h*d+j], __half2float(tile[2*r*width+offset+j]), dot);
        for (int i = 16; i; i /= 2) dot += __shfl_down_sync(0xffffffff, dot, i);
        if (!lane) weights[r] = dot * scale;
    }
    __syncthreads();
    if (!t) {
        float m = first ? weights[0] : sums[d];
        for (int i = 0; i < rows; ++i) m = fmaxf(m, weights[i]);
        factor = first ? 0.f : expf(sums[d] - m);
        sums[d] = m;
    }
    __syncthreads();
    if (t < rows) weights[t] = expf(weights[t] - sums[d]);
    __syncthreads();
    if (!t) {
        float z = first ? 0.f : sums[d+1] * factor;
        for (int i = 0; i < rows; ++i) z += weights[i];
        denom = sums[d+1] = z;
    }
    __syncthreads();
    if (t < d) {
        float x = first ? 0.f : sums[t] * factor;
        for (int i = 0; i < rows; ++i)
            x = fmaf(weights[i], __half2float(tile[(2*i+1)*width+offset+t]), x);
        if (last) out[h*d+t] = x / denom;
        else sums[t] = x;
    }
}

__global__ void scan_tile(const float* q, const __half* tile, float* state, float* out,
                          int heads, int kv, int d, int rows, float scale, bool first, bool last) {
    scan_page(q,tile,state,out,heads,kv,d,rows,scale,first,last);
}

#include "log_page_budget.hpp"

__global__ void set_scan_position(int* device_pos, int pos) { *device_pos = pos; }

__global__ void pack_resident(const float* k, const float* v, __half* const* order,
                              const int* where, size_t offset, int width) {
    const int j = blockIdx.x*blockDim.x + threadIdx.x;
    if (j>=width) return;
    const int pos = *where;
    auto* dst = order[pos/tile_rows]+offset+(pos%tile_rows+blockIdx.y)*2*width;
    dst[j] = __float2half(k[blockIdx.y*width+j]);
    dst[width+j] = __float2half(v[blockIdx.y*width+j]);
}

__global__ void scan_resident(const float* q, __half* const* order, const int* where, size_t offset,
                              float* state, float* out, int heads, int kv, int d, float scale) {
    const int pos = *where;
    const int last = pos/tile_rows;
    for (int i=0; i<=last; ++i) {
        const int count = i==last ? pos%tile_rows+static_cast<int>(gridDim.y) : tile_rows;
        scan_page(q,order[i]+offset,state,out,heads,kv,d,count,scale,i==0,i==last);
        __syncthreads();
    }
}

// Keep (m, z, weighted V) live across all hot pages. The maximum can be
// reduced in parallel. The sum and each value lane must retain row order.
__global__ void scan_resident64(const float* q, __half* const* order, const int* where,
                                size_t offset, float* out, int heads, int kv, float scale) {
    const int pos=*where, h=blockIdx.x, t=threadIdx.x, lane=t&31;
    const int query=blockIdx.y, last=pos/tile_rows, width=kv*64;
    const int base=h/(heads/kv)*64, row=(query*heads+h)*64;
    const float q0=q[row+lane], q1=q[row+32+lane];
    __shared__ float weights[tile_rows], peak, shrink, denom;
    float value=0.f;
    for (int i=0; i<=last; ++i) {
        const int rows=i==last ? pos%tile_rows+query+1 : tile_rows;
        const auto* tile=order[i]+offset+base;
        #pragma unroll 4
        for (int r=t/32; r<tile_rows; r+=4) {
            float dot=-INFINITY;
            if (r<rows) {
                const auto* k=tile+2*r*width+lane;
                dot=fmaf(q0,__half2float(k[0]),0.f);
                dot=fmaf(q1,__half2float(k[32]),dot);
                #pragma unroll
                for (int j=16; j; j/=2) dot+=__shfl_down_sync(0xffffffff,dot,j);
                dot*=scale;
            }
            if (!lane) weights[r]=dot;
        }
        __syncthreads();
        if (t<32) {
            float m=fmaxf(weights[t],weights[t+32]);
            #pragma unroll
            for (int j=16; j; j/=2) m=fmaxf(m,__shfl_down_sync(0xffffffff,m,j));
            if (!t) {
                if (i) m=fmaxf(m,peak);
                shrink=i ? expf(peak-m) : 0.f;
                peak=m;
            }
        }
        __syncthreads();
        if (t<rows) weights[t]=expf(weights[t]-peak);
        __syncthreads();
        if (t<64) {
            if (i) value*=shrink;
            #pragma unroll 8
            for (int r=0; r<rows; ++r)
                value=fmaf(weights[r],__half2float(tile[(2*r+1)*width+t]),value);
        } else if (t==64) {
            float z=i ? denom*shrink : 0.f;
            #pragma unroll 8
            for (int r=0; r<rows; ++r) z+=weights[r];
            denom=z;
        }
        __syncthreads();
    }
    if (t<64) out[row+t]=value/denom;
}

// Independent dense two-pass softmax on the same stored half rows.
inline void audit_scan(ScanState& s, const HostRows& history, const float* query,
                       const float* output, int heads, int kv, int d, float scale, cudaStream_t stream, size_t visible) {
    std::vector<float> q(heads*d), y(heads*d);
    ck(cudaMemcpyAsync(q.data(), query, q.size()*sizeof(float), cudaMemcpyDeviceToHost, stream), "audit q");
    ck(cudaMemcpyAsync(y.data(), output, y.size()*sizeof(float), cudaMemcpyDeviceToHost, stream), "audit y");
    ck(cudaStreamSynchronize(stream), "audit sync");
    const size_t w = kv*d;
    std::vector<double> logits(visible), acc(d);
    for (int h = 0; h < heads; ++h) {
        const size_t base = h/(heads/kv)*d;
        for (size_t r = 0; r < logits.size(); ++r) {
            double dot = 0;
            for (int j = 0; j < d; ++j)
                dot += double(q[h*d+j]) * __half2float(history[2*r*w+base+j]);
            logits[r] = dot*scale;
        }
        const double m = *std::max_element(logits.begin(), logits.end());
        double z = 0;
        std::fill(acc.begin(), acc.end(), 0.);
        for (size_t r = 0; r < logits.size(); ++r) {
            const double a = std::exp(logits[r]-m);
            z += a;
            for (int j = 0; j < d; ++j)
                acc[j] += a * __half2float(history[(2*r+1)*w+base+j]);
        }
        for (int j = 0; j < d; ++j) {
            const double diff = std::abs(acc[j]/z-y[h*d+j]);
            if (!std::isfinite(diff)) throw std::runtime_error("nonfinite scan audit");
            s.worst = std::max(diff, s.worst);
            ++s.checked;
        }
        // Diagnostic only. Retain both endpoints and even rows, reconstruct
        // interior odd post-RoPE K and V by linear interpolation.
        if (visible<3) continue;
        const auto component = [&](size_t r, size_t col) -> double {
            auto at = [&](size_t i) { return double(__half2float(history[2*i*w+base+col])); };
            return r%2 && r+1<visible ? 0.5*(at(r-1)+at(r+1)) : at(r);
        };
        for (size_t r=1; r+1<visible; r+=2) logits[r]=0.5*(logits[r-1]+logits[r+1]);
        const double peak=*std::max_element(logits.begin(),logits.end());
        double total=0;
        std::vector<double> approx(d);
        for (size_t r=0; r<visible; ++r) {
            const double weight=std::exp(logits[r]-peak);
            total+=weight;
            for (int j=0; j<d; ++j) approx[j]+=weight*component(r,w+j);
        }
        for (int j=0; j<d; ++j)
            s.midpoint_error=std::max(s.midpoint_error,std::abs(acc[j]/z-approx[j]/total));
    }
}

inline void full_scan(ScanState& s, HostRows& history, const float* q,
                      const float* k, const float* v, float* output, int heads, int kv, int d,
                      size_t pos, float scale, cudaStream_t stream, int batch = 1) {
    if (batch<1 || batch>fast_prefill || pos%tile_rows+batch>tile_rows)
        throw std::invalid_argument("scan block crosses page boundary");
    const size_t w = kv*d, stride = 2*w, bytes = stride*sizeof(__half);
    if (history.rows != pos) throw std::runtime_error("full scan needs consecutive positions");
    history.stride = stride;
    const size_t page = pos/tile_rows;
    if (page == history.pages.size()) {
        // Bound page-locked RAM across layers. Overflow pages use ordinary RAM.
        constexpr size_t limit = 32u << 20;
        if (s.pinned + bytes*tile_rows <= limit) {
            __half* p = nullptr;
            ck(cudaMallocHost(&p,bytes*tile_rows),"pinned KV");
            history.pages.push_back(std::shared_ptr<__half>(p, [](__half* ptr){
                if (cudaFreeHost(ptr)!=cudaSuccess) std::fprintf(stderr,"KV page release failed\n");
            }));
            ++history.locked_pages;
            s.pinned += bytes*tile_rows;
        } else {
            history.pages.push_back(std::shared_ptr<__half>(new __half[stride*tile_rows],std::default_delete<__half[]>()));
        }
    }
    history.rows += batch;
    const size_t column = pos%tile_rows;
    const size_t hot = s.log_factor ? s.ordered.size() : s.hot_pages;
    auto hot_tile = [&](size_t i) {
        if (s.log_factor) return s.ordered.at(i+hot-page-1)+history.offset;
        return history.hot + (i%hot)*tile_rows*stride;
    };
    auto* current = hot ? hot_tile(page)+column*stride : s.tile;
    if (hot || batch>max_batch) {
        pack_scan_kv<<<dim3((w+255)/256,batch),256,0,stream>>>(k,v,current,static_cast<int>(w));
    } else {
        for (int i=0; i<batch; ++i) {
            auto* dst = current+i*stride;
            cuda::kv_store_f16(k+i*w, v+i*w, dst, dst+w, kv, d, d, 1, 0, stream);
        }
    }
    ck(cudaGetLastError(),"pack KV");
    // Only a completed page can be evicted. A speculative completion can be
    // rolled back inside this same page. The next completion replaces its copy.
    const bool seal = column+batch==tile_rows;
    if (!hot || s.audit || seal) {
        const size_t start = hot && !s.audit ? 0 : column;
        const size_t n = column+batch-start;
        const auto* src = hot ? hot_tile(page)+start*stride : current;
        ck(cudaMemcpyAsync(history.pages[page].get()+start*stride,src,bytes*n,
                           cudaMemcpyDeviceToHost,stream),"append KV");
        if (page>=history.locked_pages) ck(cudaStreamSynchronize(stream),"host KV visible");
        s.d2h += bytes*n;
        history.mirrored = history.rows;
    }
    for (size_t i = 0; i <= page; ++i) {
        const int count = static_cast<int>(i==page ? column+batch : tile_rows);
        const __half* src = s.tile;
        if (page-i<hot) {
            src = hot_tile(i);
            ++s.hot_read;
        } else {
            if (history.mirrored<i*tile_rows+count) throw std::logic_error("unsealed cold page");
            ck(cudaMemcpyAsync(s.tile,history.pages[i].get(),bytes*count,
                               cudaMemcpyHostToDevice,stream),"scan KV");
            s.h2d += bytes*count;
            ++s.cold_read;
        }
        scan_tile<<<dim3(heads,batch),128,0,stream>>>(q,src,s.state,output,heads,kv,d,count,
                                                     scale,i==0,i==page);
        ck(cudaGetLastError(),"scan tile");
    }
    s.calls += batch;
    if (s.audit) {
        for (int i=0; i<batch; ++i)
            audit_scan(s,history,q+i*heads*d,output+i*heads*d,heads,kv,d,scale,stream,pos+i+1);
    }
}
