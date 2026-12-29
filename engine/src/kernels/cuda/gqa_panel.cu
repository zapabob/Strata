#include "strata/kv/gqa_panel.hpp"
#include <cuda_fp16.h>
#include <cuda_runtime.h>
#include <cmath>

namespace strata::kv {
namespace {

void check_gqa(cudaError_t err) {
    if (err!=cudaSuccess) throw std::runtime_error(std::string("GQA panel: ")+cudaGetErrorString(err));
}

// Zero pad K/V. Multiply Q by sqrt(256/head_dim) so dividing the padded dot
// product by 16 preserves the model's score, including after positional rotation.
__global__ void gather_gqa(sr_geometry g, int pos, int cap, float scale, const float* query,
                           const __half* k, const __half* v, float* pq, float* pk, float* pv) {
    const unsigned t=blockIdx.y, h=blockIdx.x, i=threadIdx.x;
    const size_t row=size_t(t)*g.query_heads+h;
    pq[row*SR_DIM+i] = i<g.dim ? query[row*g.dim+i]*scale : 0.f;
    if (h<g.kv_heads) {
        const unsigned slot=(unsigned(pos)+t)%unsigned(cap);
        const size_t src=(size_t(slot)*g.kv_heads+h)*g.dim+i;
        const size_t dst=(size_t(t)*g.kv_heads+h)*SR_DIM+i;
        pk[dst] = i<g.dim ? __half2float(k[src]) : 0.f;
        pv[dst] = i<g.dim ? __half2float(v[src]) : 0.f;
    }
}

__global__ void scatter_gqa(unsigned dim, const float* panel, float* result) {
    const size_t i=threadIdx.x, row=blockIdx.x;
    result[row*dim+i] = panel[row*SR_DIM+i];
}
} // namespace

struct GqaPanel::Impl {
    sr_geometry g{};
    cudaStream_t st{};
    ResidentSequence seq;
    ResidentSequence::Cost bytes{};
    int capacity=0, gpu=0;
    size_t first=0;
    float *pq=nullptr, *pk=nullptr, *pv=nullptr, *po=nullptr;

    ~Impl() {
        if (!pq) return;
        int old=gpu;
        cudaGetDevice(&old);
        if(old!=gpu)cudaSetDevice(gpu);
        cudaStreamSynchronize(st);
        cudaFree(pq);
        if(old!=gpu)cudaSetDevice(old);
    }
};

GqaPanel::GqaPanel(sr_geometry model, int capacity, const std::vector<unsigned char>& global,
                   cudaStream_t st, bool rotate) : p_(std::make_unique<Impl>()) {
    if ((model.dim!=128 && model.dim!=SR_DIM) || capacity<1 || capacity>128 ||
        global.empty() || global.size()>4096 || std::any_of(global.begin(),global.end(),[](auto v){return v>1;}))
        throw std::invalid_argument("unsupported GQA model or panel capacity");
    auto& x=*p_;
    x.g=model;
    x.st=st;
    x.capacity=capacity;
    x.first=size_t(std::find(global.begin(),global.end(),1)-global.begin());
    struct Entry {bool attn;};
    std::vector<Entry> layers;
    for(auto enabled:global)layers.push_back({enabled!=0});
    model.dim=SR_DIM;
    x.bytes=x.seq.plan(model,rotate,size_t(std::count(global.begin(),global.end(),1)),global.size());
    check_gqa(cudaGetDevice(&x.gpu));
    x.seq.allocate(layers,st);
    const size_t queries=size_t(capacity)*model.query_heads*SR_DIM;
    const size_t keys=size_t(capacity)*model.kv_heads*SR_DIM;
    const size_t memory=2*(queries+keys)*sizeof(float);
    check_gqa(cudaMalloc(&x.pq,memory));
    x.pk=x.pq+queries; x.pv=x.pk+keys; x.po=x.pv+keys;
    x.bytes.device+=memory;
}

GqaPanel::~GqaPanel()=default;
ResidentSequence::Cost GqaPanel::cost() const noexcept {return p_->bytes;}

void GqaPanel::apply(size_t layer, int pos, int rows, const float* q, const void* k, const void* v, float* out) {
    auto& x=*p_;
    if (!q || !k || !v || !out || pos<0 || rows<1 || rows>x.capacity ||
        unsigned(pos)>x.g.context-unsigned(rows))
        throw std::invalid_argument("invalid GQA panel");
    if (!pos && layer==x.first) x.seq.reset(false);
    const float scale=std::sqrt(float(SR_DIM)/float(x.g.dim));
    gather_gqa<<<dim3(x.g.query_heads,rows),SR_DIM,0,x.st>>>(x.g,pos,x.capacity,scale,q,
        static_cast<const __half*>(k),static_cast<const __half*>(v),x.pq,x.pk,x.pv);
    check_gqa(cudaGetLastError());
    x.seq.apply(layer,pos,rows,x.pq,x.pk,x.pv,x.po);
    scatter_gqa<<<rows*x.g.query_heads,x.g.dim,0,x.st>>>(x.g.dim,x.po,out);
    check_gqa(cudaGetLastError());
}
void GqaPanel::finish(int end){p_->seq.finish(end);}
} // namespace strata::kv
