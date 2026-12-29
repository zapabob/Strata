// A plan interleaves target IDs (even slots) and GPU-only hypotheses (odd).
// Slot 9 predicts the bonus for conditional lookahead. It never commits itself.
__global__ void count_chain(int* plan) {
    int n = 0;
    while (n<max_batch && plan[2*n+1]>=0) ++n;
    plan[2*max_batch] = n;
}

__global__ void gather_q8(const uint8_t* table, size_t stride, int token, const int* plan,
                          int width, float* x) {
    const int row = blockIdx.y, j = blockIdx.x*blockDim.x + threadIdx.x;
    if (j>=width) return;
    const int id = row ? plan[2*row-1] : token;
    const auto* p = table+size_t(id)*stride+(j/32)*34;
    x[row*width+j] = __half2float(*reinterpret_cast<const __half*>(p)) *
                     static_cast<float>(static_cast<int8_t>(p[2+j%32]));
}

// Copy back only accepted IDs plus control information. An EOS or mismatch
// terminates the verified prefix even if later draft positions happen to match.
__global__ void commit_prefix(const int* plan, int n, int eos, int* out) {
    for (int j=0; j<max_batch+3; ++j) out[j]=0;
    for (int i=0; i<n; ++i) {
        const int actual=plan[2*i];
        if (actual<0) { out[0]=-1; return; }
        out[0]=i+1;
        out[3+i]=actual;
        const bool match=actual==plan[2*i+1];
        if (i+1<n && match) ++out[1];
        if (actual==eos || !match) break;
        if (i+1==max_batch) out[2]=1;
    }
}

// One CTA owns the bounded JTD1 state machine for one request. All 128
// threads agree on every transition. No persistent spin or reserved SM.
__device__ void monitor_jtd(DraftView w, int a, int b, int c, int* plan) {
    __shared__ float features[32], scores[1025];
    __shared__ RankedId warp[4];
    const int t = threadIdx.x;
    int count = 0;
    if (t < max_batch) plan[2*t+1] = -1;
    __syncthreads();
    for (; count < max_batch; ++count) {
        if (a < 0 || a >= w.vocab || b < 0 || b >= w.vocab || c < 0 || c >= w.vocab) break;
        const int ids[] = {w.index[a], w.index[b], w.index[c]};
        if (ids[0] < 0 || ids[1] < 0 || ids[2] < 0) break;
        if (t < 32) {
            float x = w.bias[t];
            for (int j = 0; j < 48; ++j)
                x = fmaf(w.hidden[t*48+j], w.embedding[16*ids[j/16]+j%16], x);
            features[t] = isfinite(x) ? fmaxf(0.f, x) : x;
        }
        __syncthreads();
        RankedId first = 0;
        for (int i = t; i <= w.count; i += 128) {
            float v = w.offset[i];
            for (int j = 0; j < 32; ++j) v = fmaf(w.head[32*i+j], features[j], v);
            scores[i] = v;
            first = max(first, score_id(v, i));
        }
        const int index = ranked_id(block_best<4>(first, warp));
        if (index < 0 || index == w.count) break;
        RankedId next = 0;
        for (int i = t; i <= w.count; i += 128)
            if (i != index) next = max(next, score_id(scores[i], i));
        const int second = ranked_id(block_best<4>(next, warp));
        if (second < 0 || !spec::julietta_confident(index, w.count, scores[index], scores[second])) break;
        a = b;
        b = c;
        c = w.ids[index];
        if (!t) plan[2*count+1] = c;
        __syncthreads();
    }
    if (!t) plan[2*max_batch] = count;
}

__global__ void propose_chain(DraftView w, int a, int b, int c, int* plan, const int* prior) {
    // A speculative successor assumes the entire prefix including the bonus.
    if (prior) { a = prior[5]; b = prior[7]; c = prior[9]; }
    monitor_jtd(w, a, b, c, plan);
}

// The verified packet already has a control word. Reuse its low bit for the
// seed hit and the upper bits for (length+1). A zero word publishes no plan.
// A correction, tile boundary or abstention rebuilds from confirmed IDs only.
__global__ void advance_jtd(DraftView w, int a, int b, int token, int n, int eos, int remaining,
                             int* result, int* next, bool ahead) {
    const int keep = result[0];
    __shared__ int matched;
    if (!threadIdx.x) matched = ahead && result[2] && keep == max_batch && keep == n;
    __syncthreads();
    if (keep <= 0 || keep > n || keep >= remaining || result[2+keep] == eos) {
        if (!threadIdx.x) result[2] = 0;
        return;
    }
    if (!matched) {
        for (int i = 0; i < keep; ++i) {
            a = b;
            b = token;
            token = result[3+i];
        }
        monitor_jtd(w, a, b, token, next);
    }
    if (!threadIdx.x) result[2] = 2 * (next[2*max_batch]+1) + matched;
}

struct DraftPipeline {
    bool monitor = false;
    size_t length_reads = 0, refreshed = 0;
    cudaStream_t prep = nullptr;
    cudaEvent_t ready[2]{}, start{}, issued{}, done{};
    int* buffers[2]{};
    int slot = 0;
    int minimum = 0, expected_length = 0;
    int* recent = nullptr;
    int* branches = nullptr;
    bool from_branch = false, using_branch = false;
    size_t seed_bytes = 0, branched = 0, correct_seed = 0, empty_seed = 0;
    size_t reuse_hits = 0, reuse_offered = 0, alternatives = 0;
    uint64_t generation = 0, expected_generation = 0;
    int64_t expected_pos = -1;
    int expected_id = -1;
    size_t launched = 0, reused = 0, timed = 0, response_bytes = 0;
    double intersect_ms = 0;
    DraftPipeline() = default;
    DraftPipeline(const DraftPipeline&) = delete;
    DraftPipeline& operator=(const DraftPipeline&) = delete;

    void init() {
        ck(cudaStreamCreateWithFlags(&prep,cudaStreamNonBlocking),"draft stream");
        for (auto& e : ready) ck(cudaEventCreate(&e),"draft ready");
        ck(cudaEventCreate(&start),"verify start");
        ck(cudaEventCreate(&issued),"draft start");
        ck(cudaEventCreate(&done),"verify end");
    }
    void invalidate() { ++generation; expected_pos=-1; }
    bool can_reuse(int64_t pos, int token) const {
        return (prep || minimum || monitor) && expected_pos>=0 && expected_generation==generation && expected_pos==pos && expected_id==token;
    }
    ~DraftPipeline() {
        for (auto e : {ready[0],ready[1],start,issued,done})
            if (e && cudaEventDestroy(e)!=cudaSuccess) std::fprintf(stderr,"draft event release failed\n");
        if (prep && cudaStreamDestroy(prep)!=cudaSuccess) std::fprintf(stderr,"draft stream release failed\n");
    }

    void generate(DraftView w, int a, int b, int c, int index, const int* previous, cudaStream_t main) {
        const auto s = prep ? prep : main;
        if (monitor) {
            propose_chain<<<1,128,0,s>>>(w,a,b,c,buffers[index],previous);
        } else {
            for (int i=0; i<max_batch; ++i)
                propose_jtd<<<1,128,0,s>>>(w,a,b,c,buffers[index],i,previous);
            count_chain<<<1,1,0,s>>>(buffers[index]);
        }
        ck(cudaGetLastError(),"JTD1 chain");
        if (prep) ck(cudaEventRecord(ready[index],s),"publish JTD1 plan");
    }

    // Intersection of CUDA event intervals is an upper bound on kernel overlap.
    void measure(int index) {
        const auto status = cudaEventQuery(ready[index]);
        if (status==cudaErrorNotReady) return;
        ck(status,"query lookahead");
        float a=0, b=0, end=0;
        ck(cudaEventElapsedTime(&a,start,issued),"draft offset");
        ck(cudaEventElapsedTime(&b,start,ready[index]),"draft end");
        ck(cudaEventElapsedTime(&end,start,done),"verify interval");
        intersect_ms += std::max(0.f,std::min(end,b)-std::max(0.f,a));
        ++timed;
    }
};
