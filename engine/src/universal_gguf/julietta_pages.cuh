// Impl helpers. One physical slab holds one page for every layer. The order
// is frozen during each launch. Eviction is legal only after a full writeback.
void prepare_log_pages(size_t pos) {
    auto& s = scan_;
    if (!s.log_factor || pos/tile_rows+1==s.page_count) return;
    if (pos%tile_rows || pos/tile_rows!=s.page_count)
        throw std::logic_error("log cache requires consecutive blocks");
    auto stream = gpus_[0].stream;
    ck(cudaStreamSynchronize(stream),"finish previous KV page");
    const size_t pages = s.page_count+1;
    const size_t budget = log_page_budget(pages,s.log_factor);
    const size_t bytes = s.slab_elements*sizeof(__half);
    if (pages>layers_.front().history.pages.size()) {
        std::shared_ptr<__half> slab;
        const bool pinned = s.pinned+bytes<=(size_t(32)<<20);
        if (pinned) {
            __half* p = nullptr;
            ck(cudaMallocHost(&p,bytes),"pinned slab");
            slab.reset(p,[](__half* x){
                if (cudaFreeHost(x)!=cudaSuccess) std::fprintf(stderr,"pinned slab release failed\n");
            });
            s.pinned += bytes;
        } else {
            slab.reset(new __half[s.slab_elements],std::default_delete<__half[]>());
        }
        for (auto& w : layers_) {
            auto& h = w.history;
            h.pages.emplace_back(slab,slab.get()+h.offset);
            h.locked_pages += pinned;
        }
    }
    if (budget==s.ordered.size()+1) {
        if (budget>s.pool.size()) {
            const auto& g = gpus_[0];
            if (g.vram_used>=g.vram_budget || bytes>g.vram_budget-g.vram_used)
                throw std::runtime_error("log page exceeds VRAM budget");
            s.pool.push_back(alloc_dev<__half>(0,s.slab_elements));
            s.workspace += bytes;
        }
        s.ordered.push_back(s.pool[budget-1]);
    } else if (budget==s.ordered.size() && !s.ordered.empty()) {
        for (const auto& w : layers_) {
            if (w.history.mirrored<pos) throw std::logic_error("partial KV page eviction");
        }
        std::rotate(s.ordered.begin(),s.ordered.begin()+1,s.ordered.end());
    } else {
        throw std::logic_error("log budget discontinuity");
    }
    // Only an all-hot launch consumes the device table. Cold pages use the
    // ordered host descriptors and shared staging tile.
    if (budget==pages && fast_batch_) {
        const size_t table_bytes = budget*sizeof(__half*);
        ck(cudaMemcpyAsync(s.device_order,s.ordered.data(),table_bytes,cudaMemcpyHostToDevice,stream),
           "upload KV page table");
        s.table_bytes += table_bytes;
    }
    s.page_count = pages;
}

void batch_stack(int pos, int n) {
    auto& s = scan_;
    prepare_log_pages(pos);
    const bool resident = fast_batch_ && s.log_factor && s.ordered.size()==s.page_count;
    auto stream = gpus_[0].stream;
    if (resident) {
        for (const auto& w : layers_)
            if (w.history.rows!=size_t(pos)) throw std::logic_error("nonconsecutive hot KV");
        set_scan_position<<<1,1,0,stream>>>(s.device_pos,pos);
        ck(cudaGetLastError(),"write graph position");
    }
    const auto run = [&] {
        for (size_t i=0; i<layers_.size(); ++i)
            batch_layer(layers_[i],cfg_.layers[i],pos,n,resident);
    };
    if (resident && use_graph_ && (n<=max_batch || n==fast_prefill)) {
        auto& exec = graphs_[n];
        if (!exec) {
            ck(cudaStreamBeginCapture(stream,cudaStreamCaptureModeThreadLocal),"begin Julietta graph");
            cudaGraph_t graph = nullptr;
            try {
                run();
            } catch (...) {
                cudaStreamEndCapture(stream,&graph);
                if (graph) cudaGraphDestroy(graph);
                throw;
            }
            ck(cudaStreamEndCapture(stream,&graph),"capture Julietta graph");
            const auto rc = cudaGraphInstantiate(&exec,graph,0);
            ck(cudaGraphDestroy(graph),"release captured graph");
            ck(rc,"instantiate Julietta graph");
            ++s.graph_builds;
        }
        ck(cudaGraphLaunch(exec,stream),"launch Julietta graph");
        ++s.graph_calls;
    } else {
        run();
    }
    if (!resident) return;
    const size_t stop = size_t(pos)+n;
    const bool seal = stop%tile_rows==0;
    if (seal) {
        const auto& h = layers_[0].history;
        const size_t page = s.page_count-1;
        const size_t bytes = s.slab_elements*sizeof(__half);
        ck(cudaMemcpyAsync(h.pages.at(page).get(),s.ordered.back(),bytes,cudaMemcpyDeviceToHost,stream),
           "seal all layers");
        if (page>=h.locked_pages) ck(cudaStreamSynchronize(stream),"seal host slab");
        s.d2h += bytes;
    }
    for (auto& w : layers_) {
        w.history.rows = stop;
        if (seal) w.history.mirrored = stop;
    }
    if (s.audit) {
        // Capture and check the exact optimized kernels, including graph replay.
        const size_t page = s.page_count-1;
        const int width = static_cast<int>(cfg_.n_embd);
        for (size_t i=0; i<layers_.size(); ++i) {
            auto& h=layers_[i].history;
            if (!seal) {
                const size_t start=pos%tile_rows*h.stride, bytes=n*h.stride*sizeof(__half);
                ck(cudaMemcpyAsync(h.pages.at(page).get()+start,s.ordered.back()+h.offset+start,
                                   bytes,cudaMemcpyDeviceToHost,stream),"audit latest KV");
                s.d2h+=bytes;
                h.mirrored=stop;
            }
            const auto& l=cfg_.layers[i];
            const int d=static_cast<int>(l.head_dim_k);
            const float scale=cfg_.attn_scale>0 ? cfg_.attn_scale : 1.f/std::sqrt(float(d));
            auto* pair=s.audit_pairs+2*i*fast_prefill*width;
            for (int j=0; j<n; ++j)
                audit_scan(s,h,pair+j*width,pair+(fast_prefill+j)*width,
                           static_cast<int>(l.n_head),static_cast<int>(l.n_head_kv),
                           d,scale,stream,pos+j+1);
        }
    }
    s.calls += layers_.size()*n;
    s.hot_read += s.page_count*layers_.size();
}
