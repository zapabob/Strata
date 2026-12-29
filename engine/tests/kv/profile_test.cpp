#include "strata/muse/dispatch.hpp"
#include "strata/kv/profile.hpp"
#include <cstdio>
#include <initializer_list>

using namespace strata::kv;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr,"resident profile test failed at %d\n",__LINE__); return 1; } } while (false)

int main() {
    using strata::muse_glimmer::Runner;
    const auto choose=[](std::initializer_list<const char*> args) {
        return strata::muse_glimmer::choose_runner(int(args.size()),args.begin());
    };
    CHECK(choose({"s","--version"}) == Runner::research);
    CHECK(choose({"s","--gpus","1","--engram-dtype","hf-q8","--q4d4-map","m"}) == Runner::research);
    CHECK(choose({"s","--glimmer-image","--version"}) == Runner::image);
    CHECK(choose({"s","--glimmer-image","--gpus","2","--tp","0","--parallel","1"}) == Runner::image);
    CHECK(choose({"s","--mmproj","p","--draft","d","--slot-cache-mib","12"}) == Runner::image);
    CHECK(choose({"s","--gpus","0,1","--julietta-draft","j","--ctx","256"}) == Runner::research);
    CHECK(choose({"s","--gpu","0","--parallel","1"}) == Runner::conflict);
    CHECK(choose({"s","--gpus","0,1","--kv","auto"}) == Runner::conflict);
    CHECK(choose({"s","--gpus","0000:04:00.0","--tp","auto"}) == Runner::conflict);
    CHECK(choose({"s","--glimmer-image","--ram-budget-mib","1024"}) == Runner::conflict);
    CHECK(choose({"s","--device","0","--vision-mode","cpu"}) == Runner::conflict);
    CHECK(choose({"s","--julietta-layer0","j","--draft","d"}) == Runner::conflict);
    CHECK(choose({"s","--model","m","--glimmer-image"}) == Runner::conflict);
    CHECK(choose({"s","--glimmer-image","--glimmer-image"}) == Runner::conflict);
    for (auto family : {"qwen4exp","hy_v4_flash","qwen35","nemochonk","deepseek41","ncx",
                        "ling32","hy4","inkling2","ergo","universal","glm54","q4_lite","unspecified"}) {
        CHECK(route(family,true,true) == Route::None);
        const char* argv[] = {"s","--family",family,"--resident-kv","all"};
        CHECK(request(5,argv,true,true).error);
    }
    CHECK(route("qwen35moe", false, true) == Route::None);
    CHECK(route("muse-glimmer", true, false) == Route::None);
    const auto parse=[](std::initializer_list<const char*> args) {
        return request(int(args.size()),args.begin(),true,true);
    };
    CHECK(!parse({"s","--family","universal","--help"}).selected);
    CHECK(!parse({"s","--family","qwen35moe","--resident-kv=all"}).error);
    CHECK(!parse({"s","--family","muse-glimmer","--glimmer-image","--resident-kv","rotate256"}).error);
    CHECK(parse({"s","--family","muse-glimmer","--resident-kv","all"}).error);
    CHECK(parse({"s","--resident-kv","rotate256"}).error);
    CHECK(parse({"s","--family","qwen35moe","--resident-kv"}).error);
    CHECK(parse({"s","--family","qwen35moe","--resident-kv="}).error);
    CHECK(parse({"s","--family","qwen35moe","--resident-kv=off"}).error);
    CHECK(parse({"s","--family","qwen35moe","--resident-kv","all","--resident-kv=all"}).error);
    CHECK(parse({"s","--family","qwen35moe","--resident-kv","all","--family","qwen4exp"}).error);
    CHECK(parse({"s","--family","qwen35moe","--resident-kv","all","--fast-weight-kv-selftest"}).error);
    return 0;
}
