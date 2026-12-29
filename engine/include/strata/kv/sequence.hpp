#pragma once

#include "strata/kv/resident_cuda.hpp"
#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace strata::kv {

// One committed, monotone sequence. The recurrent layers have no entry.
// Device model scratch is borrowed only until the immutable Q snapshot is
// queued on the same stream. There is deliberately no clone or rewind API.
class ResidentSequence final {
    using Cache = strata::kv::ResidentCache;
    using Policy = strata::kv::ProbePolicy;
    sr_geometry g_{};
    cudaStream_t st_{};
    Policy policy_ = Policy::AllBounds;
    std::vector<std::unique_ptr<Cache>> layers_;
    int* faults_ = nullptr;
    size_t planned_layers_ = 0, attention_layers_ = 0;

    static void check(cudaError_t e) {
        if (e != cudaSuccess) throw std::runtime_error(cudaGetErrorString(e));
    }
public:
    struct Cost { size_t device{}, host{}, hot{}, index{}; };

    ResidentSequence() = default;
    ResidentSequence(const ResidentSequence&) = delete;
    ResidentSequence& operator=(const ResidentSequence&) = delete;
    ~ResidentSequence() {
        layers_.clear();
        if (faults_) cudaFreeHost(faults_);
    }
    Cost plan(sr_geometry g, bool limited, size_t attention_layers, size_t total_layers) {
        sr_memory p{};
        if (!attention_layers || total_layers < attention_layers || total_layers > 4096 ||
            sr_plan(g,&p) != SR_OK || !layers_.empty())
            throw std::invalid_argument("unsupported resident KV geometry or layer count");
        g_ = g;
        planned_layers_ = total_layers;
        attention_layers_ = attention_layers;
        policy_ = limited ? Policy::Rotate256 : Policy::AllBounds;
        return {Cache::required_device_bytes(g,policy_) * attention_layers,
                size_t(p.pinned_bytes + (limited ? p.index_bytes : 0))*attention_layers + total_layers*sizeof(int),
                size_t(p.hot_bytes)*attention_layers, size_t(p.index_bytes)*attention_layers};
    }
    template<class Layers> void allocate(const Layers& model, cudaStream_t st) {
        if (!g_.context || model.empty() || !layers_.empty()) throw std::logic_error("resident KV not planned");
        if (model.size() != planned_layers_ ||
            size_t(std::count_if(model.begin(),model.end(),[](const auto& layer){return layer.attn;})) != attention_layers_)
            throw std::logic_error("resident KV layer plan changed");
        st_ = st;
        layers_.resize(model.size());
        check(cudaMallocHost(reinterpret_cast<void**>(&faults_),layers_.size()*sizeof(int)));
        for (size_t i=0; i<layers_.size(); ++i)
            if (model[i].attn) layers_[i] = std::make_unique<Cache>(g_,st_,true,policy_);
    }
    void reset(bool purge) {
        for (auto& layer : layers_)
            if (layer) {
                if (purge) layer->purge();
                else layer->reset();
            }
    }
    void apply(size_t layer, int64_t position, int rows, const float* q, const float* k,
               const float* v, float* out) {
        auto& selected = layers_.at(layer);
        if (!selected || !q || !k || !v || !out || rows < 1 || position != selected->size() ||
            unsigned(rows) > g_.context - selected->size())
            throw std::logic_error("resident KV requires contiguous committed positions");
        auto& cache = *selected;
        const size_t dq = size_t(g_.query_heads)*g_.dim, dk = size_t(g_.kv_heads)*g_.dim;
        if (rows == 1) {
            cache.append(k,v);
            cache.attend(q,out);
        } else {
            // Prompt tiles are causal. An already processed tile is read from
            // INT8 host rows, never a second time from a fresh input panel.
            constexpr int panel = 128;
            for (int t=0;t<rows;t+=panel) {
                const int n=std::min(panel,rows-t);
                cache.prompt(q+t*dq,k+t*dk,v+t*dk,n,out+t*dq);
                cache.extend(k+t*dk,v+t*dk,n);
            }
        }
        cache.predict(q+(rows-1)*dq);
    }
    void finish(int64_t end) {
        for (size_t i=0;i<layers_.size();++i) if (layers_[i]) {
            if (layers_[i]->size()!=end) throw std::logic_error("resident KV layer positions diverged");
            layers_[i]->enqueue_status(faults_+i);
        }
        // This is the committed-chunk boundary. No per-head CPU decisions
        // or a host round trip before the next model layer.
        check(cudaStreamSynchronize(st_));
        for (size_t i=0;i<layers_.size();++i)
            if (layers_[i] && faults_[i]) throw std::runtime_error("invalid resident data at layer "+std::to_string(i));
    }
};
} // namespace strata::kv
