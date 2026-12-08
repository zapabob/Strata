// CPU checks of scalar helpers extracted from the real CUDA implementation.
// This validates the bound algebra. It is NOT a claim of CUDA execution/parity.
#include <algorithm>
#include <array>
#include <cassert>
#include <cfenv>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <random>
#include <vector>
#pragma STDC FENV_ACCESS ON
#ifdef __FAST_MATH__
#error "Host interval emulator requires -fno-fast-math and -frounding-math"
#endif

#define __device__
#define __forceinline__ inline
using std::fmax;
using std::fmin;
using std::fabs;

struct Round {
    int old;
    explicit Round(int mode) : old(std::fegetround()) { std::fesetround(mode); }
    ~Round() { std::fesetround(old); }
};
#define BINARY_INTRINSIC(name, mode, op) \
    double name(double x, double y) { Round r(mode); volatile double a=x, b=y; volatile double z=a op b; return z; }
BINARY_INTRINSIC(__dadd_rd, FE_DOWNWARD, +)
BINARY_INTRINSIC(__dadd_ru, FE_UPWARD, +)
BINARY_INTRINSIC(__dadd_rn, FE_TONEAREST, +)
BINARY_INTRINSIC(__dsub_rd, FE_DOWNWARD, -)
BINARY_INTRINSIC(__dsub_ru, FE_UPWARD, -)
BINARY_INTRINSIC(__dmul_rd, FE_DOWNWARD, *)
BINARY_INTRINSIC(__dmul_ru, FE_UPWARD, *)
BINARY_INTRINSIC(__dmul_rn, FE_TONEAREST, *)
BINARY_INTRINSIC(__ddiv_ru, FE_UPWARD, /)
double __dsqrt_ru(double x) { Round r(FE_UPWARD); volatile double a=x; volatile double y=std::sqrt(a); return y; }
float __double2float_ru(double x) { Round r(FE_UPWARD); volatile double a=x; volatile float y=a; return y; }
float __double2float_rd(double x) { Round r(FE_DOWNWARD); volatile double a=x; volatile float y=a; return y; }
float __double2float_rn(double x) { Round r(FE_TONEAREST); volatile double a=x; volatile float y=a; return y; }
uint32_t __float_as_uint(float x) { uint32_t b; std::memcpy(&b,&x,4); return b; }
float __uint_as_float(uint32_t b) { float x; std::memcpy(&x,&b,4); return x; }
int __double2hiint(double x) { uint64_t b; std::memcpy(&b,&x,8); return static_cast<int>(b>>32); }
#include "cuda_scalar_generated.hpp"

using Key = std::array<float,128>;
using Query = std::array<Key,4>;
struct Group { Key c{},e{}; float r=0; };
struct Bounds { float ub, lb; double joint_hi, ind_hi; };

Group build(const std::vector<Key>& keys) {
    Group g;
    bool all_valid=true;
    for (int d=0;d<128;++d) {
        float lo=keys[0][d],hi=lo;
        bool valid=true;
        for (auto& k:keys) { valid &= photon_input_certifiable(k[d]); lo=std::min(lo,k[d]); hi=std::max(hi,k[d]); }
        all_valid &= valid;
        photon_center_extent(lo,hi,valid,g.c[d],g.e[d]);
    }
    if (!all_valid) { g.r=photon_inf(); return g; }
    double r2=0;
    for (auto& k:keys) {
        double n=0;
        for (int d=0;d<128;++d) n=__dadd_ru(n,photon_distance2_up(k[d],g.c[d]));
        r2=std::max(r2,n);
    }
    g.r=photon_positive_up(__dsqrt_ru(r2));
    return g;
}
Bounds bound(const Group& g,const Query& q) {
    Bounds out{photon_inf(),0,0,0};
    if (!photon_finite(g.r)) return out;
    for (int d=0;d<128;++d) {
        if (!photon_finite(g.c[d]) || !photon_finite(g.e[d])) return out;
        for (int h=0;h<4;++h) if (!photon_input_certifiable(q[h][d])) return out;
    }
    double ind_lo=0,ind_hi=0,A=0;
    for (int h=0;h<4;++h) {
        PhotonLinear a;
        for (int d=0;d<128;++d) photon_linear_component(a,{q[h][d],q[h][d]},g.c[d],g.e[d]);
        A=__dadd_ru(A,a.abs_products);
        const auto b=photon_linear_finish(a,g.r);
        ind_lo=__dadd_rd(ind_lo,std::max(0.0,b.lo));
        ind_hi=__dadd_ru(ind_hi,std::max(0.0,b.hi));
    }
    double joint_hi=0,joint_lo=ind_lo;
    for (int mask=1;mask<16;++mask) {
        PhotonLinear a;
        for (int d=0;d<128;++d) {
            PhotonInterval qs{0,0};
            for (int h=0;h<4;++h) if (mask&(1<<h)) qs=photon_add_interval(qs,q[h][d]);
            photon_linear_component(a,qs,g.c[d],g.e[d]);
        }
        const auto b=photon_linear_finish(a,g.r);
        joint_hi=std::max(joint_hi,b.hi); joint_lo=std::max(joint_lo,b.lo);
    }
    photon_finish_bounds(joint_lo,std::min(ind_hi,joint_hi),A,out.ub,out.lb);
    out.joint_hi=joint_hi;out.ind_hi=ind_hi;
    return out;
}
float flush(float x) { return (__float_as_uint(x)&0x7fffffffu)<0x00800000u ? std::copysign(0.f,x) : x; }
float add(float a,float b,bool ftz) { if(ftz){a=flush(a);b=flush(b);} volatile float x=a+b; return ftz?flush(x):x; }
float mul(float a,float b,bool ftz) { if(ftz){a=flush(a);b=flush(b);} volatile float x=a*b; return ftz?flush(x):x; }
float fma_model(float a,float b,float c,bool ftz) {
    if(ftz){a=flush(a);b=flush(b);c=flush(c);} float x=std::fma(a,b,c); return ftz?flush(x):x;
}
// Models the actual 4-elements/lane + XOR offsets 16,8,4,2,1 topology.
// Both permitted local contraction cases are tested; CUDA harness is authoritative.
float baseline(const Key& k,const Query& q,bool fused=false,bool ftz=false,int heads=4) {
    float score=0;
    for(int h=0;h<heads;++h) {
        std::array<float,32> lane;
        for(int l=0;l<32;++l) {
            float v=mul(k[4*l],q[h][4*l],ftz);
            for(int j=1;j<4;++j) v=fused?fma_model(k[4*l+j],q[h][4*l+j],v,ftz):add(v,mul(k[4*l+j],q[h][4*l+j],ftz),ftz);
            lane[l]=v;
        }
        for(int o=16;o>0;o>>=1) { auto prev=lane; for(int l=0;l<32;++l) lane[l]=add(prev[l],prev[l^o],ftz); }
        score=add(score,lane[0]>0?lane[0]:0,ftz);
    }
    return score;
}
void encloses(const std::vector<Key>& keys,const Query& q) {
    const auto b=bound(build(keys),q);
    double suffix[5]={};
    for(int h=3;h>=0;--h){
        double n=0;for(float x:q[h])n=__dadd_ru(n,__dmul_ru(x,x));
        suffix[h]=__dadd_ru(suffix[h+1],__dsqrt_ru(n));
    }
    for(auto& k:keys){
        double n=0;for(float x:k)n=__dadd_ru(n,__dmul_ru(x,x));
        const double kn=__dsqrt_ru(n),A=__dmul_ru(kn,suffix[0]);
        for(bool fused:{false,true}) for(bool ftz:{false,true}) {
            const float s=baseline(k,q,fused,ftz);
            assert(b.lb<=s && s<=b.ub);
            // An equality cutoff can never reject this actual baseline score,
            // including after a rounded, cancellation-sensitive head prefix.
            for(int heads=0;heads<4;++heads){
                const float prefix=baseline(k,q,fused,ftz,heads);
                assert(!photon_dosa_prunable(prefix,__dmul_ru(kn,suffix[heads]),A,s));
            }
        }
    }
}
int main() {
    std::fesetround(FE_TONEAREST);
    Query q{};q[0][0]=q[0][1]=q[0][2]=1;
    Key a{},b{};a[0]=b[0]=1e8f;a[2]=b[2]=-1e8f;a[1]=5;b[1]=3;
    assert(baseline(a,q)==8 && baseline(b,q)==0);
    encloses({a,b},q);
    auto cancelled=bound(build({a,b}),q);
    assert(cancelled.ub>=8 && cancelled.lb==0);
    a[1]=7;encloses({a,b},q);assert(bound(build({a,b}),q).lb==0);

    q={};a={};a[0]=0x1p20f;a[1]=-0x1p20f;
    const float u=0x1p-23f;
    q[0][0]=1+2*u;q[0][1]=1+u;q[1][0]=1+3*u;q[1][1]=1+2*u;
    assert(baseline(a,q)==0.25f);
    auto subset=bound(build({a}),q);
    assert(subset.joint_hi>=0.25 && subset.ub>=0.25);
    PhotonInterval xs{0,0};xs=photon_add_interval(xs,q[0][0]);xs=photon_add_interval(xs,q[1][0]);
    assert(xs.lo<=2.0+5.0*u && xs.hi>=2.0+5.0*u);
    assert((double)(q[0][0]+q[1][0])!=2.0+5.0*u);
    encloses({a},q);

    // Joint bounds still tighten opposing heads, and ordinary pruning remains active.
    q={};q[0][0]=1;q[1][0]=-1;a={};b={};a[0]=1;b[0]=-1;
    auto tight=bound(build({a,b}),q);
    assert(tight.joint_hi<=1.000001 && tight.ind_hi>=2 && tight.ub<1.01f);
    assert(photon_can_prune(tight.ub,1.5f));
    encloses({a,b},q);

    float c,e;photon_center_extent(FLT_MAX,FLT_MAX,true,c,e);assert(c==FLT_MAX&&e==0);
    photon_center_extent(-FLT_MAX,FLT_MAX,true,c,e);assert(c==0&&e==FLT_MAX);
    a={};b={};a[0]=FLT_MAX;b[0]=-FLT_MAX;a[1]=FLT_MAX;b[1]=-FLT_MAX;
    auto huge=build({a,b});assert(std::isinf(huge.r));
    q={};q[0][0]=2;a={};a[0]=FLT_MAX;
    auto overflow=bound(build({a}),q);assert(std::isinf(overflow.ub)&&overflow.lb==0);
    assert(!photon_score_certifiable((double)FLT_MAX));

    // Input subnormals, NaNs, infinity and unprovable metadata fail closed.
    a={};a[0]=std::numeric_limits<float>::denorm_min();
    assert(!photon_input_certifiable(a[0]));assert(std::isinf(build({a}).r));
    a[0]=std::numeric_limits<float>::quiet_NaN();assert(std::isinf(build({a}).r));
    a[0]=photon_inf();assert(std::isinf(build({a}).r));
    a={};q={};q[0][0]=std::numeric_limits<float>::denorm_min();
    assert(std::isinf(bound(build({a}),q).ub));
    assert(photon_positive_up(0x1p-149)==FLT_MIN && photon_positive_down(0x1p-149)==0);

    const float inf=photon_inf(),nan=std::numeric_limits<float>::quiet_NaN();
    for(float tau:{inf,-inf,nan,0.f,-1.f}) {
        assert(!photon_can_prune(0,tau));assert(photon_keep_group(-1,tau,false));
        assert(!photon_dosa_prunable(0,0,0,tau));
    }
    assert(photon_lower_order_key(inf)==0x80000000u && photon_lower_order_key(nan)==0x80000000u);
    assert(photon_lower_order_key(-1)==0x80000000u && photon_lower_order_key(10)>0x80000000u);
    assert(photon_threshold_merge(inf,10)==-1 && photon_threshold_merge(10,nan)==-1);
    assert(photon_threshold_merge(-1,10)==10);
    assert(!photon_can_prune(10,10)&&photon_keep_group(10,10,false));
    assert(photon_keep_group(nan,10,false)&&photon_keep_group(inf,10,false));
    assert(photon_keep_group(-1,10,true)&&!photon_keep_group(-1,10,false));
    assert(photon_dosa_prunable(0,1,1,2));
    assert(!photon_dosa_prunable(0,1,1,1));
    assert(!photon_dosa_prunable(0,0,(double)FLT_MAX,1));

    // Deterministic stress over cancellation, broad scales, underflow and 128 dimensions.
    std::mt19937 rng(0x5ca1ab1e);
    for(int trial=0;trial<128;++trial) {
        std::vector<Key> keys(2+trial%5);q={};
        const int ke=(int)(rng()%161)-80,qe=(int)(rng()%121)-60;
        for(auto& k:keys) for(float& v:k) v=std::ldexp((float)((int)(rng()%2001)-1000)/1024,ke);
        for(auto& h:q) for(float& v:h) v=std::ldexp((float)((int)(rng()%2001)-1000)/1024,qe);
        encloses(keys,q);
    }
    // Positive underflow products and cancellation of normal products with FTZ on/off.
    q={};a={};for(int d=0;d<128;++d){a[d]=FLT_MIN;q[0][d]=0.5f;q[1][d]=-0.5f;}
    encloses({a},q);
    std::cout<<"PASS: production CUDA scalar bounds; cancellation/subset/radius/overflow/FTZ/threshold/DoSA; 128 deterministic stress groups.\n"
             <<"CPU warp models passed; actual CUDA kernels have NOT run in this test.\n";
}
