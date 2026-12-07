#pragma once
// CPU capsule / temporal certificates for the sequential FP32 ReLU score.
// See photon_cpu_bounds.hpp for arithmetic assumptions and error handling.
// The capsule uses explicit reconstruction residuals. Its finite-precision
// axis need not be exactly unit length or orthogonal to those residuals.
#include "photon_cpu_bounds.hpp"

namespace strata::kernels {
struct TropicalBipolarCapsule {
    int start_block=0, count=0;
    std::vector<float> p_neg,p_pos,u_axis;
    float axis_len=0.0f,r_perp=0.0f,max_key_norm=0.0f;
    float prev_ub=-1.0f,prev_lb=-1.0f;
    std::vector<float> center;
    std::vector<double> max_abs;
    double a_min=0.0,a_max=0.0,residual_radius=0.0,axis_residual=0.0,key_norm=0.0;
};
struct HyperPhotonStats {
    int l0_evals=0;
    // Counts groups avoiding spatial/L0 work AFTER snapshot validation.
    // select_topk_exact still scans key bytes to detect in-place mutation.
    int l1_temporal_zero_read_pruned=0,l1_spatial_pruned=0;
    double avg_bound_width=0.0;
};
class HyperPhotonSpacetimeIndex {
public:
    explicit HyperPhotonSpacetimeIndex(int dim=128,int group_size=16):dim_(dim),group_size_(group_size) {
        if (dim<=0 || group_size<=0) throw std::invalid_argument("invalid PHOTON dimensions");
    }
    void build(const float* keys,int n_blocks) {
        capsules_.clear(); reset_temporal_cache(); snapshot_.capture(keys,n_blocks,dim_);
        if (n_blocks<=0 || !snapshot_.finite || !photon_cpu_detail::arithmetic_supported()) return;
        for (int b=0;b<n_blocks;b+=std::min(group_size_,n_blocks-b))
            capsules_.push_back(build_capsule(keys,b,std::min(group_size_,n_blocks-b)));
    }
    void reset_temporal_cache() {
        has_prev_=false; prev_q_.clear();
        for (auto& c:capsules_) { c.prev_ub=-1.0f; c.prev_lb=-1.0f; }
    }
    std::vector<int> select_topk_exact(const float* keys,int n_blocks,const float* q_heads,
                                      int n_heads,int topk,HyperPhotonStats* stats=nullptr) {
        namespace pc=photon_cpu_detail;
        if (stats) *stats=HyperPhotonStats{};
        if (n_blocks<=0 || topk<=0) return {};
        if (!keys || (n_heads>0 && !q_heads) || n_heads<0) throw std::invalid_argument("invalid PHOTON input");
        // Count, address-independent contents, and shape are validated. Append
        // and same-pointer edits rebuild spatial metadata AND temporal caches.
        if (!snapshot_.matches(keys,n_blocks,dim_)) build(keys,n_blocks);
        const int keep=std::min(topk,n_blocks);
        if (!pc::arithmetic_supported() || !snapshot_.finite || n_heads==0 ||
            !pc::all_finite(q_heads,size_t(n_heads)*dim_) || capsules_.empty() || keep==n_blocks) {
            reset_temporal_cache(); int reads=0;
            auto ids=pc::full_topk(keys,n_blocks,dim_,q_heads,n_heads,keep,&reads);
            if (stats) stats->l0_evals=reads;
            return ids;
        }
        const bool temporal=has_prev_ && prev_q_.size()==size_t(n_heads)*dim_;
        const bool same_q=temporal && std::memcmp(q_heads,prev_q_.data(),prev_q_.size()*sizeof(float))==0;
        const double dq=temporal&&!same_q?query_delta_bound(q_heads,n_heads):0.0;
        std::vector<pc::ScoreRange> tb(capsules_.size(),pc::ScoreRange::unknown());
        std::vector<float> temporal_lbs;
        if (temporal) for (size_t g=0;g<capsules_.size();++g) {
            const auto& c=capsules_[g];
            if (c.prev_lb>=0.0f && c.prev_ub>=c.prev_lb) {
                if (same_q) tb[g]={c.prev_lb,c.prev_ub};
                else {
                    double dt=pc::mul_up(c.key_norm,dq);
                    dt=pc::add_up(dt,pc::score_error(q_heads,n_heads,dim_,c.max_abs));
                    dt=pc::add_up(dt,pc::score_error(prev_q_.data(),n_heads,dim_,c.max_abs));
                    if (std::isfinite(dt)) tb[g]={
                        std::max(0.0f,pc::float_down(pc::down(double(c.prev_lb)-dt))),
                        pc::float_up(pc::up(double(c.prev_ub)+dt))};
                }
            }
            if (c.count==group_size_) temporal_lbs.push_back(tb[g].lo);
        }
        const float tau_tmp=pc::group_cutoff(temporal_lbs,keep,group_size_);
        std::vector<pc::ScoreRange> bounds(capsules_.size());
        std::vector<uint8_t> temporal_skip(capsules_.size(),0);
        std::vector<float> full_lbs;
        int temporal_pruned=0; double widths=0.0;
        for (size_t g=0;g<capsules_.size();++g) {
            const auto& c=capsules_[g];
            if (tb[g].hi<tau_tmp) {
                bounds[g]=tb[g]; temporal_skip[g]=1; ++temporal_pruned;
            } else {
                pc::ScoreRange spatial;
                for (int h=0;h<n_heads;++h) {
                    const float* q=q_heads+size_t(h)*dim_;
                    const auto qc=pc::dot(q,c.center.data(),dim_);
                    const auto qu=pc::dot(q,c.u_axis.data(),dim_);
                    const auto along=pc::add(qc,pc::multiply({c.a_min,c.a_max},qu));
                    double qu_mid=0.0,uu=0.0;
                    for (int d=0;d<dim_;++d) {
                        qu_mid+=double(q[d])*double(c.u_axis[d]);
                        uu+=double(c.u_axis[d])*double(c.u_axis[d]);
                    }
                    const double beta=uu>0.0?qu_mid/uu:0.0;
                    std::vector<pc::Interval> q_perp(dim_);
                    for (int d=0;d<dim_;++d)
                        q_perp[d]=pc::subtract(pc::Interval::point(q[d]),
                            pc::multiply(pc::Interval::point(beta),pc::Interval::point(c.u_axis[d])));
                    // For any beta: q.r=(q-beta*u).r+beta*(u.r). The second
                    // term explicitly accounts for axis/residual nonorthogonality.
                    double err=pc::mul_up(pc::norm_upper(q_perp),c.residual_radius);
                    err=pc::add_up(err,pc::mul_up(std::fabs(beta),c.axis_residual));
                    spatial=pc::add_heads(spatial,
                        pc::head_range(pc::widen(along,err),pc::abs_dot_upper(q,c.max_abs),dim_));
                }
                bounds[g]=pc::intersect(spatial,tb[g]);
            }
            widths+=pc::width(bounds[g]);
            if (c.count==group_size_) full_lbs.push_back(bounds[g].lo);
        }
        const float tau=std::max(tau_tmp,pc::group_cutoff(full_lbs,keep,group_size_));
        std::vector<std::pair<float,int>> scored;
        int reads=0,spatial_pruned=0;
        for (size_t g=0;g<capsules_.size();++g) {
            auto& c=capsules_[g];
            if (temporal_skip[g] || bounds[g].hi<tau) {
                if (!temporal_skip[g]) ++spatial_pruned;
                c.prev_ub=bounds[g].hi; c.prev_lb=bounds[g].lo; continue;
            }
            float lo=std::numeric_limits<float>::infinity(),hi=0.0f;
            for (int i=0;i<c.count;++i) {
                const int b=c.start_block+i;
                const float s=pc::exact_score(keys+size_t(b)*dim_,q_heads,n_heads,dim_);
                lo=std::min(lo,s); hi=std::max(hi,s); scored.push_back({s,b}); ++reads;
            }
            c.prev_lb=lo; c.prev_ub=hi;
        }
        prev_q_.assign(q_heads,q_heads+size_t(n_heads)*dim_); has_prev_=true;
        if (stats) {
            stats->l0_evals=reads; stats->l1_spatial_pruned=spatial_pruned;
            stats->l1_temporal_zero_read_pruned=temporal_pruned;
            stats->avg_bound_width=widths/double(capsules_.size());
        }
        return pc::top_ids(scored,keep);
    }
private:
    double query_delta_bound(const float* q,int heads) const {
        namespace pc=photon_cpu_detail;
        double result=0.0;
        if (heads<=4) {
            // Accumulate exact-input differences in outward intervals. Rounding
            // q_h-prev_h or a cancelling subset to float invalidates this bound.
            for (int mask=1;mask<(1<<heads);++mask) {
                std::vector<pc::Interval> delta(dim_);
                for (int h=0;h<heads;++h) if (mask&(1<<h))
                    for (int d=0;d<dim_;++d)
                        delta[d]=pc::add(delta[d],pc::subtract(pc::Interval::point(q[size_t(h)*dim_+d]),
                                                            pc::Interval::point(prev_q_[size_t(h)*dim_+d])));
                result=std::max(result,pc::norm_upper(delta));
            }
        } else {
            for (int h=0;h<heads;++h) {
                std::vector<pc::Interval> delta(dim_);
                for (int d=0;d<dim_;++d)
                    delta[d]=pc::subtract(pc::Interval::point(q[size_t(h)*dim_+d]),
                                         pc::Interval::point(prev_q_[size_t(h)*dim_+d]));
                result=pc::add_up(result,pc::norm_upper(delta));
            }
        }
        return result;
    }
    TropicalBipolarCapsule build_capsule(const float* keys,int b0,int count) const {
        namespace pc=photon_cpu_detail;
        TropicalBipolarCapsule c; c.start_block=b0; c.count=count;
        c.center.assign(dim_,0.0f); c.u_axis.assign(dim_,0.0f);
        c.p_neg.resize(dim_); c.p_pos.resize(dim_); c.max_abs.assign(dim_,0.0);
        for (int d=0;d<dim_;++d) {
            double sum=0.0;
            for (int i=0;i<count;++i) {
                const double v=keys[size_t(b0+i)*dim_+d]; sum+=v;
                c.max_abs[d]=std::max(c.max_abs[d],std::fabs(v));
            }
            const double limit=double(std::numeric_limits<float>::max());
            c.center[d]=float(std::max(-limit,std::min(limit,sum/double(count))));
        }
        auto distance=[&](int a,int b) {
            double n=0.0;
            for (int d=0;d<dim_;++d) n=std::hypot(n,double(keys[size_t(b0+a)*dim_+d])-double(keys[size_t(b0+b)*dim_+d]));
            return n;
        };
        int i1=0,i2=0; double best=-1.0;
        for (int i=0;i<count;++i) { const double n=distance(0,i); if (n>best) { best=n; i1=i; } }
        best=-1.0;
        for (int i=0;i<count;++i) { const double n=distance(i1,i); if (n>best) { best=n; i2=i; } }
        if (best>0.0 && std::isfinite(best))
            for (int d=0;d<dim_;++d)
                c.u_axis[d]=float((double(keys[size_t(b0+i2)*dim_+d])-double(keys[size_t(b0+i1)*dim_+d]))/best);
        double uu=0.0; for (float u:c.u_axis) uu+=double(u)*double(u);
        c.a_min=pc::infinity(); c.a_max=-pc::infinity();
        for (int i=0;i<count;++i) {
            const float* k=keys+size_t(b0+i)*dim_;
            c.key_norm=std::max(c.key_norm,pc::norm_upper(k,dim_));
            double p=0.0;
            for (int d=0;d<dim_;++d) p+=(double(k[d])-double(c.center[d]))*double(c.u_axis[d]);
            const double a=uu>0.0?p/uu:0.0;
            c.a_min=std::min(c.a_min,a); c.a_max=std::max(c.a_max,a);
            std::vector<pc::Interval> residual(dim_); pc::Interval axis_dot;
            for (int d=0;d<dim_;++d) {
                residual[d]=pc::subtract(pc::subtract(pc::Interval::point(k[d]),pc::Interval::point(c.center[d])),
                    pc::multiply(pc::Interval::point(a),pc::Interval::point(c.u_axis[d])));
                axis_dot=pc::add(axis_dot,pc::multiply(pc::Interval::point(c.u_axis[d]),residual[d]));
            }
            c.residual_radius=std::max(c.residual_radius,pc::norm_upper(residual));
            c.axis_residual=std::max(c.axis_residual,pc::magnitude(axis_dot));
        }
        // Compatibility/display fields only; certificates use center + [a_min,
        // a_max] * axis directly, avoiding rounded endpoint reconstruction.
        for (int d=0;d<dim_;++d) {
            c.p_neg[d]=pc::float_up(double(c.center[d])+c.a_min*double(c.u_axis[d]));
            c.p_pos[d]=pc::float_up(double(c.center[d])+c.a_max*double(c.u_axis[d]));
        }
        c.axis_len=pc::float_up(pc::up(c.a_max-c.a_min));
        c.r_perp=pc::float_up(c.residual_radius); c.max_key_norm=pc::float_up(c.key_norm);
        return c;
    }
    int dim_,group_size_;
    std::vector<TropicalBipolarCapsule> capsules_;
    std::vector<float> prev_q_;
    bool has_prev_=false;
    photon_cpu_detail::KeySnapshot snapshot_;
};
} // namespace strata::kernels
