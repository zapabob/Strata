#pragma once
#include <cstdint>
#include <vector>
namespace fixture {
inline float wave(unsigned i,unsigned seed){
    std::uint32_t t=(i*747796405u + seed*2891336453u);
    t ^= t>>13; t*=277803737u; t^=t>>16;
    return float(int(t%503u)-251)/128.0f;
}
struct Data {
    int n,h,d,g;
    std::vector<float> k,v,q;
    Data(int tokens,int heads,int dim,int group,int steps,int mode) : n(tokens),h(heads),d(dim),g(group),
        k(size_t(tokens+steps)*heads*dim),v(k.size()),q(size_t(steps+1)*heads*group*dim) {
        for (unsigned i=0;i<k.size();++i) {
            k[i]=wave(i,17); v[i]=wave(i,39);
            if(mode==1){ // every block has a distinct score
                int b=int(i)/(d*h*16),head=(int(i)/d)%h,axis=int(i)%d;
                k[i]=axis==0?float(b+1)/512:axis==1?float((b*53+head*17)%509)/256:0.f;
            } else if(mode==2) k[i]=0;
            else if(mode==3) {k[i]=k[i]*1.014379f;v[i]=v[i]*.779023f;}
        }
        for (unsigned i=0;i<q.size();++i) {
            q[i]=wave(i,71);
            if(mode==1) {
                int epoch=int(i)/(d*h*g),head=(int(i)/d/g)%h,axis=int(i)%d;
                q[i]=axis==(epoch/3)%2 ? (head==(epoch/6)%2 ? -1.f:1.f) : 0.f;
            }
        }
    }
};
}
