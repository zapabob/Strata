// Member functions of GpuUniversalRunner::Impl. Reuse the native GEMV
// reduction order with zero weight stride and one activation slice per query.
void validate_batch() const {
    const auto matrix = [](const DevTensor& w, int64_t rows, int64_t cols) {
        if (!w.d_ptr || w.rows!=rows || w.cols!=cols || w.n_slices!=1 ||
            w.qtype!=STRATA_QTYPE_Q8_0 || cols%32 || w.row_bytes!=size_t(cols/32)*34)
            throw std::invalid_argument("Julietta batch requires resident Q8_0 projections");
    };
    const auto d = cfg_.n_embd;
    matrix(lm_head_, cfg_.n_vocab, d);
    if (emb_.h_ptr!=lm_head_.h_ptr || out_norm_w_.n!=d)
        throw std::invalid_argument("batch requires tied embeddings and final RMSNorm");
    for (size_t i=0; i<layers_.size(); ++i) {
        const auto& w = layers_[i];
        const auto& l = cfg_.layers[i];
        if (w.bq.d_ptr || w.bk.d_ptr || w.bv.d_ptr || w.bo.d_ptr || w.ffn_gate_b.d_ptr ||
            w.ffn_up_b.d_ptr || w.ffn_down_b.d_ptr || w.attn_norm_w.n!=d || w.ffn_norm_w.n!=d)
            throw std::invalid_argument("batch requires bias-free dense layers");
        matrix(w.wq,d,d);
        matrix(w.wk,l.n_head_kv*l.head_dim_k,d);
        matrix(w.wv,l.n_head_kv*l.head_dim_v,d);
        matrix(w.wo,d,d);
        matrix(w.ffn_up,l.n_ff,d);
        matrix(w.ffn_gate,l.n_ff,d);
        matrix(w.ffn_down,d,l.n_ff);
    }
}

static Q8Projection q8_matrix(const DevTensor& w, float* y) {
    return {static_cast<const uint8_t*>(w.d_ptr),y,static_cast<int>(w.rows)};
}

void project_batch(const DevTensor& w, const float* x, float* y, int n) {
    if (fast_batch_)
        return project_q8_rows(gpus_[0].stream,x,static_cast<int>(w.cols),n,q8_matrix(w,y));
    if (!cuda::gemv_sliced_f32(w.qtype,w.d_ptr,0,x,w.cols,y,w.rows,w.rows,w.cols,n,gpus_[0].stream))
        throw std::runtime_error("unsupported batch projection");
}

void batch_layer(GpuLayer& w, const LayerSpec& l, int pos, int n, bool resident = false) {
    auto& g = gpus_[0];
    const auto s = g.stream;
    const auto width = cfg_.n_embd;
    float *a=g.scratch_a, *b=g.scratch_b, *c=g.scratch_c;
    if (fast_batch_) {
        add_and_norm<<<n,256,0,s>>>(g.x,&w==layers_.data() ? nullptr : g.delta,g.xn,w.attn_norm_w.d_ptr,
                                    static_cast<int>(width),cfg_.residual_scale,cfg_.rms_eps,cfg_.norm_add_one);
    } else {
        cuda::rmsnorm_f32(g.x,w.attn_norm_w.d_ptr,g.xn,width,cfg_.rms_eps,cfg_.norm_add_one,s,n);
    }
    if (fast_batch_) {
        project_q8_rows(s,g.xn,static_cast<int>(width),n,
                        q8_matrix(w.wq,a),q8_matrix(w.wk,b),q8_matrix(w.wv,c));
    } else {
        project_batch(w.wq,g.xn,a,n);
        project_batch(w.wk,g.xn,b,n);
        project_batch(w.wv,g.xn,c,n);
    }
    const int d = static_cast<int>(l.head_dim_k);
    const int heads = static_cast<int>(l.n_head), kv = static_cast<int>(l.n_head_kv);
    const auto rotate = [&](float* src, int h) {
        const int rd = cfg_.rope_dim>0 ? static_cast<int>(cfg_.rope_dim) : d;
        cuda::rope_f32(src,h,d,rd,pos,cfg_.rope_freq_base,cfg_.rope_freq_scale,cfg_.rope_neox,
                       rope_freq_factors_.d_ptr,cfg_.yarn_attn_factor,cfg_.yarn_beta_fast,
                       cfg_.yarn_beta_slow,static_cast<int>(cfg_.yarn_orig_ctx),s,n,resident ? scan_.device_pos : nullptr);
    };
    rotate(a,heads);
    rotate(b,kv);
    const float scale = cfg_.attn_scale>0 ? cfg_.attn_scale : 1.f/std::sqrt(float(d));
    if (resident) {
        const auto& t = scan_;
        pack_resident<<<dim3((kv*d+255)/256,n),256,0,s>>>(b,c,t.device_order,t.device_pos,w.history.offset,kv*d);
        if (d==64) {
            scan_resident64<<<dim3(heads,n),128,0,s>>>(a,t.device_order,t.device_pos,w.history.offset,
                                                      c,heads,kv,scale);
        } else {
            scan_resident<<<dim3(heads,n),128,0,s>>>(a,t.device_order,t.device_pos,w.history.offset,
                                                     t.state,c,heads,kv,d,scale);
        }
        if (t.audit) {
            auto* pair=t.audit_pairs+2*size_t(&w-layers_.data())*fast_prefill*width;
            ck(cudaMemcpyAsync(pair,a,n*width*sizeof(float),cudaMemcpyDeviceToDevice,s),"save Q");
            ck(cudaMemcpyAsync(pair+fast_prefill*width,c,n*width*sizeof(float),cudaMemcpyDeviceToDevice,s),"save Y");
        }
    } else {
        full_scan(scan_,w.history,a,b,c,c,heads,kv,d,pos,scale,s,n);
    }
    project_batch(w.wo,c,g.delta,n);
    if (fast_batch_) {
        add_and_norm<<<n,256,0,s>>>(g.x,g.delta,g.xn,w.ffn_norm_w.d_ptr,static_cast<int>(width),
                                    cfg_.residual_scale,cfg_.rms_eps,cfg_.norm_add_one);
    } else {
        cuda::add_residual_f32(g.x,g.delta,cfg_.residual_scale,width*n,s);
        cuda::rmsnorm_f32(g.x,w.ffn_norm_w.d_ptr,g.xn,width,cfg_.rms_eps,cfg_.norm_add_one,s,n);
    }
    if (fast_batch_) {
        project_q8_rows(s,g.xn,static_cast<int>(width),n,q8_matrix(w.ffn_gate,a),q8_matrix(w.ffn_up,b));
    } else {
        project_batch(w.ffn_gate,g.xn,a,n);
        project_batch(w.ffn_up,g.xn,b,n);
    }
    cuda::silu_mul_f32(a,b,c,l.n_ff*n,s);
    project_batch(w.ffn_down,c,g.delta,n);
    // The next layer consumes the pending FFN residual before projecting Q/K/V.
    if (!fast_batch_ || &w==&layers_.back())
        cuda::add_residual_f32(g.x,g.delta,cfg_.residual_scale,width*n,s);
}

// The fast path projects only the last row of the final prompt block.
void finish_prompt(int n) {
    auto& g = gpus_[0];
    const auto width = cfg_.n_embd;
    cuda::rmsnorm_f32(g.x+(n-1)*width,out_norm_w_.d_ptr,g.xn,width,cfg_.rms_eps,cfg_.norm_add_one,g.stream);
    project_batch(lm_head_,g.xn,g.scratch_a,1);
    verify(g,false);
    all_prompt_h2d += scan_.h2d-phase_h2d;
    all_prompt_d2h += scan_.d2h-phase_d2h;
    if (!prompt_seen_) {
        prompt_upload=scan_.h2d;
        prompt_append=scan_.d2h;
        prompt_seen_=true;
    }
}

int prefill_block(const int32_t* input, int64_t pos, int64_t remaining) {
    if (!batch_enabled || !input || pos<0 || remaining<(fast_batch_ ? 1 : 2) || remaining>max_ctx_-pos)
        throw std::invalid_argument("invalid batch prompt");
    const int n=static_cast<int>(std::min<int64_t>({fast_batch_ ? fast_prefill : max_batch,remaining-(fast_batch_ ? 0 : 1),tile_rows-pos%tile_rows}));
    auto& g=gpus_[0];
    ck(cudaSetDevice(g.gpu_id),"prefill device");
    pipeline.invalidate();
    for (int i=0; i<n; ++i) {
        if (input[i]<0 || input[i]>=cfg_.n_vocab) throw std::invalid_argument("invalid prompt ID");
        const auto* row=static_cast<const uint8_t*>(lm_head_.d_ptr)+size_t(input[i])*lm_head_.row_bytes;
        if (!cuda::dequant_f32(lm_head_.qtype,row,g.x+i*cfg_.n_embd,cfg_.n_embd,g.stream))
            throw std::runtime_error("batch embedding failed");
        tail[0]=tail[1]; tail[1]=tail[2]; tail[2]=input[i];
    }
    if (pipeline.minimum) {
        // Prompt batches cannot cross 64 rows, hence cannot wrap this ring.
        ck(cudaMemcpyAsync(pipeline.recent+pos%recent_ids,input,n*sizeof(int32_t),
                           cudaMemcpyHostToDevice,g.stream),"seed prompt");
        pipeline.seed_bytes += n*sizeof(int32_t);
    }
    batch_stack(static_cast<int>(pos),n);
    if (fast_batch_ && n==remaining) finish_prompt(n);
    return n;
}

int prepare_block(int token, int64_t pos, int cap) {
    auto& p=pipeline;
    auto s=gpus_[0].stream;
    if (verify_only_) return 1;
    p.using_branch = false;
    if ((p.minimum || p.monitor) && p.can_reuse(pos,token)) {
        p.slot ^= 1;
        p.expected_pos=-1;
        p.using_branch=p.from_branch && p.expected_length>0 && cap>1;
        p.reused += p.using_branch;
        return std::min(cap,p.expected_length+1);
    }
    if (p.minimum) {
        start_open<<<1,draft_threads,0,s>>>(draft_,p.recent,static_cast<int>(pos),token,
                                             p.buffers[p.slot],p.minimum,static_cast<int>(cfg_.eos_id));
        ck(cudaGetLastError(),"initial adaptive plan");
    } else if (p.can_reuse(pos,token)) {
        p.slot ^= 1;
        ++p.reused;
    } else {
        p.generate(draft_,pos<2 ? -1 : tail[1],tail[2],token,p.slot,nullptr,s);
    }
    p.expected_pos=-1;
    if (p.prep && !p.minimum) ck(cudaStreamWaitEvent(s,p.ready[p.slot]),"wait for plan");
    int length=0;
    ck(cudaMemcpyAsync(&length,p.buffers[p.slot]+2*max_batch,sizeof(int),cudaMemcpyDeviceToHost,s),"chain length");
    ck(cudaStreamSynchronize(s),"chain ready");
    ++p.length_reads;
    p.response_bytes += sizeof(int);
    if (length<0 || length>max_batch) throw std::runtime_error("invalid chain length");
    return std::min(cap,length+1);
}

void evaluate_block(int token, int pos, int n, bool ahead) {
    auto& g = gpus_[0];
    auto& p = pipeline;
    const auto s = g.stream;
    int* plan=p.buffers[p.slot];
    const int width=static_cast<int>(cfg_.n_embd);
    if (ahead) ck(cudaEventRecord(p.start,s),"target start");
    gather_q8<<<dim3((width+255)/256,n),256,0,s>>>(static_cast<const uint8_t*>(lm_head_.d_ptr),
                                                    lm_head_.row_bytes,token,plan,width,g.x);
    const auto issue = [&] {
        ck(cudaStreamWaitEvent(p.prep,p.start),"target underway");
        ck(cudaEventRecord(p.issued,p.prep),"hypothesis start");
        if (p.minimum) {
            issue_branches<<<n*branch_width,draft_threads,0,p.prep>>>(draft_,p.recent,pos,token,
                plan,p.branches,p.minimum,static_cast<int>(cfg_.eos_id));
            ck(cudaGetLastError(),"conditional lookahead");
            ck(cudaEventRecord(p.ready[p.slot^1],p.prep),"publish conditional plans");
        } else {
            p.generate(draft_,0,0,0,p.slot^1,plan,s);
        }
        ++p.launched;
    };
    if (scan_.log_factor) {
        // Submit before the graph so the prep stream can run even when
        // Windows queues the entire target graph as a single command.
        if (ahead) issue();
        batch_stack(pos,n);
    } else {
        for (size_t i=0; i<layers_.size(); ++i) {
            batch_layer(layers_[i],cfg_.layers[i],pos,n);
            if (i==0 && ahead) issue();
        }
    }
    cuda::rmsnorm_f32(g.x,out_norm_w_.d_ptr,g.xn,width,cfg_.rms_eps,cfg_.norm_add_one,s,n);
    project_batch(lm_head_,g.xn,g.scratch_a,n);
    if (fast_batch_ && width>=2*target_parts)
        parallel_top1(g.scratch_a,static_cast<int>(cfg_.n_vocab),n,g.scratch_b,plan,s);
    else for (int i=0; i<n; ++i)
        verify_greedy<<<1,256,0,s>>>(g.scratch_a+i*cfg_.n_vocab,static_cast<int>(cfg_.n_vocab),i+1<n,plan+2*i);
    commit_prefix<<<1,1,0,s>>>(plan,n,static_cast<int>(cfg_.eos_id),choice);
    ck(cudaGetLastError(),"commit prefix");
    if (ahead) ck(cudaEventRecord(p.done,s),"target end");
}

std::vector<int32_t> decode_block(int32_t token, int64_t pos, int64_t limit) {
    if (!batch_enabled || limit<1 || pos<1 || pos>=max_ctx_ || token!=winner ||
        token<0 || token>=cfg_.n_vocab || layers_[0].history.rows!=size_t(pos))
        throw std::invalid_argument("expected confirmed token at next position");
    ck(cudaSetDevice(gpus_[0].gpu_id),"decode device");
    const auto cap = std::min<int64_t>({max_batch,limit,max_ctx_-pos,tile_rows-pos%tile_rows});
    const int n = prepare_block(token,pos,static_cast<int>(cap));
    auto& p=pipeline;
    const int remaining=static_cast<int>(std::min(limit,max_ctx_-pos));
    const bool ahead = p.prep && (p.minimum ? remaining>1 : n==max_batch && remaining>n);
    evaluate_block(token,static_cast<int>(pos),n,ahead);
    auto s=gpus_[0].stream;
    int result[adaptive_words]{};
    if (p.minimum) {
        if (ahead) ck(cudaStreamWaitEvent(s,p.ready[p.slot^1]),"join conditional plans");
        resolve_open<<<1,draft_threads,0,s>>>(draft_,p.recent,static_cast<int>(pos),token,n,
            p.buffers[p.slot],ahead ? p.branches : nullptr,p.buffers[p.slot^1],choice,
            p.minimum,static_cast<int>(cfg_.eos_id),remaining);
        ck(cudaGetLastError(),"resolve adaptive plan");
    }
    if (p.monitor) {
        if (ahead) ck(cudaStreamWaitEvent(s,p.ready[p.slot^1]),"join JTD1 plan");
        advance_jtd<<<1,128,0,s>>>(draft_,tail[1],tail[2],token,n,static_cast<int>(cfg_.eos_id),
                                    remaining,choice,p.buffers[p.slot^1],ahead);
        ck(cudaGetLastError(),"JTD1 next-plan decision");
    }
    const size_t bytes=(p.minimum ? adaptive_words : verified_words)*sizeof(int);
    ck(cudaMemcpyAsync(result,choice,bytes,cudaMemcpyDeviceToHost,s),"verified IDs");
    ck(cudaStreamSynchronize(s),"verified prefix");
    p.response_bytes += bytes;
    if (ahead) p.measure(p.slot^1);
    const int keep=result[0];
    if (keep<1 || keep>n) throw std::runtime_error("invalid target decision");
    // The first rejected row is overwritten before any future scan.
    for (auto& w : layers_) {
        w.history.rows=size_t(pos+keep);
        w.history.mirrored=std::min(w.history.rows,w.history.mirrored);
    }
    for (int i=0; i<keep; ++i) {
        tail[0]=tail[1]; tail[1]=tail[2]; tail[2]=i==0 ? token : result[2+i];
    }
    winner=result[2+keep];
    if (p.minimum) {
        const int* meta=result+verified_words;
        if (meta[0]<0 || meta[0]>max_batch || meta[2]<0 || meta[2]>branch_width*n)
            throw std::runtime_error("invalid adaptive metadata");
        p.expected_length=meta[0];
        p.from_branch=meta[1]!=0;
        p.branched+=meta[2];
        p.correct_seed+=p.from_branch;
        p.empty_seed+=p.from_branch && !meta[0];
        p.alternatives+=meta[3]>1;
        if (p.using_branch) {
            p.reuse_hits+=result[1];
            p.reuse_offered+=n-1;
        }
    }
    if (p.monitor) {
        const bool publish = keep < remaining && winner != cfg_.eos_id;
        if ((publish && (result[2] < 2 || result[2] > 2*(max_batch+1)+1)) ||
            (!publish && result[2]) || ((result[2]&1) && (!ahead || keep != max_batch)))
            throw std::runtime_error("invalid JTD1 control word");
        p.expected_length = publish ? (result[2]/2 - 1) : 0;
        p.from_branch = (result[2]&1) != 0;
        p.refreshed += publish && !p.from_branch;
        if (p.using_branch) {
            p.reuse_hits += result[1];
            p.reuse_offered += n - 1;
        }
    }
    if ((p.minimum || p.monitor) ? (keep<remaining && winner!=cfg_.eos_id) : (ahead && result[2])) {
        p.expected_pos=pos+keep;
        p.expected_id=winner;
        p.expected_generation=p.generation;
    }
    // A correctly proposed EOS is a hit, but it cannot yield a further target token.
    terminal_hits += keep==result[1] && winner==cfg_.eos_id;
    ++rounds;
    covered += n>1;
    bonus += n>1 && keep==n;
    rejected += n-keep;
    scheduled += n;
    positions += keep;
    offered += n-1;
    hits += result[1];
    return std::vector<int32_t>(result+3,result+3+keep);
}
