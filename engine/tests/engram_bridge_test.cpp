#include "../../tools/ds4_to_qwen4_engram/d4q4_rank.hpp"
#include <iostream>
#include <sstream>
#include <vector>
int main(int argc,char** argv) {
    if (argc!=3) return 2;
    d4q4_map_t m{};
    strata::d4q4::RankedMap ranked;
    const uint32_t vocab=static_cast<uint32_t>(std::stoul(argv[2]));
    if (!ranked.load(argv[1],vocab,m,true)) return 3;
    if (!strata::d4q4::compatible_1214(m,vocab) ||
        strata::d4q4::compatible_1214(m,vocab+1)) return 4;
    std::string line;
    while (std::getline(std::cin,line)) {
        std::istringstream in(line);
        std::vector<int32_t> ids;
        for (int32_t tid;in>>tid;) ids.push_back(tid);
        d4q4_dse1_lookup_t out{};
        if (!ranked.lookup(m,ids.data(),ids.size(),out)) {
            std::cout<<"-\n";
            continue;
        }
        std::cout<<out.ctok;
        for (uint32_t l=0;l<out.nl;++l)
            for (uint32_t i=0;i<out.cols;++i) std::cout<<' '<<out.row_ids[l][i];
        std::cout<<'\n';
    }
    d4q4_map_free(&m);
    return 0;
}
