#pragma once
// Conservative CPU certificates for the sequential FP32 score used below.
// Contract: IEEE binary32/binary64, round-to-nearest, gradual underflow, and no
// unsafe reassociation/fast-math. Bounds include FP32 product/addition error;
// real-arithmetic geometric containment alone does not enclose an FP32 dot.
// Unknown/overflowing arithmetic returns an unbounded certificate, never zero.
#include <algorithm>
#include <cfenv>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

namespace strata::kernels::photon_cpu_detail {

inline double infinity() { return std::numeric_limits<double>::infinity(); }
inline double up(double x) { return std::nextafter(x, infinity()); }
inline double down(double x) { return std::nextafter(x, -infinity()); }
inline double add_up(double a, double b) { return up(a + b); }
inline double mul_up(double a, double b) {
    if (a == 0.0 || b == 0.0) return 0.0;
    return up(a * b);
}
inline double div_up(double a, double b) { return up(a / b); }

inline bool arithmetic_supported() {
#if defined(__FAST_MATH__) || (defined(__FINITE_MATH_ONLY__) && __FINITE_MATH_ONLY__) || FLT_EVAL_METHOD != 0
    return false;
#else
    if (!std::numeric_limits<float>::is_iec559 || !std::numeric_limits<double>::is_iec559 ||
        std::numeric_limits<float>::digits != 24 || std::numeric_limits<double>::digits != 53 ||
        std::fegetround() != FE_TONEAREST) return false;
    // Detect FTZ/DAZ without changing the caller's floating-point environment.
    volatile float smallest = std::numeric_limits<float>::denorm_min();
    volatile float one = 1.0f;
    volatile float product = smallest * one;
    return product > 0.0f && product == smallest;
#endif
}

struct Interval {
    double lo = 0.0, hi = 0.0;
    static Interval point(double x) { return {x, x}; }
    static Interval whole() { return {-infinity(), infinity()}; }
    bool finite() const { return std::isfinite(lo) && std::isfinite(hi) && lo <= hi; }
};
inline Interval add(Interval a, Interval b) {
    const Interval r{down(a.lo + b.lo), up(a.hi + b.hi)};
    return r.finite() ? r : Interval::whole();
}
inline Interval subtract(Interval a, Interval b) {
    return add(a, {-b.hi, -b.lo});
}
inline Interval multiply(Interval a, Interval b) {
    if (!a.finite() || !b.finite()) return Interval::whole();
    const double p[] = {a.lo*b.lo, a.lo*b.hi, a.hi*b.lo, a.hi*b.hi};
    const auto mm = std::minmax_element(p, p+4);
    const Interval r{down(*mm.first), up(*mm.second)};
    return r.finite() ? r : Interval::whole();
}
inline double magnitude(Interval a) { return std::max(std::fabs(a.lo), std::fabs(a.hi)); }
inline Interval widen(Interval a, double e) {
    if (!a.finite() || !std::isfinite(e) || e < 0.0) return Interval::whole();
    return {down(a.lo-e), up(a.hi+e)};
}
inline Interval dot(const float* a, const float* b, int n) {
    Interval s;
    for (int i=0; i<n; ++i) s=add(s, multiply(Interval::point(a[i]), Interval::point(b[i])));
    return s;
}

// Scaled direct norm, including interval uncertainty. No ||x||^2 - ||Px||^2
// subtraction, so finite 1e20 inputs cannot become Inf - Inf and then zero.
inline double norm_upper(const std::vector<Interval>& x) {
    double scale = 0.0;
    for (const auto& a : x) {
        if (!a.finite()) return infinity();
        scale = std::max(scale, magnitude(a));
    }
    if (scale == 0.0) return 0.0;
    double sum = 0.0;
    for (const auto& a : x) {
        const double v = div_up(magnitude(a), scale);
        sum = add_up(sum, mul_up(v,v));
    }
    return mul_up(scale, up(std::sqrt(sum)));
}
inline double norm_upper(const float* x, int n) {
    std::vector<Interval> v(n);
    for (int i=0; i<n; ++i) v[i]=Interval::point(x[i]);
    return norm_upper(v);
}
inline double abs_dot_upper(const float* q, const std::vector<double>& max_abs) {
    double a=0.0;
    for (size_t d=0; d<max_abs.size(); ++d)
        a=add_up(a, mul_up(std::fabs(double(q[d])), max_abs[d]));
    return a;
}

// Standard gamma_m bound plus an absolute gradual-underflow term. Requiring
// A + error <= FLT_MAX also excludes every intermediate FP32 overflow. If that
// cannot be proved, the caller keeps the candidate and executes the baseline.
inline double fp32_error(double a, double operations) {
    if (!(a >= 0.0) || !std::isfinite(a)) return infinity();
    constexpr double unit = 0x1p-24;
    const double nu=mul_up(operations, unit);
    if (!(nu < 0.5)) return infinity();
    const double denom=down(1.0-nu);
    const double underflow=mul_up(operations, double(std::numeric_limits<float>::denorm_min()));
    const double e=div_up(add_up(mul_up(nu,a), underflow), denom);
    if (!std::isfinite(e) || add_up(a,e) > double(std::numeric_limits<float>::max())) return infinity();
    return e;
}
inline float float_down(double x) {
    if (std::isnan(x)) return -std::numeric_limits<float>::infinity();
    if (x > double(std::numeric_limits<float>::max())) return std::numeric_limits<float>::max();
    if (x < -double(std::numeric_limits<float>::max())) return -std::numeric_limits<float>::infinity();
    float f=static_cast<float>(x);
    if (double(f)>x) f=std::nextafter(f, -std::numeric_limits<float>::infinity());
    return f;
}
inline float float_up(double x) {
    if (std::isnan(x)) return std::numeric_limits<float>::infinity();
    if (x > double(std::numeric_limits<float>::max())) return std::numeric_limits<float>::infinity();
    if (x < -double(std::numeric_limits<float>::max())) return -std::numeric_limits<float>::max();
    float f=static_cast<float>(x);
    if (double(f)<x) f=std::nextafter(f, std::numeric_limits<float>::infinity());
    return f;
}
struct ScoreRange {
    float lo=0.0f, hi=0.0f;
    static ScoreRange unknown() { return {0.0f, std::numeric_limits<float>::infinity()}; }
};
inline ScoreRange head_range(Interval real_dot, double abs_products, int dim) {
    const auto r=widen(real_dot, fp32_error(abs_products, 2.0*dim));
    if (!r.finite()) return ScoreRange::unknown();
    return {std::max(0.0f,float_down(r.lo)), std::max(0.0f,float_up(r.hi))};
}
inline ScoreRange add_heads(ScoreRange a, ScoreRange b) {
    // Directed conversion encloses the actual FP32 head-sum rounding as well.
    return {std::max(0.0f, float_down(down(double(a.lo)+double(b.lo)))),
            float_up(up(double(a.hi)+double(b.hi)))};
}
inline ScoreRange intersect(ScoreRange a, ScoreRange b) {
    ScoreRange r{std::max(a.lo,b.lo), std::min(a.hi,b.hi)};
    if (std::isnan(r.lo) || std::isnan(r.hi) || r.lo>r.hi) return ScoreRange::unknown();
    return r;
}
inline double width(ScoreRange a) { return a.lo == a.hi ? 0.0 : double(a.hi)-double(a.lo); }

inline bool all_finite(const float* p, size_t n) {
    for (size_t i=0; i<n; ++i) if (!std::isfinite(p[i])) return false;
    return true;
}
struct KeySnapshot {
    std::vector<float> values;
    int count=0, dim=0;
    bool finite=true;
    void capture(const float* keys, int n, int d) {
        count=std::max(0,n); dim=d;
        if (count && !keys) throw std::invalid_argument("PHOTON keys must not be null");
        values.clear();
        if (count) values.assign(keys, keys+size_t(count)*dim);
        finite=all_finite(values.data(), values.size());
    }
    bool matches(const float* keys, int n, int d) const {
        return keys && n==count && d==dim &&
            (values.empty() || std::memcmp(keys, values.data(), values.size()*sizeof(float))==0);
    }
};

inline float exact_score(const float* key, const float* queries, int heads, int dim) {
    float score=0.0f;
    for (int h=0; h<heads; ++h) {
        const float* q=queries+size_t(h)*dim;
        float s=0.0f;
        for (int d=0; d<dim; ++d) s+=q[d]*key[d];
        // This deliberately preserves the supplied baseline's NaN-head policy.
        if (s>0.0f) score+=s;
    }
    return score;
}
inline std::vector<int> top_ids(std::vector<std::pair<float,int>>& scored, int topk) {
    const int keep=std::min(std::max(0,topk), int(scored.size()));
    std::partial_sort(scored.begin(), scored.begin()+keep, scored.end(), [](auto a, auto b) {
        // A total order even if a nonstandard caller/compiler produces NaN.
        const bool an=std::isnan(a.first), bn=std::isnan(b.first);
        if (an != bn) return !an;
        if (an) return a.second<b.second;
        return a.first!=b.first ? a.first>b.first : a.second<b.second;
    });
    std::vector<int> ids; ids.reserve(keep);
    for (int i=0; i<keep; ++i) ids.push_back(scored[i].second);
    return ids;
}
inline std::vector<int> full_topk(const float* keys, int n, int dim, const float* q,
                                 int heads, int topk, int* reads=nullptr) {
    if (reads) *reads=0;
    if (n<=0 || topk<=0) return {};
    if (!keys || (heads>0 && !q) || heads<0) throw std::invalid_argument("invalid PHOTON input");
    std::vector<std::pair<float,int>> scored; scored.reserve(n);
    for (int b=0; b<n; ++b) scored.push_back({exact_score(keys+size_t(b)*dim,q,heads,dim),b});
    if (reads) *reads=n;
    return top_ids(scored,topk);
}
inline float group_cutoff(std::vector<float> lbs, int keep, int group_size) {
    const int need=keep/group_size+(keep%group_size!=0);
    if (need<=0 || int(lbs.size())<need) return -1.0f;
    std::nth_element(lbs.begin(),lbs.begin()+need-1,lbs.end(),std::greater<float>());
    return lbs[need-1];
}

// Uniform error between the real ReLU sum and the FP32 reference score. Used
// on BOTH ends of a temporal comparison; a real Lipschitz bound alone is not
// a bound on the difference of two rounded scores.
inline double score_error(const float* q, int heads, int dim, const std::vector<double>& max_abs) {
    double dot_errors=0.0, rounded_magnitude=0.0;
    for (int h=0; h<heads; ++h) {
        const double a=abs_dot_upper(q+size_t(h)*dim,max_abs);
        const double e=fp32_error(a,2.0*dim);
        if (!std::isfinite(e)) return infinity();
        dot_errors=add_up(dot_errors,e);
        rounded_magnitude=add_up(rounded_magnitude,add_up(a,e));
    }
    return add_up(dot_errors,fp32_error(rounded_magnitude,double(heads)));
}

} // namespace strata::kernels::photon_cpu_detail
