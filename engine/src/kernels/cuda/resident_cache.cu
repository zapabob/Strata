#include "strata/kv/resident_cuda.hpp"

#include <cuda_fp16.h>
#include <cuda_runtime.h>
#include <math_constants.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace strata::kv {
namespace {

constexpr int D = SR_DIM, B = SR_BLOCK, W = SR_PAGES, S = SR_SINK;
constexpr int R = SR_SPARSE, L = SR_LOCAL, C = SR_CAP;
constexpr int Threads = 256, Warp = 32, Warps = Threads / Warp;
constexpr int Part = 32, Parts = SR_HOT / Part, Tile = 256;
constexpr int PromptRows = 128;
static_assert(S + R + L == W && D == Threads && D % Warp == 0);
static_assert(sizeof(__half) == 2 && sizeof(int8_t) == 1);

void check(cudaError_t e, const char* op) {
    if (e != cudaSuccess) throw std::runtime_error(std::string("resident KV ") + op + ": " + cudaGetErrorString(e));
}
void launched(const char* op) { check(cudaGetLastError(), op); }

struct DeviceData {
    int heads, group, blocks, stride;
    bool window;
    unsigned long long* runs;
    __half *key, *value;
    int8_t *low, *high;
    float *lo_s, *hi_s;
    int8_t *cold_k, *cold_v;
    float *ck_s, *cv_s;
    float *open_k, *scores, *query, *partial, *tile, *norm;
    int *page, *rank;
    unsigned *age;
    unsigned long long* transfers;
    int* invalid;
    int* fetch;
};

__device__ __forceinline__ float warp_max(float v) {
#pragma unroll
    for (int offset = 16; offset; offset /= 2)
        v = fmaxf(v, __shfl_xor_sync(0xffffffffu, v, offset));
    return v;
}

__device__ __forceinline__ float warp_sum(float v) {
#pragma unroll
    for (int offset = 16; offset; offset /= 2)
        v += __shfl_xor_sync(0xffffffffu, v, offset);
    return v;
}

__device__ __forceinline__ float max_abs(float x, float* part) {
    const int lane = threadIdx.x % Warp;
    const float a = warp_max(fabsf(x));
    if (lane == 0) part[threadIdx.x / Warp] = a;
    __syncthreads();
    return warp_max(lane < Warps ? part[lane] : 0.f);
}

__device__ __forceinline__ int recent_slot(int id) { return S + R + (id - S) % (L - 1); }
__device__ __forceinline__ int slot_for(int id, int tail, bool warm) {
    if (id < S) return id;
    if (id == tail) return W - 1;
    if (id > tail - L) return recent_slot(id);
    if (warm && id > tail - L - R) return S + (id - S) % R;
    return -1;
}

__device__ __forceinline__ float checked_input(DeviceData d, float x) {
    if (isfinite(x) && fabsf(x) <= 65504.f) return x;
    atomicExch(d.invalid, 1);
    return 0.f;
}

// Close full pages only. The previous open page retains its exact post-RoPE
// float components even though the inference slab stores half values.
__global__ void close_boxes(DeviceData d, const float* k, int first, int start) {
    const int b = first + blockIdx.x, h = blockIdx.y, i = threadIdx.x;
    float low = CUDART_INF_F, high = -CUDART_INF_F;
#pragma unroll
    for (int r = 0; r < B; ++r) {
        const int p = b * B + r;
        float x = p < start ? d.open_k[(h * B + r) * D + i]
                            : k[(size_t(p - start) * d.heads + h) * D + i];
        x = checked_input(d, x);
        low = fminf(low, x); high = fmaxf(high, x);
    }
    __shared__ float a[Warps], z[Warps];
    constexpr float gain = static_cast<float>(1.000001 / 127.0);
    const float s0 = fmaxf(1e-30f, max_abs(low, a) * gain);
    const float s1 = fmaxf(1e-30f, max_abs(high, z) * gain);
    const int p = h * d.blocks + b;
    if (!i) { d.lo_s[p] = s0; d.hi_s[p] = s1; }
    d.low[p * D + i] = static_cast<int8_t>(__float2int_rd(__fdiv_rn(low, s0)));
    d.high[p * D + i] = static_cast<int8_t>(__float2int_ru(__fdiv_rn(high, s1)));
}

// If this append crosses a page boundary, preserve the previous tail before
// the new open page overwrites its slot. Sinks are never relocated.
__global__ void roll_tail(DeviceData d, int old, int tail, unsigned step) {
    const int h = blockIdx.x, j = slot_for(old, tail, false);
    if (j < S || j == W - 1) return;
    const int from = (h * W + W - 1) * B * D, to = (h * W + j) * B * D;
    for (int i = threadIdx.x; i < B * D; i += Threads) {
        d.key[to + i] = d.key[from + i];
        d.value[to + i] = d.value[from + i];
    }
    if (!threadIdx.x) { d.page[h * W + j] = old; d.age[h * W + j] = step; }
}

__global__ void install_rows(DeviceData d, const float* k, const float* v, int start,
                             int tail, unsigned step, bool warm) {
    const int h = blockIdx.y, i = threadIdx.x, pos = start + blockIdx.x, b = pos / B;
    // A full 256K seed at 64 KV heads spans 2^32 elements.
    const size_t row = (size_t(blockIdx.x) * d.heads + h) * D + i;
    const float x = checked_input(d, k[row]), y = checked_input(d, v[row]);
    __shared__ float a[Warps], z[Warps];
    const float sk = fmaxf(1e-7f, __fdiv_rn(max_abs(x,a),127.f));
    const float sv = fmaxf(1e-7f, __fdiv_rn(max_abs(y,z),127.f));
    const size_t cold = size_t(h) * d.blocks * B + pos;
    if (!i) { d.ck_s[cold] = sk; d.cv_s[cold] = sv; }
    d.cold_k[cold * D + i] = static_cast<int8_t>(__float2int_rn(x * __frcp_rn(sk)));
    d.cold_v[cold * D + i] = static_cast<int8_t>(__float2int_rn(y * __frcp_rn(sv)));
    if (b == tail) d.open_k[(h * B + pos % B) * D + i] = x;
    const int j = slot_for(b, tail, warm);
    if (j < 0) return;
    const int off = ((h * W + j) * B + pos % B) * D + i;
    d.key[off] = __float2half_rn(x);
    d.value[off] = __float2half_rn(y);
    if (!(pos % B) && !i) { d.page[h * W + j] = b; d.age[h * W + j] = step; }
}

__global__ void box_scores(DeviceData d, int first) {
    const int b = first + blockIdx.x, h = blockIdx.y, lane = threadIdx.x % Warp;
    const int p = h * d.blocks + b, warp = threadIdx.x / Warp;
    const float ls = d.lo_s[p], hs = d.hi_s[p];
    float best = -CUDART_INF_F;
    for (int head = warp; head < d.group; head += Warps) {
        const float* q = d.query + (h * d.group + head) * D;
        float dot = 0.f;
#pragma unroll
        for (int i = lane; i < D; i += Warp) {
            const float x = checked_input(d, q[i]);
            const float lo = d.low[p * D + i] * ls, hi = d.high[p * D + i] * hs;
            dot = fmaf(.5f * x, lo + hi, dot);
            dot = fmaf(.125f * fabsf(x), hi - lo, dot);
        }
        best = fmaxf(best, warp_sum(dot));
    }
    __shared__ float chunk[Warps];
    if (!lane) chunk[warp] = best;
    __syncthreads();
    if (!warp) {
        const float mx = warp_max(lane < Warps ? chunk[lane] : -CUDART_INF_F);
        if (!lane) d.scores[h * d.stride + (d.window ? int(blockIdx.x) : b)] = mx;
    }
}

// A monotone packed key permits deterministic ties (smaller logical page
// wins) even for negative scores. Signed zeros must compare equal.
__device__ __forceinline__ unsigned long long ordered(float x, int b) {
    unsigned u = __float_as_uint(x == 0.f ? 0.f : x);
    u = (u & 0x80000000u) ? ~u : (u ^ 0x80000000u);
    return (static_cast<unsigned long long>(u) << 32) | ~static_cast<unsigned>(b);
}

// Sort 256 keys per tile. Keep 128 per tile so even ties through rank 112
// survive the pairwise merges. No atomics or unspecified tie order in top-k.
using Key = unsigned long long;
constexpr int Keep = Threads / 2;
static_assert(R <= Keep && SR_PROBES == Threads);

__device__ __forceinline__ Key exchange(Key key, int stride, bool desc, Key* scratch) {
    const int i = threadIdx.x;
    Key peer;
    if (stride < Warp) peer = __shfl_xor_sync(0xffffffffu,key,stride);
    else {
        scratch[i] = key;
        __syncthreads();
        peer = scratch[i ^ stride];
        __syncthreads();
    }
    return ((i & stride) == 0) == desc ? (key > peer ? key : peer) : (key < peer ? key : peer);
}

__global__ void sort_tiles(DeviceData d, int first, int count, int groups, bool successor) {
    const int i = threadIdx.x, h = blockIdx.y, x = blockIdx.x * Threads + i;
    const float* scores = d.scores + h * d.stride + (d.window ? 0 : first);
    Key key = 0;
    if (x < count) {
        float score = scores[x];
        if (successor && x > 0) score = fmaxf(score, nextafterf(scores[x-1], -CUDART_INF_F));
        key = ordered(score,first+x);
    }
    __shared__ Key scratch[Threads];
#pragma unroll
    for (int size=2; size<=Threads; size*=2) {
#pragma unroll
        for (int stride=size/2; stride>0; stride/=2)
            key = exchange(key,stride,(i & size)==0,scratch);
    }
    if (i < Keep) d.runs[(h*groups + blockIdx.x)*Keep + i] = key;
}

__global__ void merge_tiles(DeviceData d, int groups, int distance) {
    const int left = blockIdx.x * (distance*2), right = left + distance;
    if (right >= groups) return;
    const int i = threadIdx.x, base = blockIdx.y * groups;
    // Concatenate the descending left run and reversed right run to form
    // a bitonic sequence. Both inputs are read before overwriting the left.
    Key key = i < Keep ? d.runs[(base+left)*Keep+i] : d.runs[(base+right)*Keep+Threads-1-i];
    __shared__ Key scratch[Threads];
#pragma unroll
    for (int stride=Keep; stride>0; stride/=2) key = exchange(key,stride,true,scratch);
    if (i < Keep) d.runs[(base+left)*Keep+i] = key;
}

__global__ void choose_pages(DeviceData d, int count, int groups, unsigned step) {
    const int h=blockIdx.x, i=threadIdx.x, selected=min(R,count);
    const int base = h*W + S;
    __shared__ int order[R], protect[R], hit[R], incoming[C];
    __shared__ unsigned age[R];
    if (i < C) { d.fetch[h*C+i]=-1; incoming[i]=-1; }
    if (i < R) {
        order[i] = i < selected ? int(~unsigned(d.runs[h*groups*Keep+i])) : -1;
        d.rank[h*R+i] = order[i];
        age[i] = d.age[base+i];
        hit[i] = 0;
    }
    __syncthreads();
    if (i < R) {
        const int b = d.page[base+i];
        int k=0;
        while (k < selected && order[k] != b) ++k;
        protect[i] = k != selected;
        if (k != selected) { hit[k] = 1; d.age[base+i] = step; }
    }
    __syncthreads();
    // Missing pages are inserted in score order. Exclude *all* hits from
    // replacement, including hits beyond the transfer budget.
    if (i < selected && !hit[i]) {
        int rank=0;
        for (int k=0;k<i;++k) rank += !hit[k];
        if (rank<C) incoming[rank]=order[i];
    }
    __syncthreads();
    if (i < R && !protect[i]) {
        int rank=0;
        for (int k=0;k<R;++k)
            rank += !protect[k] && (age[k] < age[i] || (age[k] == age[i] && k<i));
        if (rank < C && incoming[rank] >= 0) {
            d.page[base+i]=incoming[rank];
            d.age[base+i]=step;
            d.fetch[h*C+rank]=base+i;
            atomicAdd(d.transfers,1ULL);
        }
    }
}

__global__ void retrieve(DeviceData d) {
    const int h = blockIdx.y, j = d.fetch[h * C + blockIdx.x];
    if (j < 0) return;
    const int b = d.page[j];
    const size_t src = (size_t(h) * d.blocks + b) * B + blockIdx.z;
    const int dst = (j * B + blockIdx.z) * D + threadIdx.x;
    d.key[dst] = __float2half_rn(d.cold_k[src * D + threadIdx.x] * d.ck_s[src]);
    d.value[dst] = __float2half_rn(d.cold_v[src * D + threadIdx.x] * d.cv_s[src]);
}

// One warp owns all coordinates of a query. Partitioning decode into fixed
// intervals exposes enough independent work even for a single token.
struct Softmax {
    float m, z, v[D / Warp];

    __device__ void begin() {
        m = -CUDART_INF_F;
        z = 0.f;
#pragma unroll
        for (int i = 0; i < D / Warp; ++i) v[i] = 0.f;
    }

    template<class T>
    __device__ void consume(const float* query, const T* k, const T* value) {
        const int lane = threadIdx.x % Warp;
        float dot = 0.f;
#pragma unroll
        for (int j = 0; j < D / Warp; ++j)
            dot = fmaf(query[j], static_cast<float>(k[j * Warp + lane]), dot);
        const float x = warp_sum(dot) * (1.f / 16.f); // D=256
        const float nm = fmaxf(m,x);
        const float a = expf(m - nm), b = expf(x - nm);
        z = fmaf(z, a, b);
#pragma unroll
        for (int j = 0; j < D / Warp; ++j)
            v[j] = fmaf(v[j], a, b * static_cast<float>(value[j * Warp + lane]));
        m = nm;
    }
};

__global__ void decode_parts(DeviceData d, int length, const float* q) {
    const int head = blockIdx.y, h = head / d.group, lane = threadIdx.x % Warp;
    const int part = blockIdx.x * Warps + threadIdx.x / Warp;
    float query[D / Warp];
#pragma unroll
    for (int i = 0; i < D / Warp; ++i) query[i] = checked_input(d, q[head * D + i * Warp + lane]);
    Softmax sm;
    sm.begin();
    for (int row = part * Part; row < (part + 1) * Part; ++row) {
        const int page = d.page[h * W + row / B];
        if (page < 0 || page * B + row % B >= length) continue;
        const int off = (h * SR_HOT + row) * D;
        sm.consume(query,d.key + off,d.value + off);
    }
    float* dst = d.partial + (head * Parts + part) * (D + 2);
#pragma unroll
    for (int i = 0; i < D / Warp; ++i) dst[i * Warp + lane] = sm.v[i];
    if (lane == 0) { dst[D] = sm.m; dst[D+1] = sm.z; }
}

__global__ void merge_parts(DeviceData d, float* out) {
    const int head = blockIdx.x, i = threadIdx.x;
    const float* start = d.partial + head * Parts * (D + 2);
    __shared__ float gain[Parts];
    if (i < Parts) {
        float hi = -CUDART_INF_F;
        for (int j = 0; j < Parts; ++j) hi = fmaxf(hi, start[j*(D+2) + D]);
        gain[i] = expf(start[i*(D+2) + D] - hi);
    }
    __syncthreads();
    float acc = 0.f, z = 0.f;
    for (int j = 0; j < Parts; ++j) {
        const float* tile = start + j*(D+2);
        acc = fmaf(gain[j],tile[i],acc);
        z = fmaf(gain[j],tile[D+1],z);
    }
    out[head * D + i] = acc / z;
}

// Read each cold row once per prompt panel, independently of the number of
// query heads. Only this fixed tile is mapped back into device workspace.
__global__ void read_prefix(DeviceData d, int from) {
    const int h = blockIdx.y, i = threadIdx.x;
    const int offset = (blockIdx.x * d.heads + h) * D + i;
    const size_t row = size_t(h) * d.blocks * B + from + blockIdx.x;
    d.tile[offset] = d.cold_k[row * D + i] * d.ck_s[row];
    d.tile[Tile * d.heads * D + offset] = d.cold_v[row * D + i] * d.cv_s[row];
}

__global__ void prompt_tile(DeviceData d, const float* q, const float* k, const float* v, float* out,
                            int n, int count, bool first, bool causal) {
    const int head = blockIdx.y, h = head / d.group, lane = threadIdx.x % Warp;
    const int t = blockIdx.x * Warps + threadIdx.x / Warp;
    if (t >= n) return;
    const int row = t * (d.heads * d.group) + head;
    float query[D / Warp];
    Softmax sm;
    sm.begin();
    if (!first) {
        sm.m = d.norm[2 * row];
        sm.z = d.norm[2 * row + 1];
    }
#pragma unroll
    for (int i = 0; i < D / Warp; ++i) {
        const int j = row * D + i * Warp + lane;
        query[i] = checked_input(d,q[j]);
        if (!first) sm.v[i] = out[j];
    }
    const int stop = causal ? t + 1 : count;
    for (int j = 0; j < stop; ++j) {
        const int offset = (j * d.heads + h) * D;
        sm.consume(query,k + offset,v + offset);
    }
    if (!lane) { d.norm[2 * row] = sm.m; d.norm[2 * row + 1] = sm.z; }
#pragma unroll
    for (int i = 0; i < D / Warp; ++i) out[row * D + i * Warp + lane] = causal ? sm.v[i] / sm.z : sm.v[i];
}

struct Arena {
    char* base = nullptr;
    size_t used = 0;
    template<class T> T* get(size_t count) {
        used = (used + 127) & ~size_t(127);
        auto p = base ? reinterpret_cast<T*>(base + used) : nullptr;
        used += sizeof(T) * count;
        return p;
    }
};

template<class T> void copy_to(std::vector<T>& v, const void* dev, size_t n) {
    v.resize(n);
    check(cudaMemcpy(v.data(), dev, n * sizeof(T), cudaMemcpyDeviceToHost), "snapshot");
}

} // namespace

struct ResidentCache::Impl {
    sr_geometry shape{};
    sr_memory plan{};
    cudaStream_t main{}, bg{};
    cudaEvent_t frozen{}, ready{};
    void *device{}, *pinned{}, *mapped{};
    size_t bytes{};
    DeviceData d{};
    int length{}, predictions{}, last_prediction = -1;
    int gpu{};
    uint64_t prompt_reads{}, index_reads{}, host_bytes{};
    uint32_t last_first{}, last_count{};
    bool successor{}, pending{};

    void configure(sr_geometry g, ProbePolicy policy) {
        if (sr_plan(g, &plan) != SR_OK) throw std::invalid_argument("unsupported resident KV geometry");
        if (policy != ProbePolicy::AllBounds && policy != ProbePolicy::Rotate256)
            throw std::invalid_argument("unsupported resident KV probe policy");
        shape = g;
        d.window = policy == ProbePolicy::Rotate256;
        d.stride = d.window ? int(SR_PROBES) : int(plan.blocks);
        host_bytes = plan.pinned_bytes + (d.window ? plan.index_bytes : 0);
    }

    size_t layout(char* storage) {
        const size_t heads = shape.kv_heads, queries = shape.query_heads, pages = d.window ? 0 : heads * plan.blocks;
        Arena a{storage};
        d.heads = int(heads); d.group = int(queries / heads); d.blocks = int(plan.blocks);
        d.key = a.get<__half>(heads * SR_HOT * D);
        d.value = a.get<__half>(heads * SR_HOT * D);
        d.low = a.get<int8_t>(pages * D);
        d.high = a.get<int8_t>(pages * D);
        d.lo_s = a.get<float>(pages);
        d.hi_s = a.get<float>(pages);
        d.open_k = a.get<float>(heads * B * D);
        d.scores = a.get<float>(heads * d.stride);
        d.page = a.get<int>(heads * W);
        d.rank = a.get<int>(heads * R);
        d.age = a.get<unsigned>(heads * W);
        d.fetch = a.get<int>(heads * C);
        d.query = a.get<float>(queries * D);
        d.transfers = a.get<unsigned long long>(1);
        d.invalid = a.get<int>(1);
        d.norm = a.get<float>(queries * PromptRows * 2);
        // Prompt and decode share a foreground stream and cannot overlap.
        d.tile = d.partial = a.get<float>(std::max(queries * Parts * (D + 2), heads * Tile * 2 * D));
        // Sorting runs occupy at most (16384/2) keys per KV head. Prediction
        // starts after attention and its ready event orders the next use.
        static_assert(SR_MAX_CONTEXT / B / 2 * sizeof(Key) <= Tile * 2 * D * sizeof(float));
        d.runs = reinterpret_cast<Key*>(d.tile);
        return a.used;
    }

    void init(sr_geometry g, cudaStream_t st, bool cofetch, ProbePolicy policy) {
        configure(g, policy);
        main = st; successor = cofetch;
        check(cudaGetDevice(&gpu), "device");
        int capable = 0;
        check(cudaDeviceGetAttribute(&capable, cudaDevAttrCanMapHostMemory, gpu), "mapping capability");
        if (!capable) throw std::runtime_error("resident KV needs mapped host memory");
        check(cudaStreamCreateWithFlags(&bg, cudaStreamNonBlocking), "prediction stream");
        check(cudaEventCreateWithFlags(&frozen,cudaEventDisableTiming), "snapshot event");
        check(cudaEventCreateWithFlags(&ready,cudaEventDisableTiming), "ready event");
        bytes = layout(nullptr);
        check(cudaMalloc(&device, bytes), "device arena");
        layout(static_cast<char*>(device));
        check(cudaHostAlloc(&pinned, size_t(host_bytes), cudaHostAllocMapped), "host history");
        check(cudaHostGetDevicePointer(&mapped, pinned, 0), "host mapping");
        const auto rows = size_t(plan.blocks) * shape.kv_heads * B;
        d.cold_k = static_cast<int8_t*>(mapped);
        d.cold_v = d.cold_k + rows * D;
        d.ck_s = reinterpret_cast<float*>(d.cold_v + rows * D);
        d.cv_s = d.ck_s + rows;
        if (d.window) {
            d.low = reinterpret_cast<int8_t*>(d.cv_s + rows);
            d.high = d.low + rows / B * D;
            d.lo_s = reinterpret_cast<float*>(d.high + rows / B * D);
            d.hi_s = d.lo_s + rows / B;
        }
    }

    ~Impl() {
        // Pending zero-copy reads must finish before either address space is freed.
        if (!device && !pinned && !bg && !ready && !frozen) return;
        int prev = gpu;
        cudaGetDevice(&prev);
        if (prev != gpu) cudaSetDevice(gpu);
        if (device) cudaStreamSynchronize(main);
        if (bg) cudaStreamSynchronize(bg);
        if (ready) cudaEventDestroy(ready);
        if (frozen) cudaEventDestroy(frozen);
        if (bg) cudaStreamDestroy(bg);
        if (device) cudaFree(device);
        if (pinned) {
            std::memset(pinned, 0, size_t(host_bytes));
            cudaFreeHost(pinned);
        }
        if (prev != gpu) cudaSetDevice(prev);
    }

    void wait() {
        if (pending) {
            check(cudaStreamWaitEvent(main, ready, 0), "wait for lookahead");
            pending = false;
        }
    }

    void validate(const float* k, const float* v, int count) const {
        if (!k || !v || count <= 0 || count > int(shape.context) - length)
            throw std::invalid_argument("invalid resident KV append length or pointer");
    }

    void write(const float* k, const float* v, int count, bool warm) {
        validate(k,v,count);
        wait();
        const int tail = (length + count - 1) / B;
        const int old = length ? (length - 1) / B : -1;
        const int first = std::max(0,old);
        if (tail > first) {
            close_boxes<<<dim3(tail - first,d.heads),Threads,0,main>>>(d,k,first,length);
            launched("close index");
        }
        if (tail > old && old >= S) {
            roll_tail<<<d.heads,Threads,0,main>>>(d,old,tail,predictions);
            launched("move local page");
        }
        install_rows<<<dim3(count,d.heads),Threads,0,main>>>(d,k,v,length,tail,predictions,warm);
        launched("append rows");
        length += count;
    }

    void sync() {
        wait();
        check(cudaStreamSynchronize(main), "synchronize");
        int fault = 0;
        check(cudaMemcpy(&fault,d.invalid,sizeof(fault),cudaMemcpyDeviceToHost),"status");
        if (fault) throw std::runtime_error(fault == 1 ? "nonfinite or out-of-range resident input" :
                                                        "invalid page mapping");
    }
};

size_t ResidentCache::required_device_bytes(sr_geometry shape, ProbePolicy policy) {
    Impl spec;
    spec.configure(shape,policy);
    return spec.layout(nullptr);
}

ResidentCache::ResidentCache(sr_geometry shape,cudaStream_t st,bool cofetch,ProbePolicy policy)
    : p_(std::make_unique<Impl>()) {
    p_->init(shape, st, cofetch, policy);
    reset();
}
ResidentCache::~ResidentCache() = default;
unsigned ResidentCache::size() const noexcept { return static_cast<unsigned>(p_->length); }
void ResidentCache::wait() { p_->wait(); }

void ResidentCache::enqueue_status(int* pinned) {
    if (!pinned) throw std::invalid_argument("missing resident status buffer");
    auto& x=*p_;
    x.wait();
    check(cudaMemcpyAsync(pinned,x.d.invalid,sizeof(int),cudaMemcpyDeviceToHost,x.main),"read status");
}

void ResidentCache::reset() {
    auto& x = *p_;
    x.wait();
    check(cudaMemsetAsync(x.device,0,x.bytes,x.main),"clear arena");
    check(cudaMemsetAsync(x.d.page,0xff,x.d.heads * W * sizeof(int),x.main),"clear pages");
    check(cudaMemsetAsync(x.d.rank,0xff,x.d.heads * R * sizeof(int),x.main),"clear ranks");
    x.predictions = x.length = 0;
    x.prompt_reads = x.index_reads = 0;
    x.last_first = x.last_count = 0;
    x.last_prediction = -1;
}

void ResidentCache::purge() {
    auto& x = *p_;
    reset();
    check(cudaStreamSynchronize(x.main),"purge resident cache");
    std::memset(x.pinned,0,size_t(x.host_bytes));
}

void ResidentCache::seed(const float* k, const float* v, int n) {
    if (p_->length) throw std::logic_error("reset before replacing a resident history");
    p_->write(k,v,n,true);
}
void ResidentCache::extend(const float* k, const float* v, int n) { p_->write(k,v,n,false); }
void ResidentCache::append(const float* k, const float* v) { p_->write(k,v,1,false); }

void ResidentCache::attend(const float* q, float* out) {
    auto& x = *p_;
    if (!q || !out || x.length <= 0 || x.last_prediction == x.length)
        throw std::logic_error("attention needs a committed row before next-step prediction");
    x.wait();
    decode_parts<<<dim3(Parts / Warps,x.shape.query_heads),Threads,0,x.main>>>(x.d,x.length,q);
    launched("decode partitions");
    merge_parts<<<x.shape.query_heads,Threads,0,x.main>>>(x.d,out);
    launched("decode merge");
}

void ResidentCache::predict(const float* q) {
    auto& x = *p_;
    if (!q || x.length <= 0 || x.last_prediction == x.length)
        throw std::logic_error("lookahead needs a new query");
    x.wait();
    check(cudaMemcpyAsync(x.d.query,q,x.shape.query_heads * D * sizeof(float),cudaMemcpyDeviceToDevice,x.main),
          "freeze query");
    check(cudaEventRecord(x.frozen,x.main), "record query");
    check(cudaStreamWaitEvent(x.bg,x.frozen,0), "consume query");
    const int end = (x.length - 1) / B - L + 1;
    if (end > S) {
        x.last_first = S; x.last_count = unsigned(end-S);
        if (x.d.window) {
            if (sr_window(x.length,x.predictions+1,&x.last_first,&x.last_count) != SR_OK)
                throw std::logic_error("invalid probe window");
            x.index_reads += uint64_t(x.last_count)*x.d.heads*2*(D+sizeof(float));
        }
        const int n=int(x.last_count), first=int(x.last_first), groups=(n+Threads-1)/Threads;
        box_scores<<<dim3(n,x.d.heads),Threads,0,x.bg>>>(x.d,first);
        launched("box scores");
        sort_tiles<<<dim3(groups,x.d.heads),Threads,0,x.bg>>>(x.d,first,n,groups,x.successor);
        launched("sort pages");
        for (int stride=1;stride<groups;stride*=2) {
            const int pairs = (groups+stride*2-1)/(stride*2);
            merge_tiles<<<dim3(pairs,x.d.heads),Threads,0,x.bg>>>(x.d,groups,stride);
            launched("merge pages");
        }
        choose_pages<<<x.d.heads,Threads,0,x.bg>>>(x.d,n,groups,x.predictions+1);
        launched("choose cold pages");
        retrieve<<<dim3(C,x.d.heads,B),Threads,0,x.bg>>>(x.d);
        launched("fetch pages");
    }
    check(cudaEventRecord(x.ready,x.bg),"publish pages");
    x.pending = true;
    ++x.predictions;
    x.last_prediction = x.length;
}

void ResidentCache::prompt(const float* q,const float* k,const float* v,int n,float* out) {
    auto& x = *p_;
    x.validate(k,v,n);
    if (!q || !out || n > PromptRows) throw std::invalid_argument("invalid prompt panel");
    x.wait();
    const dim3 grid((n+Warps-1)/Warps, x.shape.query_heads);
    for (int b = 0; b < x.length; b += Tile) {
        const int count = std::min(Tile, x.length-b);
        read_prefix<<<dim3(count,x.d.heads),Threads,0,x.main>>>(x.d,b);
        launched("read cold prefix");
        prompt_tile<<<grid,Threads,0,x.main>>>(x.d,q,x.d.tile,x.d.tile + Tile*x.d.heads*D,
                                                out,n,count,b==0,false);
        launched("prompt history");
    }
    prompt_tile<<<grid,Threads,0,x.main>>>(x.d,q,k,v,out,n,n,x.length==0,true);
    launched("causal prompt panel");
    x.prompt_reads += uint64_t(x.length)*x.d.heads;
}

ResidentMetrics ResidentCache::metrics() {
    auto& x = *p_;
    x.sync();
    ResidentMetrics r{};
    r.payload = x.plan;
    r.device_bytes = x.bytes;
    r.host_bytes = x.host_bytes;
    r.index_reads = x.index_reads;
    check(cudaMemcpy(&r.fetch_blocks,x.d.transfers,sizeof(r.fetch_blocks),cudaMemcpyDeviceToHost),"fetch count");
    r.length = unsigned(x.length);
    r.rounds = unsigned(x.predictions);
    const uint64_t row = 2 * (D + sizeof(float));
    r.fetched_bytes = (r.fetch_blocks*B + x.prompt_reads)*row + x.index_reads;
    r.written_bytes = uint64_t(x.length)*x.d.heads*row;
    if (x.d.window && x.length) r.written_bytes += uint64_t((x.length-1)/B)*x.d.heads*row;
    return r;
}

ResidentSnapshot ResidentCache::snapshot(bool payload) {
    auto& x = *p_;
    x.sync();
    ResidentSnapshot s;
    const size_t heads=x.shape.kv_heads, pages=heads*x.plan.blocks, rows=pages*B;
    copy_to(s.pages,x.d.page,heads*W);
    copy_to(s.ranked,x.d.rank,heads*R);
    copy_to(s.last,x.d.age,heads*W);
    if (!x.d.window) copy_to(s.scores,x.d.scores,pages);
    else {
        s.scores.resize(pages);
        if (x.last_count)
            check(cudaMemcpy2D(s.scores.data()+x.last_first,x.plan.blocks*sizeof(float),
                               x.d.scores,x.d.stride*sizeof(float),x.last_count*sizeof(float),heads,
                               cudaMemcpyDeviceToHost),"snapshot active scores");
    }
    if (payload) {
        if (!x.d.window) {
            copy_to(s.low,x.d.low,pages*D); copy_to(s.high,x.d.high,pages*D);
            copy_to(s.low_scale,x.d.lo_s,pages); copy_to(s.high_scale,x.d.hi_s,pages);
        } else {
            const auto lo = static_cast<const int8_t*>(x.pinned)+x.plan.pinned_bytes;
            const auto hi = lo+pages*D;
            const auto ls = reinterpret_cast<const float*>(hi+pages*D);
            s.low.resize(pages*D); s.high.resize(pages*D);
            s.low_scale.resize(pages); s.high_scale.resize(pages);
            const size_t n = x.length ? (x.length-1)/B : 0;
            for(size_t h=0; h<heads; ++h) {
                const size_t p=h*x.plan.blocks;
                std::copy_n(lo+p*D,n*D,s.low.data()+p*D);
                std::copy_n(hi+p*D,n*D,s.high.data()+p*D);
                std::copy_n(ls+p,n,s.low_scale.data()+p);
                std::copy_n(ls+pages+p,n,s.high_scale.data()+p);
            }
        }
        copy_to(s.hot_keys,x.d.key,heads*SR_HOT*D);
        copy_to(s.hot_values,x.d.value,heads*SR_HOT*D);
        // Never export unfilled rows or host bytes left over from a reset.
        s.keys.resize(rows*D); s.values.resize(rows*D);
        s.key_scale.resize(rows); s.value_scale.resize(rows);
        const auto k = static_cast<const int8_t*>(x.pinned);
        const auto v = k + rows*D;
        const auto sk = reinterpret_cast<const float*>(v+rows*D);
        const auto sv = sk+rows;
        for (size_t h=0; h<heads; ++h) {
            const size_t pos = h * x.plan.blocks * B;
            std::copy_n(k+pos*D,size_t(x.length)*D,s.keys.data()+pos*D);
            std::copy_n(v+pos*D,size_t(x.length)*D,s.values.data()+pos*D);
            std::copy_n(sk+pos,x.length,s.key_scale.data()+pos);
            std::copy_n(sv+pos,x.length,s.value_scale.data()+pos);
        }
    }
    return s;
}

} // namespace strata::kv
