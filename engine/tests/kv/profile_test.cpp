#include "strata/kv/profile.hpp"
#include <cstdio>
#include <initializer_list>

using namespace strata::kv;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr,"resident profile test failed at %d\n",__LINE__); return 1; } } while (false)

int main() {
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
