// Standalone CPU regression suite; no CUDA execution is implied.
// Compile with C++17, -O2 -fno-fast-math -frounding-math -ffp-contract=off.
// Include engine/include and run the resulting standalone executable.
#include "strata/kernels/hyper_photon_spacetime.hpp"
#include "strata/kernels/photon_cstar_nckart.hpp"
#include "strata/kernels/photon_spectral_qmc.hpp"
#include <iostream>
#include <random>
#include <string>

namespace {
int checks=0,failures=0;
std::vector<int> reference(const std::vector<float>& keys,int d,const std::vector<float>& q,int h,int k) {
    std::vector<std::pair<float,int>> scored;
    const int n=int(keys.size())/d;
    for (int b=0;b<n;++b) {
        float score=0.0f;
        for (int head=0;head<h;++head) {
            float dot=0.0f;
            for (int j=0;j<d;++j) dot+=q[size_t(head)*d+j]*keys[size_t(b)*d+j];
            if (dot>0.0f) score+=dot;
        }
        scored.push_back({score,b});
    }
    std::sort(scored.begin(),scored.end(),[](auto a,auto b) {
        return a.first!=b.first?a.first>b.first:a.second<b.second;
    });
    std::vector<int> ids;
    for (int i=0;i<std::min(std::max(0,k),n);++i) ids.push_back(scored[i].second);
    return ids;
}
void check(bool good,const std::string& name) {
    ++checks;
    if (!good) { ++failures; std::cout<<"FAIL "<<name<<"\n"; }
}
void expect_ids(const std::vector<int>& actual,const std::vector<int>& expected,const std::string& name) {
    const bool ok=actual==expected; check(ok,name);
    if (!ok) {
        std::cout<<" actual=";for (int x:actual) std::cout<<x<<",";
        std::cout<<" expected=";for (int x:expected) std::cout<<x<<",";
        std::cout<<"\n";
    }
}
void all_indexes(const std::string& name,const std::vector<float>& keys,int d,
                 const std::vector<float>& q,int h,int k,int group=16) {
    const int n=int(keys.size())/d;
    const auto expected=reference(keys,d,q,h,k);
    strata::kernels::HyperPhotonSpacetimeIndex t(d,group); t.build(keys.data(),n);
    expect_ids(t.select_topk_exact(keys.data(),n,q.data(),h,k),expected,name+"/capsule");
    expect_ids(t.select_topk_exact(keys.data(),n,q.data(),h,k),expected,name+"/temporal");
    strata::kernels::CStarNCKartHierarchy c(d,group,4); c.build(keys.data(),n);
    expect_ids(c.select_topk_exact(keys.data(),n,q.data(),h,k),expected,name+"/cstar");
    strata::kernels::SpectralSubspaceIndex s; s.build(keys.data(),n,d,std::min(d,4),2);
    expect_ids(s.select_topk_exact(keys.data(),q.data(),h,k),expected,name+"/spectral");
}
std::vector<float> from_bits(const uint32_t* p,size_t n) {
    std::vector<float> out(n);
    for (size_t i=0;i<n;++i) std::memcpy(&out[i],p+i,sizeof(float));
    return out;
}
void seed19() {
    // Fixed input bits from the independent seed-19 review. This avoids the
    // implementation-defined normal_distribution sequence on another library.
    const uint32_t kb[]={3247832609,3269003593,3262092343,1127437342,3251257222,3272758778,3265366131,1131533084,1092442813,1113830379,1106991226,3267109849,1090733674,1111353167,1104256295,3265062853,1099991044,1121003156,1114038903,3274493867,1100996781,1122458190,1115644654,3275696068,3250481695,3272197824,3264747066,1130605902,3209991376,3231297388,3223950834,1090382116,3242318256,3263970475,3256536535,1122484229,3244686388,3265684525,3258428457,1124694946,1100204384,1121312603,1114379837,3274749862,3238383106,3259080478,3252010163,1117780815,1096760985,1117881385,1110592199,3271914565,3222853323,3244112713,3237232094,1102497679,1107147184,1127716091,1120577334,3281498065,3217124277,3238786106,3231348538,1097289151,3244344422,3265438010,3258156423,1124491062,1085061460,1106898456,1099558987,3259924666,3166427268,3188400996,3180825951,1046830879,3247442385,3268440584,3261471315,1126972168,3234166717,3255753517,3248337251,1114378315,3243429816,3264775605,3257425244,1123814147,3250504809,3272213984,3264764767,1130632626,3247829452,3269000209,3262088726,1127434569,1075114175,1096259544,1089336316,3249675683,1089460241,1110282120,1103075858,3264178273,1093618380,1115532110,1108083347,3268515527,1104253976,1125622217,1118266023,3279590295,1102896620,1124640861,1117182726,3277968509,3236846980,3257693987,3250479112,1116635323,3189596791,3211058950,3204297568,1069367571,3232630593,3254506035,3247110993,1112542618};
    const uint32_t qb[]={1118155863,3267543649,3257235595,3262598841};
    const auto keys=from_bits(kb,sizeof(kb)/sizeof(*kb));
    const auto q=from_bits(qb,sizeof(qb)/sizeof(*qb));
    expect_ids(reference(keys,4,q,1,4),{1,22,6,23},"seed19/reference_fixture");
    strata::kernels::SpectralSubspaceIndex s; s.build(keys.data(),32,4,4,2);
    expect_ids(s.select_topk_exact(keys.data(),q.data(),1,4),{1,22,6,23},"seed19/rank_deficient_spectral");
}
void requested_cases() {
    constexpr int n=128,d=3,k=16;
    for (bool lower:{false,true}) {
        std::vector<float> keys(n*d,0.0f),q={1,1,1};
        for (int b=0;b<n;++b) {
            if (b<16) { keys[b*d]=1e8f;keys[b*d+1]=lower?5.0f:4.0f;keys[b*d+2]=-1e8f; }
            else keys[b*d]=lower?3.0f:6.0f;
        }
        keys[1]=lower?7.0f:5.0f;keys[d+1]=3.0f;
        all_indexes(lower?"cancellation_lower":"cancellation_upper",keys,d,q,1,k);
        keys[2*d]+=1024.0f;keys[2*d+2]-=1024.0f;
        keys[3*d]-=1024.0f;keys[3*d+2]+=1024.0f;
        all_indexes(lower?"cancellation_lower_off_axis":"cancellation_upper_off_axis",keys,d,q,1,k);
    }
    {
        std::vector<float> keys(n*d,0.0f),q={1e20f,1e20f,0};
        for (int b=0;b<n;++b) keys[b*d]=b<16?-10.0f+10.1f*float(b)/15.0f:0.6f+0.1f*float(b%16)/15.0f;
        keys[14*d]=-5;keys[14*d+1]=7;
        check(reference(keys,d,q,1,k).front()==14,"squared_norm_overflow/winner14");
        all_indexes("squared_norm_overflow",keys,d,q,1,k);
    }
    {
        std::vector<float> keys(n*d,0.0f),q={1,1,0};
        for (int b=0;b<n;++b) {
            keys[b*d]=1e8f;keys[b*d+1]=b<16?4.0f:5.0f;
            keys[b*d+2]=512.0f;
        }
        keys[1]=5;keys[d+1]=3;
        // Two nonnegative endpoints make the diameter axis exactly the third
        // coordinate. The original capsule also prunes ID 0 in this fixture.
        keys[2*d+2]=0;keys[3*d+2]=1024;
        check(reference(keys,d,q,1,k).front()==0,"nonnegative_large_tie/min_id0");
        all_indexes("nonnegative_large_tie",keys,d,q,1,k);
    }
    {
        const float u=std::ldexp(1.0f,-23);
        std::vector<float> q={1+2*u,1+u,1+3*u,1+2*u};
        std::vector<float> keys(128*2,0.0f);
        for (int b=0;b<128;++b) {
            keys[2*b]=b<16?std::ldexp(1.0f,20):0.1f;
            keys[2*b+1]=b<16?-std::ldexp(1.0f,20):0.0f;
        }
        all_indexes("rounded_subset_sum",keys,2,q,2,16);
    }
}
void exceptional_arithmetic() {
    const float mx=std::numeric_limits<float>::max();
    {
        std::vector<float> keys(128*2,0.0f),q={1e20f,1e20f};
        for (int b=0;b<128;++b) keys[2*b+1]=0.5f;
        keys[0]=1e20f;keys[1]=-1e20f; // Inf + -Inf -> NaN -> zero baseline head
        keys[2]=0;keys[3]=1;
        all_indexes("finite_inputs_intermediate_overflow",keys,2,q,1,16);
    }
    {
        std::vector<float> keys(128,1.0f),q(4,1e38f);
        keys[0]=2.0f;
        all_indexes("positive_head_sum_overflow_ties",keys,1,q,4,16);
    }
    {
        std::vector<float> keys(128),q={1e-30f};
        for (int b=0;b<128;++b) keys[b]=b<16?mx:mx*0.5f;
        all_indexes("large_finite_center",keys,1,q,1,16);
    }
    {
        std::vector<float> keys(128,0.25f),q={std::numeric_limits<float>::min()};
        std::fill(keys.begin(),keys.begin()+16,0.5f);
        all_indexes("gradual_underflow",keys,1,q,1,16);
        keys[0]=std::numeric_limits<float>::quiet_NaN();
        all_indexes("nonfinite_key_fallback",keys,1,q,1,16);
        keys[0]=1.0f;q[0]=std::numeric_limits<float>::infinity();
        all_indexes("nonfinite_query_fallback",keys,1,q,1,16);
    }
}
void cache_and_sizes() {
    std::vector<float> keys={1,2,100},q={1};
    strata::kernels::HyperPhotonSpacetimeIndex t(1,1);t.build(keys.data(),2);
    strata::kernels::CStarNCKartHierarchy c(1,1,1);c.build(keys.data(),2);
    expect_ids(t.select_topk_exact(keys.data(),3,q.data(),1,1),{2},"append/capsule");
    expect_ids(c.select_topk_exact(keys.data(),3,q.data(),1,1),{2},"append/cstar");
    strata::kernels::SpectralSubspaceIndex s;s.build(keys.data(),3,1,1,2);
    keys[0]=200;
    expect_ids(t.select_topk_exact(keys.data(),3,q.data(),1,1),{0},"mutation/capsule");
    expect_ids(c.select_topk_exact(keys.data(),3,q.data(),1,1),{0},"mutation/cstar");
    expect_ids(s.select_topk_exact(keys.data(),q.data(),1,1),{0},"mutation/spectral");
    expect_ids(t.select_topk_exact(keys.data(),1,q.data(),1,1),{0},"shrink/capsule");
    expect_ids(c.select_topk_exact(keys.data(),1,q.data(),1,1),{0},"shrink/cstar");
    all_indexes("oversized_topk",keys,1,q,1,100,2);
    all_indexes("topk_zero",keys,1,q,1,0,2);
    all_indexes("topk_negative",keys,1,q,1,-4,2);
    all_indexes("zero_heads",keys,1,{},0,2,2);
}
void useful_pruning() {
    constexpr int n=128,d=8;
    std::vector<float> keys(n*d,0.0f),q(d,0.0f);q[0]=1.0f;
    for (int b=0;b<n;++b) keys[b*d]=float(b/16)*5.0f+float(b%16)/1000.0f;
    const auto expected=reference(keys,d,q,1,16);
    strata::kernels::HyperPhotonSpacetimeIndex t(d,16);t.build(keys.data(),n);
    strata::kernels::HyperPhotonStats first,second;
    expect_ids(t.select_topk_exact(keys.data(),n,q.data(),1,16,&first),expected,"pruning/capsule_ids");
    expect_ids(t.select_topk_exact(keys.data(),n,q.data(),1,16,&second),expected,"pruning/temporal_ids");
    strata::kernels::CStarNCKartHierarchy c(d,16,4);c.build(keys.data(),n);
    int c_reads=0,s_reads=0;
    expect_ids(c.select_topk_exact(keys.data(),n,q.data(),1,16,&c_reads),expected,"pruning/cstar_ids");
    strata::kernels::SpectralSubspaceIndex s;s.build(keys.data(),n,d,2,2);
    expect_ids(s.select_topk_exact(keys.data(),q.data(),1,16,&s_reads),expected,"pruning/spectral_ids");
    check(first.l0_evals<n && first.l0_evals>=16,"pruning/capsule_scores_less_than_N");
    check(second.l1_temporal_zero_read_pruned>0,"pruning/temporal_skips_nonzero");
    check(c_reads<n && c_reads>=16,"pruning/cstar_scores_less_than_N");
    check(s_reads<n && s_reads>=16,"pruning/spectral_scores_less_than_N");
    std::cout<<"PRUNING N=128 capsule_l0="<<first.l0_evals<<" temporal_l0="<<second.l0_evals
             <<" temporal_groups="<<second.l1_temporal_zero_read_pruned<<" cstar_l0="<<c_reads
             <<" spectral_l0="<<s_reads<<" (snapshot validation still reads keys)\n";
}
void deterministic_stress() {
    std::mt19937 rng(20261207);
    for (int trial=0;trial<80;++trial) {
        const int d=3+trial%6,n=64+trial%3,h=1+trial%5,k=1+trial%19;
        const float ks=std::ldexp(1.0f,(trial%5-2)*30);
        const float qs=std::ldexp(1.0f,((trial/5)%5-2)*30);
        std::vector<float> keys(n*d),q(h*d);
        for (float& x:keys) x=float(int(rng()%2001)-1000)/64.0f*ks;
        strata::kernels::HyperPhotonSpacetimeIndex t(d,8);t.build(keys.data(),n);
        strata::kernels::CStarNCKartHierarchy c(d,8,4);c.build(keys.data(),n);
        strata::kernels::SpectralSubspaceIndex s;s.build(keys.data(),n,d,std::min(d,4),2);
        for (int step=0;step<4;++step) {
            for (float& x:q) x=float(int(rng()%2001)-1000)/128.0f*qs;
            const auto expected=reference(keys,d,q,h,k);
            const auto label="stress/"+std::to_string(trial)+"/"+std::to_string(step);
            expect_ids(t.select_topk_exact(keys.data(),n,q.data(),h,k),expected,label+"/temporal");
            expect_ids(c.select_topk_exact(keys.data(),n,q.data(),h,k),expected,label+"/cstar");
            expect_ids(s.select_topk_exact(keys.data(),q.data(),h,k),expected,label+"/spectral");
        }
    }
}
}
int main() {
    seed19();requested_cases();exceptional_arithmetic();cache_and_sizes();useful_pruning();deterministic_stress();
    std::cout<<"RESULT checks="<<checks<<" failures="<<failures<<"\n";
    return failures?1:0;
}
