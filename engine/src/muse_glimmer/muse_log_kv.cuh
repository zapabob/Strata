// Members of CudaModel. All offsets except the physical KV address are
// absolute. Historical FP32 rows never undergo a second RoPE or quantization.
static constexpr int kMusePage=256;
int log_factor_=0;
int64_t first_hot_=0;
std::vector<std::vector<float>> cold_;
float* stage_kv_=nullptr;
float2* tile_state_=nullptr;
uint64_t kv_up_=0,kv_down_=0,spills_=0,kv_moves_=0;

void init_log_cache(const PlacementOptions* placement) {
    if (!placement || !placement->log_pages) return;
#if defined(__CUDACC__) && !defined(__HIPCC__) && !defined(STRATA_USE_HIP)
    const auto& g=cfg_.g;
    if (placement->log_pages<1 || placement->log_pages>64 || placement->vram_only ||
        !index_.empty() || !placement->qsa_path.empty() ||
        !placement->julietta_draft.empty() || !placement->julietta_layer0.empty() ||
        history_enabled_ || placement->engram || !placement->engram_corr.empty() ||
        std::getenv("STRATA_MUSE_DFLASH2_FILE") || std::getenv("STRATA_MUSE_ENGRAM_CORR_FILE") ||
        !attn_scores_ || cfg_.sliding_window!=2048 || g.n_head!=32 || g.n_head_kv!=2 ||
        g.head_dim!=128 || g.n_expert>1 || batch_<2 || batch_>int(kMaxPrefillRows))
        throw std::invalid_argument("Muse log KV requires dense 32Q/2KV D128 CUDA batch, window 2048, no QSA or verification");
    log_factor_=placement->log_pages;
    cold_.resize(kv_.size());
    stage_kv_=alloc(size_t(2)*2048*g.n_head_kv*g.head_dim);
    tile_state_=static_cast<float2*>(alloc_bytes(sizeof(float2)*batch_*g.n_head));
    std::fprintf(stderr,"CUDA %d Muse logarithmic KV factor=%d page=%d full history FP32\n",
                 dev_,log_factor_,kMusePage);
#else
    throw std::invalid_argument("Muse log KV requires native CUDA");
#endif
}

// Keep one full sliding window, a complete batch, and one page of eviction
// slack. The 13 full layers keep every evicted row on the host. The other
// 39 layers can never see a row older than the model's own window.
void reserve_log(int64_t end) {
    if (end-first_hot_<=cap_) return;
    const auto& g=cfg_.g;
    const int64_t rows=pos_-first_hot_;
    const int64_t prefix=(end+kMusePage-1)/kMusePage;
    const int64_t pages=int64_t(std::ceil(log_factor_*std::log2(1.+double(prefix)/log_factor_)));
    const int64_t floor=(cfg_.sliding_window+int64_t(kMaxPrefillRows)+2*kMusePage-1)/kMusePage;
    const int64_t budget=kMusePage*std::max(floor,pages);
    const int64_t need=end-first_hot_;
    const int64_t want=std::min(budget,std::max(need,cap_*2));
    const int64_t drop=need<=want ? 0 : ((need-want+kMusePage-1)/kMusePage)*kMusePage;
    if (drop>rows || rows<0 || (drop && rows-drop<cfg_.sliding_window) || need-drop>want)
        throw std::logic_error("invalid chronological Muse page eviction");
    const size_t stride=size_t(2*g.n_head_kv*g.head_dim);
    graphs_.clear();
    cuda_check(cudaDeviceSynchronize(),"KV page transition");
    for (int64_t l=first_;l<last_;++l) {
        if (drop && full_attention_layer(g,l)) {
            auto& store=cold_.at(size_t(l));
            const size_t base=size_t(first_hot_)*stride;
            if (store.size()!=base) throw std::logic_error("nonconsecutive Muse host KV");
            store.resize(base+size_t(drop)*stride);
            const size_t bytes=size_t(drop)*stride*sizeof(float);
            cuda_check(cudaMemcpy(store.data()+base,kv_[l],bytes,cudaMemcpyDeviceToHost),"archive FP32 KV");
            kv_down_+=bytes;
        }
        DevPtr fresh(alloc_raw(size_t(want)*stride));
        if (rows>drop) {
            const size_t bytes=size_t(rows-drop)*stride*sizeof(float);
            cuda_check(cudaMemcpy(fresh.get(),kv_[l]+size_t(drop)*stride,bytes,cudaMemcpyDeviceToDevice),
                       "slide Muse KV");
            kv_moves_+=bytes;
        }
        live_bytes_-=kv_bytes();
        kv_own_[l].swap(fresh);
        kv_[l]=static_cast<float*>(kv_own_[l].get());
    }
    first_hot_+=drop;
    spills_+=drop>0;
    cap_=want;
}

#if defined(__CUDACC__) && !defined(__HIPCC__) && !defined(STRATA_USE_HIP)
void scan_full_history(int64_t l, const float* cache, int rows, cudaStream_t stream) {
    constexpr int heads=32, kv_heads=2, d=128, stride=2*kv_heads*d;
    constexpr int span_rows=2048;
    bool first=true;
    const auto tile=[&](const float* ptr,int count,bool last) {
        // The final tile contains the whole microbatch. Its j-th query sees
        // exactly the first (count - rows + j + 1) rows of that tile.
        const MuseAttentionSpan span{nullptr,nullptr,count-rows,0,kv_heads,last ? 0 : count};
        muse_attention_scores<<<dim3((count+7)/8,heads,rows),256,0,stream>>>(
            q_,ptr,attn_scores_,span,d);
        muse_attention_segment<<<dim3(heads,rows),128,0,stream>>>(
            attn_scores_,ptr,z_,o_,span,tile_state_,first,last);
        first=false;
    };
    const auto& host=cold_.at(size_t(l));
    if (host.size()!=size_t(first_hot_)*stride) throw std::logic_error("missing full Muse KV page");
    for (int64_t i=0;i<first_hot_;i+=span_rows) {
        const int count=int(std::min<int64_t>(span_rows,first_hot_-i));
        const size_t bytes=size_t(count)*stride*sizeof(float);
        cuda_check(cudaMemcpyAsync(stage_kv_,host.data()+size_t(i)*stride,bytes,
                                   cudaMemcpyHostToDevice,stream),"restore Muse KV");
        kv_up_+=bytes;
        tile(stage_kv_,count,false);
    }
    int64_t older=pos_-first_hot_;
    while (older+rows>span_rows) {
        const int count=int(std::min<int64_t>(older,span_rows));
        tile(cache,count,false);
        cache+=size_t(count)*stride;
        older-=count;
    }
    tile(cache,int(older)+rows,true);
    cuda_check(cudaGetLastError(),"segmented Muse attention");
}
#endif
