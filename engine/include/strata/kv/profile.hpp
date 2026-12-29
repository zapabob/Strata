#pragma once
#include <string_view>

namespace strata::kv {

// The full-attention adapter needs the model's actual representation and
// rollback contract. New families start disabled until both are implemented.
enum class Route { None, Qwen35Moe, Glimmer };
constexpr Route route(std::string_view family, bool qwen, bool glimmer) {
    return qwen && family == "qwen35moe" ? Route::Qwen35Moe :
           glimmer && family == "muse-glimmer" ? Route::Glimmer : Route::None;
}
constexpr bool policy(std::string_view s) {
    return s == "all" || s == "rotate256";
}

struct Request {
    bool selected = false;
    const char* error = nullptr;
};

// Inspect before the generic dispatch can consume an unknown option. The
// standalone entry points also validate geometry and model-specific flags.
inline Request request(int argc, const char* const* argv, bool qwen, bool glimmer) {
    constexpr std::string_view flag = "--resident-kv", prefix = "--resident-kv=";
    int flags = 0, families = 0;
    bool valid = true, test = false;
    for (int i=1; i<argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--family") ++families;
        if (arg == "--fast-weight-kv-selftest") test = true;
        if (arg == flag || arg.substr(0,prefix.size()) == prefix) {
            ++flags;
            valid = arg == flag ? i+1 < argc && policy(argv[i+1]) : policy(arg.substr(prefix.size()));
        }
    }
    if (!flags) return {};
    if (flags != 1 || !valid)
        return {true, "choose one policy, all or rotate256"};
    if (families != 1 || argc < 4 || std::string_view(argv[1]) != "--family")
        return {true, "place --family NAME first to select an explicit engine"};
    if (test) return {true, "cannot run a separate cache self-test"};
    const auto r = route(argv[2],qwen,glimmer);
    if (r == Route::None)
        return {true, "unsupported family or backend. See --resident-kv-capabilities"};
    if (r == Route::Glimmer && std::string_view(argv[3]) != "--glimmer-image")
        return {true, "use --family muse-glimmer --glimmer-image for the image-capable engine"};
    return {true, nullptr};
}

} // namespace strata::kv
