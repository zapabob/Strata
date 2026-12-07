#pragma once
// CPU spectral pruning with explicit reconstruction certificates.
// k = sum_j proj_keys[j] * basis[j] + residual is certified directly.
// No exact orthonormality, full rank, or norm-square subtraction is assumed.
// Bounds include the sequential FP32 scoring error; see photon_cpu_bounds.hpp.
#include "photon_cpu_bounds.hpp"

namespace strata::kernels {
struct SpectralSubspaceIndex {
    int dim=128,rank=16,n_blocks=0;
    std::vector<float> basis,proj_keys,resid_norms;
    void build(const float* keys,int nb,int d=128,int r=16,int power_iters=2) {
        namespace pc=photon_cpu_detail;
        if (d<=0) throw std::invalid_argument("invalid PHOTON dimensions");
        dim=d; rank=std::max(0,std::min(r,d)); n_blocks=std::max(0,nb);
        basis.clear(); proj_keys.clear(); resid_norms.clear();
        residual_bounds_.clear(); key_norms_.clear(); certified_=false;
        snapshot_.capture(keys,n_blocks,dim);
        if (!n_blocks || !snapshot_.finite || !pc::arithmetic_supported()) return;
        static constexpr int primes[32]={2,3,5,7,11,13,17,19,23,29,31,37,41,43,47,53,
            59,61,67,71,73,79,83,89,97,101,103,107,109,113,127,131};
        std::vector<double> rows(size_t(rank)*dim);
        for (int j=0;j<rank;++j) {
            const double sp=std::sqrt(double(primes[j%32]));
            for (int c=0;c<dim;++c) {
                const double x=(c+1)*sp;
                rows[size_t(j)*dim+c]=2.0*(x-std::floor(x))-1.0;
            }
        }
        rank=orthonormalize_rows(rows,rank,dim);
        const int stride=std::max(1,n_blocks/2048);
        for (int it=0;it<power_iters && rank>0;++it) {
            std::vector<double> next(size_t(rank)*dim,0.0);
            for (int b=0;b<n_blocks;b+=stride) {
                const float* k=keys+size_t(b)*dim;
                for (int j=0;j<rank;++j) {
                    double p=0.0;
                    for (int c=0;c<dim;++c) p+=rows[size_t(j)*dim+c]*double(k[c]);
                    for (int c=0;c<dim;++c) next[size_t(j)*dim+c]+=p*double(k[c]);
                }
            }
            rank=orthonormalize_rows(next,rank,dim); rows.swap(next);
        }
        basis.resize(size_t(rank)*dim);
        for (size_t i=0;i<basis.size();++i) basis[i]=float(rows[i]);
        proj_keys.assign(size_t(n_blocks)*rank,0.0f);
        resid_norms.resize(n_blocks); residual_bounds_.resize(n_blocks); key_norms_.resize(n_blocks);
        for (int b=0;b<n_blocks;++b) {
            const float* k=keys+size_t(b)*dim;
            float* p=rank?proj_keys.data()+size_t(b)*rank:nullptr;
            for (int j=0;j<rank;++j) {
                double dot=0.0;
                for (int c=0;c<dim;++c) dot+=double(k[c])*double(basis[size_t(j)*dim+c]);
                // Any finite coefficient is safe: residuals are measured from
                // the STORED coefficient, including its rounding error.
                p[j]=std::isfinite(dot) && std::fabs(dot)<=double(std::numeric_limits<float>::max())?float(dot):0.0f;
            }
            std::vector<pc::Interval> residual(dim);
            for (int c=0;c<dim;++c) {
                residual[c]=pc::Interval::point(k[c]);
                for (int j=0;j<rank;++j)
                    residual[c]=pc::subtract(residual[c],pc::multiply(pc::Interval::point(p[j]),
                                                         pc::Interval::point(basis[size_t(j)*dim+c])));
            }
            residual_bounds_[b]=pc::norm_upper(residual);
            key_norms_[b]=pc::norm_upper(k,dim);
            resid_norms[b]=pc::float_up(residual_bounds_[b]);
        }
        certified_=true;
    }

    // The key snapshot check detects in-place edits, at the cost of a full byte
    // scan. out_full_reads measures D-dimensional scoring, not validation.
    // This API has no new-count parameter: append requires build(..., new_nb).
    std::vector<int> select_topk_exact(const float* full_keys,const float* q_heads,int n_heads,
                                      int topk,int* out_full_reads=nullptr) const {
        namespace pc=photon_cpu_detail;
        if (out_full_reads) *out_full_reads=0;
        if (n_blocks<=0 || topk<=0) return {};
        if (!full_keys || (n_heads>0 && !q_heads) || n_heads<0) throw std::invalid_argument("invalid PHOTON input");
        const int keep=std::min(topk,n_blocks);
        if (!pc::arithmetic_supported() || !certified_ || !snapshot_.finite || n_heads==0 ||
            !snapshot_.matches(full_keys,n_blocks,dim) ||
            !pc::all_finite(q_heads,size_t(n_heads)*dim) || keep==n_blocks)
            return pc::full_topk(full_keys,n_blocks,dim,q_heads,n_heads,keep,out_full_reads);
        std::vector<pc::Interval> q_proj(size_t(n_heads)*rank);
        std::vector<double> qnorm(n_heads);
        for (int h=0;h<n_heads;++h) {
            const float* q=q_heads+size_t(h)*dim;
            qnorm[h]=pc::norm_upper(q,dim);
            for (int j=0;j<rank;++j)
                q_proj[size_t(h)*rank+j]=pc::dot(q,basis.data()+size_t(j)*dim,dim);
        }
        std::vector<pc::ScoreRange> bounds(n_blocks);
        std::vector<float> lower(n_blocks);
        for (int b=0;b<n_blocks;++b) {
            pc::ScoreRange score;
            for (int h=0;h<n_heads;++h) {
                pc::Interval projected;
                for (int j=0;j<rank;++j)
                    projected=pc::add(projected,pc::multiply(q_proj[size_t(h)*rank+j],
                                                            pc::Interval::point(proj_keys[size_t(b)*rank+j])));
                // q.r <= ||q|| ||r|| is valid for any stored basis. Using
                // ||q_perp|| instead would require additional cross-term proof.
                const double residual_error=pc::mul_up(qnorm[h],residual_bounds_[b]);
                // Cauchy bounds sum_d |q_d k_d| without another per-key dot.
                const double absolute_products=pc::mul_up(qnorm[h],key_norms_[b]);
                score=pc::add_heads(score,pc::head_range(pc::widen(projected,residual_error),absolute_products,dim));
            }
            bounds[b]=score; lower[b]=score.lo;
        }
        std::nth_element(lower.begin(),lower.begin()+keep-1,lower.end(),std::greater<float>());
        const float tau=lower[keep-1];
        std::vector<std::pair<float,int>> scored; int reads=0;
        for (int b=0;b<n_blocks;++b) {
            if (bounds[b].hi<tau) continue;
            scored.push_back({pc::exact_score(full_keys+size_t(b)*dim,q_heads,n_heads,dim),b}); ++reads;
        }
        if (out_full_reads) *out_full_reads=reads;
        return pc::top_ids(scored,keep);
    }
private:
    // Two-pass modified Gram-Schmidt and numerical rank dropping improve the
    // heuristic. Correctness comes from direct residual certificates, not this
    // orthogonalization tolerance.
    static int orthonormalize_rows(std::vector<double>& m,int rows,int cols) {
        int active=0;
        for (int i=0;i<rows;++i) {
            std::vector<double> v(cols);
            double original=0.0;
            for (int c=0;c<cols;++c) { v[c]=m[size_t(i)*cols+c]; original=std::hypot(original,v[c]); }
            if (!std::isfinite(original) || original==0.0) continue;
            for (int pass=0;pass<2;++pass) for (int j=0;j<active;++j) {
                double p=0.0;
                for (int c=0;c<cols;++c) p+=v[c]*m[size_t(j)*cols+c];
                for (int c=0;c<cols;++c) v[c]-=p*m[size_t(j)*cols+c];
            }
            double norm=0.0; for (double x:v) norm=std::hypot(norm,x);
            if (!std::isfinite(norm) || norm<=original*64.0*std::numeric_limits<double>::epsilon()*cols) continue;
            for (int c=0;c<cols;++c) m[size_t(active)*cols+c]=v[c]/norm;
            ++active;
        }
        m.resize(size_t(active)*cols);
        return active;
    }
    std::vector<double> residual_bounds_,key_norms_;
    photon_cpu_detail::KeySnapshot snapshot_;
    bool certified_=false;
};
} // namespace strata::kernels
