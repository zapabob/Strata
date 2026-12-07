#pragma once
// CPU CStar certificates for the sequential FP32 score. See photon_cpu_bounds.hpp.
// Approximate axes affect tightness only; the residual is certified explicitly.
#include "photon_cpu_bounds.hpp"

namespace strata::kernels {
struct CStarNCKartLayer {
    int n_inner=4, dim=128;
    std::vector<float> inner_weights, outer_gains;
    float eval_positive(const float* x) const {
        float acc=0.0f;
        for (int q=0;q<n_inner;++q) {
            const float* w=inner_weights.data()+size_t(q)*dim;
            float s=0.0f;
            for (int d=0;d<dim;++d) { const float z=w[d]*x[d]; if (z>0.0f) s+=z; }
            const float gain=(q<int(outer_gains.size()) && outer_gains[q]>0.0f)?outer_gains[q]:1.0f;
            acc+=gain*s;
        }
        return acc;
    }
};
struct CStarGroupEnvelope {
    int start_block=0, count=0;
    std::vector<float> center, extent;
    float radius=0.0f;
    int rank=0;
    std::vector<float> eig_vecs, eig_vals; // approximate axes / nonnegative weights
    float rem_trace=0.0f;               // outward display of ||G-A||_F bound
    std::vector<double> certified_extent, max_abs, spectral_weights;
    double certified_radius=0.0, residual_operator_bound=0.0;
};
class CStarNCKartHierarchy {
public:
    explicit CStarNCKartHierarchy(int dim=128,int group_size=16,int spectral_rank=4)
        : dim_(dim),group_size_(group_size),rank_(std::max(0,std::min(spectral_rank,dim))) {
        if (dim<=0 || group_size<=0) throw std::invalid_argument("invalid PHOTON dimensions");
    }
    void build(const float* keys,int n_blocks) {
        groups_.clear(); snapshot_.capture(keys,n_blocks,dim_);
        if (n_blocks<=0 || !snapshot_.finite || !photon_cpu_detail::arithmetic_supported()) return;
        for (int b=0;b<n_blocks;b+=std::min(group_size_,n_blocks-b))
            groups_.push_back(build_group(keys,b,std::min(group_size_,n_blocks-b)));
    }
    // Exact snapshot validation reads keys, protecting append/shrink/in-place
    // edits. The L0 counter measures scoring only, not this validation scan.
    std::vector<int> select_topk_exact(const float* keys,int n_blocks,const float* q_heads,
                                      int n_heads,int topk,int* out_l0_evals=nullptr,
                                      double* out_avg_slack=nullptr) const {
        namespace pc=photon_cpu_detail;
        if (out_l0_evals) *out_l0_evals=0;
        if (out_avg_slack) *out_avg_slack=0.0;
        if (n_blocks<=0 || topk<=0) return {};
        if (!keys || (n_heads>0 && !q_heads) || n_heads<0) throw std::invalid_argument("invalid PHOTON input");
        if (!snapshot_.matches(keys,n_blocks,dim_)) {
            CStarNCKartHierarchy rebuilt(dim_,group_size_,rank_); rebuilt.build(keys,n_blocks);
            return rebuilt.select_topk_exact(keys,n_blocks,q_heads,n_heads,topk,out_l0_evals,out_avg_slack);
        }
        const int keep=std::min(topk,n_blocks);
        if (!pc::arithmetic_supported() || !snapshot_.finite ||
            !pc::all_finite(q_heads,size_t(n_heads)*dim_) || groups_.empty() || keep==n_blocks)
            return pc::full_topk(keys,n_blocks,dim_,q_heads,n_heads,keep,out_l0_evals);
        std::vector<double> qnorm(n_heads);
        for (int h=0;h<n_heads;++h) qnorm[h]=pc::norm_upper(q_heads+size_t(h)*dim_,dim_);
        std::vector<pc::ScoreRange> bounds(groups_.size());
        std::vector<float> full_lbs;
        double slack=0.0;
        for (size_t g=0;g<groups_.size();++g) {
            const auto& e=groups_[g]; pc::ScoreRange score;
            for (int h=0;h<n_heads;++h) {
                const float* q=q_heads+size_t(h)*dim_;
                const auto center_dot=pc::dot(q,e.center.data(),dim_);
                double box=0.0;
                for (int d=0;d<dim_;++d)
                    box=pc::add_up(box,pc::mul_up(std::fabs(double(q[d])),e.certified_extent[d]));
                const double ball=pc::mul_up(qnorm[h],e.certified_radius);
                // For arbitrary A=sum_j weight_j u_j u_j^T, G=A+R and
                // q^T R q <= ||R||_F ||q||^2. No eigenpair assumption.
                double quad=0.0;
                for (int j=0;j<e.rank;++j) {
                    const double p=pc::magnitude(pc::dot(q,e.eig_vecs.data()+size_t(j)*dim_,dim_));
                    quad=pc::add_up(quad,pc::mul_up(e.spectral_weights[j],pc::mul_up(p,p)));
                }
                quad=pc::add_up(quad,pc::mul_up(e.residual_operator_bound,pc::mul_up(qnorm[h],qnorm[h])));
                const double spectral=std::isfinite(quad)?pc::up(std::sqrt(quad)):pc::infinity();
                const double err=std::min(box,std::min(ball,spectral));
                score=pc::add_heads(score,pc::head_range(pc::widen(center_dot,err),pc::abs_dot_upper(q,e.max_abs),dim_));
            }
            bounds[g]=score; slack+=pc::width(score);
            if (e.count==group_size_) full_lbs.push_back(score.lo);
        }
        if (out_avg_slack) *out_avg_slack=slack/double(groups_.size());
        const float tau=pc::group_cutoff(full_lbs,keep,group_size_);
        std::vector<std::pair<float,int>> scored; int reads=0;
        for (size_t g=0;g<groups_.size();++g) {
            // Strict comparison keeps score ties, also when 1e-4 < one ULP.
            if (bounds[g].hi<tau) continue;
            const auto& e=groups_[g];
            for (int i=0;i<e.count;++i) {
                const int b=e.start_block+i;
                scored.push_back({pc::exact_score(keys+size_t(b)*dim_,q_heads,n_heads,dim_),b}); ++reads;
            }
        }
        if (out_l0_evals) *out_l0_evals=reads;
        return pc::top_ids(scored,keep);
    }
private:
    CStarGroupEnvelope build_group(const float* keys,int b0,int count) const {
        namespace pc=photon_cpu_detail;
        CStarGroupEnvelope e; e.start_block=b0; e.count=count;
        e.center.resize(dim_); e.extent.resize(dim_);
        e.certified_extent.assign(dim_,0.0); e.max_abs.assign(dim_,0.0);
        for (int d=0;d<dim_;++d) {
            double lo=keys[size_t(b0)*dim_+d], hi=lo;
            for (int i=0;i<count;++i) {
                const double v=keys[size_t(b0+i)*dim_+d];
                lo=std::min(lo,v); hi=std::max(hi,v); e.max_abs[d]=std::max(e.max_abs[d],std::fabs(v));
            }
            e.center[d]=float(0.5*lo+0.5*hi);
        }
        std::vector<pc::Interval> delta(size_t(count)*dim_);
        std::vector<double> work(size_t(count)*dim_);
        for (int i=0;i<count;++i) {
            std::vector<pc::Interval> row(dim_);
            for (int d=0;d<dim_;++d) {
                row[d]=pc::subtract(pc::Interval::point(keys[size_t(b0+i)*dim_+d]),pc::Interval::point(e.center[d]));
                delta[size_t(i)*dim_+d]=row[d];
                work[size_t(i)*dim_+d]=double(keys[size_t(b0+i)*dim_+d])-double(e.center[d]);
                e.certified_extent[d]=std::max(e.certified_extent[d],pc::magnitude(row[d]));
            }
            e.certified_radius=std::max(e.certified_radius,pc::norm_upper(row));
        }
        e.radius=pc::float_up(e.certified_radius);
        for (int d=0;d<dim_;++d) e.extent[d]=pc::float_up(e.certified_extent[d]);
        const int wanted=std::min(rank_,std::min(count,dim_));
        for (int j=0;j<wanted;++j) {
            int best=0; double best_norm=0.0;
            for (int i=0;i<count;++i) {
                double n=0.0; for (int d=0;d<dim_;++d) n=std::hypot(n,work[size_t(i)*dim_+d]);
                if (n>best_norm) { best_norm=n; best=i; }
            }
            if (!(best_norm>0.0) || !std::isfinite(best_norm)) break;
            std::vector<double> u(dim_);
            for (int d=0;d<dim_;++d) u[d]=work[size_t(best)*dim_+d]/best_norm;
            for (int it=0;it<4;++it) {
                std::vector<double> next(dim_,0.0);
                for (int i=0;i<count;++i) {
                    double p=0.0; for (int d=0;d<dim_;++d) p+=work[size_t(i)*dim_+d]*u[d];
                    for (int d=0;d<dim_;++d) next[d]+=p*work[size_t(i)*dim_+d];
                }
                for (int pass=0;pass<2;++pass) for (int k=0;k<j;++k) {
                    double p=0.0; for (int d=0;d<dim_;++d) p+=next[d]*e.eig_vecs[size_t(k)*dim_+d];
                    for (int d=0;d<dim_;++d) next[d]-=p*e.eig_vecs[size_t(k)*dim_+d];
                }
                double norm=0.0; for (double v:next) norm=std::hypot(norm,v);
                if (!(norm>0.0) || !std::isfinite(norm)) break;
                for (int d=0;d<dim_;++d) u[d]=next[d]/norm;
            }
            for (double v:u) e.eig_vecs.push_back(float(v));
            double weight=0.0;
            for (int i=0;i<count;++i) {
                double p=0.0;
                for (int d=0;d<dim_;++d)
                    p+=(double(keys[size_t(b0+i)*dim_+d])-double(e.center[d]))*e.eig_vecs[size_t(j)*dim_+d];
                weight+=p*p;
                double wp=0.0; for (int d=0;d<dim_;++d) wp+=work[size_t(i)*dim_+d]*e.eig_vecs[size_t(j)*dim_+d];
                for (int d=0;d<dim_;++d) work[size_t(i)*dim_+d]-=wp*e.eig_vecs[size_t(j)*dim_+d];
            }
            if (!std::isfinite(weight)) weight=0.0;
            e.spectral_weights.push_back(weight); e.eig_vals.push_back(pc::float_up(weight)); ++e.rank;
        }
        // Direct interval Gram residual, including all cross/orthogonality
        // terms. Cost: O(D^2*(count+rank)) at build time.
        std::vector<pc::Interval> residual; residual.reserve(size_t(dim_)*dim_);
        for (int d=0;d<dim_;++d) for (int f=0;f<dim_;++f) {
            pc::Interval r;
            for (int i=0;i<count;++i) r=pc::add(r,pc::multiply(delta[size_t(i)*dim_+d],delta[size_t(i)*dim_+f]));
            for (int j=0;j<e.rank;++j) {
                const auto outer=pc::multiply(pc::Interval::point(e.eig_vecs[size_t(j)*dim_+d]),pc::Interval::point(e.eig_vecs[size_t(j)*dim_+f]));
                r=pc::subtract(r,pc::multiply(pc::Interval::point(e.spectral_weights[j]),outer));
            }
            residual.push_back(r);
        }
        e.residual_operator_bound=pc::norm_upper(residual);
        e.rem_trace=pc::float_up(e.residual_operator_bound);
        return e;
    }
    int dim_,group_size_,rank_;
    std::vector<CStarGroupEnvelope> groups_;
    photon_cpu_detail::KeySnapshot snapshot_;
};
} // namespace strata::kernels
