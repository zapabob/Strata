// Opt-in conditional plans. The target alone may publish token IDs.
// Each branch assumes a verified prefix and ONE possible correction/bonus.
constexpr int recent_ids = 256;
constexpr int branch_width = 4;
constexpr int chain_size = 2*max_batch+1;
constexpr int plan_words = chain_size + max_batch*branch_width;
constexpr int verified_words = max_batch+3;
constexpr int adaptive_words = verified_words+4;
constexpr int draft_threads = 128;

struct DraftContext {
    const int* history;
    int pos, count;
    int suffix[1+2*max_batch];

    __device__ int back(int distance) const {
        if (distance<count) return suffix[count-1-distance];
        return history[(pos+count-1-distance)%recent_ids];
    }
};

__device__ inline int copy_proposal(const DraftContext& ctx, int minimum, int* tmp) {
    // Search only prior IDs in this request, including any hypothetical prefix.
    const int length = min(recent_ids,min(ctx.pos,recent_ids)+ctx.count);
    const int t = threadIdx.x;
    int key = 0;
    for (int lag=t+1; lag<length; lag+=draft_threads) {
        int n=0;
        while (n<12 && n+lag<length && ctx.back(n)==ctx.back(n+lag)) ++n;
        if (n>=minimum) key=max(key,n*recent_ids+recent_ids-lag);
    }
    tmp[t]=key;
    __syncthreads();
    for (int n=draft_threads/2; n; n/=2) {
        if (t<n) tmp[t]=max(tmp[t],tmp[t+n]);
        __syncthreads();
    }
    key=tmp[0];
    __syncthreads();
    return key ? ctx.back(recent_ids-1-key%recent_ids) : -1;
}

// Each lane reduces a vocabulary stripe. The learned unknown embedding keeps
// a context usable even when one or more IDs are outside the 1,024 classes.
__device__ inline int propose_open(DraftView w, DraftContext ctx, int* plan, int minimum, int eos) {
    __shared__ float features[32], scores[1025];
    __shared__ int tmp[draft_threads];
    __shared__ RankedId warp[draft_threads/32];
    int rank[branch_width+1];
    const int t=threadIdx.x;
    for (int j=t; j<plan_words; j+=draft_threads) plan[j]=j==2*max_batch ? 0 : -1;
    __syncthreads();
    int count=0;
    for (int step=0; step<max_batch; ++step) {
        if (ctx.pos<3-ctx.count) break;
        const int copy=copy_proposal(ctx,minimum,tmp);
        if (t<32) {
            float v=w.bias[t];
            for (int k=0; k<3; ++k) {
                const int idx=w.index[ctx.back(2-k)];
                const auto* e=w.embedding+16*(idx<0 ? w.count : idx);
                #pragma unroll
                for (int j=0; j<16; ++j) v=fmaf(w.hidden[t*48+k*16+j],e[j],v);
            }
            features[t]=isfinite(v) ? fmaxf(v,0.f) : v;
        }
        __syncthreads();
        bool bad=false;
        for (int i=t; i<=w.count; i+=draft_threads) {
            float v=w.offset[i];
            #pragma unroll
            for (int j=0; j<32; ++j) v=fmaf(w.head[i*32+j],features[j],v);
            bad |= !isfinite(v);
            scores[i]=v;
        }
        if (__syncthreads_or(bad)) break;
        // Retain a small set of possible seeds even when no candidate clears
        // the confidence threshold. Seeds never count toward offered/hits.
        // Unique ordered keys avoid repeated scans of the shared rank list.
        // Keep the same logits, tie order, and the learned abstention class.
        RankedId ceiling=~RankedId(0);
#pragma unroll
        for (int r=0; r<=branch_width; ++r) {
            RankedId best=0;
            for (int i=t; i<=w.count; i+=draft_threads) {
                const RankedId key=score_id(scores[i],i);
                if (key<ceiling) best=max(best,key);
            }
            ceiling=block_best<draft_threads/32>(best,warp);
            rank[r]=ranked_id(ceiling);
        }
        const int first=rank[0];
        const int guess=copy>=0 ? copy :
            (first>=0 && rank[1]>=0 && spec::julietta_confident(first,w.count,scores[first],scores[rank[1]])
             ? w.ids[first] : -1);
        if (!t) {
            int* out=plan+chain_size+step*branch_width;
            int used=0;
            if (copy>=0) out[used++]=copy;
            for (int i=0; i<=branch_width && used<branch_width; ++i) {
                const int k=rank[i];
                if (k>=0 && k<w.count && w.ids[k]!=copy) out[used++]=w.ids[k];
            }
            plan[2*step+1]=guess;
        }
        __syncthreads();
        if (guess<0) break;
        ctx.suffix[ctx.count++]=guess;
        ++count;
        if (guess==eos) break;
    }
    if (!t) plan[2*max_batch]=count;
    return count;
}

__global__ void start_open(DraftView w, const int* history, int pos, int token, int* plan,
                           int minimum, int eos) {
    DraftContext ctx{history,pos,1,{token}};
    propose_open(w,ctx,plan,minimum,eos);
}

__global__ void issue_branches(DraftView w, const int* history, int pos, int token,
                               const int* plan, int* branches, int minimum, int eos) {
    const int i=blockIdx.x;
    const int prefix=i/branch_width;
    const int seed=plan[chain_size+i];
    int* out=branches+i*plan_words;
    if (seed<0 || seed==eos) {
        if (!threadIdx.x) out[2*max_batch]=-1;
        return;
    }
    DraftContext ctx{history,pos,1,{token}};
    for (int j=0; j<prefix; ++j) ctx.suffix[ctx.count++]=plan[2*j+1];
    ctx.suffix[ctx.count++]=seed;
    propose_open(w,ctx,out,minimum,eos);
}

__device__ inline int matching_branch(const int* plan, const int* result, int keep) {
    // Require the entire earlier prefix, not just position and last ID.
    for (int i=0; i<keep-1; ++i)
        if (result[3+i]!=plan[2*i+1]) return -1;
    for (int k=(keep-1)*branch_width; k<keep*branch_width; ++k)
        if (result[2+keep]==plan[chain_size+k]) return k;
    return -1;
}

// Join the two streams before updating history. A miss computes a fresh plan
// from the actual IDs here, eliminating a separate host request for its length.
__global__ void resolve_open(DraftView w, int* history, int pos, int token, int n, const int* plan,
                             const int* branches, int* next, int* result, int minimum, int eos,
                             int limit) {
    const int t=threadIdx.x, keep=result[0];
    int* meta=result+verified_words;
    if (t<4) meta[t]=0;
    __syncthreads();
    if (keep<1 || keep>n) return;
    if (t<keep) history[(pos+t)%recent_ids]=t ? result[2+t] : token;
    const int winner=result[2+keep];
    if (!t && branches) {
        for (int i=0; i<n*branch_width; ++i)
            meta[2] += branches[i*plan_words+2*max_batch]>=0;
    }
    __syncthreads();
    if (winner==eos || keep>=limit) return;
    const int match=branches ? matching_branch(plan,result,keep) : -1;
    if (match>=0) {
        const auto* src=branches+match*plan_words;
        const int count=src[2*max_batch];
        if (count>=0) {
            for (int i=t; i<plan_words; i+=draft_threads) next[i]=src[i];
            if (!t) { meta[0]=count; meta[1]=1; meta[3]=match%branch_width+1; }
            return;
        }
    }
    DraftContext ctx{history,pos+keep,1,{winner}};
    const int length=propose_open(w,ctx,next,minimum,eos);
    if (!t) meta[0]=length;
}
