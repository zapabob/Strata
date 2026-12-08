// Independent API-level regression fixtures. CPU FP32 oracle, not a CUDA test.
// Compile: c++ -std=c++17 -O2 -ffp-contract=off -Iengine/include <this-file> -o hp_reference
#include "strata/kernels/hyper_photon_spacetime.hpp"
#include "strata/kernels/photon_cstar_nckart.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <random>
#include <string>
#include <vector>

namespace {
constexpr int D = 128, H = 4, N = 128, K = 16, G = 16;
struct Fixture {
    std::string name;
    std::vector<float> keys = std::vector<float>(N * D, 0.0f);
    std::vector<float> queries = std::vector<float>(H * D, 0.0f);
};
float score(const Fixture& f, int b) {
    float s = 0;
    for (int h = 0; h < H; ++h) {
        float d = 0;
        for (int j = 0; j < D; ++j) d += f.queries[h * D + j] * f.keys[b * D + j];
        if (d > 0) s += d;
    }
    return s;
}
std::vector<int> oracle(const Fixture& f) {
    std::vector<std::pair<float, int>> v;
    for (int i = 0; i < N; ++i) v.emplace_back(score(f, i), i);
    std::sort(v.begin(), v.end(), [](auto a, auto b) {
        return a.first != b.first ? a.first > b.first : a.second < b.second;
    });
    std::vector<int> ids;
    for (int i = 0; i < K; ++i) ids.push_back(v[i].second);
    return ids;
}
int checks = 0, failures = 0;
void check(const std::string& name, const std::vector<int>& actual,
           const std::vector<int>& expected) {
    ++checks;
    const bool ok = actual == expected;
    failures += !ok;
    std::cout << (ok ? "PASS " : "FAIL ") << name;
    if (!ok) {
        std::cout << " actual=";
        for (auto x : actual) std::cout << x << ',';
        std::cout << " expected=";
        for (auto x : expected) std::cout << x << ',';
    }
    std::cout << '\n';
}
void run(const Fixture& f) {
    const auto ref = oracle(f);
    strata::kernels::HyperPhotonSpacetimeIndex temporal(D, G);
    temporal.build(f.keys.data(), N);
    check(f.name + "/spacetime/first", temporal.select_topk_exact(f.keys.data(), N,
          f.queries.data(), H, K), ref);
    // Repeated queries exercise the cached cone without introducing another oracle.
    for (int t = 1; t <= 2; ++t)
        check(f.name + "/spacetime/cached" + std::to_string(t),
              temporal.select_topk_exact(f.keys.data(), N, f.queries.data(), H, K), ref);
    strata::kernels::CStarNCKartHierarchy spectral(D, G, 4);
    spectral.build(f.keys.data(), N);
    check(f.name + "/cstar", spectral.select_topk_exact(f.keys.data(), N,
          f.queries.data(), H, K), ref);
}
Fixture cancellation(bool lower, bool off_axis) {
    Fixture f;
    f.name = std::string(lower ? "cancellation_lower" : "cancellation_upper") +
             (off_axis ? "_off_axis" : "_two_points");
    f.queries[0] = f.queries[1] = f.queries[2] = 1;
    const float middle = lower ? 5.f : 4.f;
    for (int b = 0; b < N; ++b) {
        if (b < G) {
            f.keys[b * D] = 1e8f;
            f.keys[b * D + 1] = middle;
            f.keys[b * D + 2] = -1e8f;
        } else f.keys[b * D] = lower ? 3.f : 6.f;
    }
    f.keys[1] = lower ? 7.f : 5.f;
    f.keys[D + 1] = 3.f;
    if (off_axis) {
        // Three nonzero key coordinates; the dominant axis is orthogonal to q.
        f.keys[2 * D] += 1024.f;
        f.keys[2 * D + 2] -= 1024.f;
        f.keys[3 * D] -= 1024.f;
        f.keys[3 * D + 2] += 1024.f;
    }
    return f;
}
Fixture squared_overflow() {
    Fixture f; f.name = "finite_score_squared_norm_overflow";
    f.queries[0] = f.queries[1] = 1e20f;
    for (int b = 0; b < N; ++b)
        f.keys[b * D] = b < G ? -10.f + 10.1f * float(b) / 15.f :
                                      0.6f + 0.1f * float(b % G) / 15.f;
    f.keys[14 * D] = -5.f; f.keys[14 * D + 1] = 7.f;
    return f;
}
Fixture nonnegative_tie() {
    Fixture f; f.name = "nonnegative_large_tie_min_id";
    f.queries[0] = f.queries[1] = 1.f;
    for (int b = 0; b < N; ++b) {
        f.keys[b * D] = 1e8f;
        f.keys[b * D + 1] = b < G ? 4.f : 5.f;
    }
    f.keys[1] = 5.f; f.keys[D + 1] = 3.f;
    f.keys[2 * D + 2] = 1024.f;  // dominant third-coordinate axis; all inputs >= 0
    return f;
}
Fixture subset_sum_rounding() {
    Fixture f; f.name = "rounded_subset_query";
    const float u = std::ldexp(1.f, -23);
    f.queries[0] = 1 + 2 * u; f.queries[1] = 1 + u;
    f.queries[D] = 1 + 3 * u; f.queries[D + 1] = 1 + 2 * u;
    for (int b = 0; b < N; ++b) {
        f.keys[b * D] = b < G ? std::ldexp(1.f, 20) : 0.1f;
        if (b < G) f.keys[b * D + 1] = -std::ldexp(1.f, 20);
    }
    return f;
}
}
int main() {
    run(cancellation(false, false));
    run(cancellation(true, false));
    run(cancellation(false, true));
    run(cancellation(true, true));
    run(squared_overflow());
    run(nonnegative_tie());
    run(subset_sum_rounding());
    {
        float keys[] = {1, 2, 100}, q[] = {1};
        strata::kernels::HyperPhotonSpacetimeIndex t(1, 1);
        t.build(keys, 2);
        check("appended_keys", t.select_topk_exact(keys, 3, q, 1, 1), {2});
        keys[0] = 200;
        check("mutated_keys_same_pointer", t.select_topk_exact(keys, 3, q, 1, 1), {0});
    }
    {
        Fixture f; f.name = "changing_query_sequence";
        std::mt19937 rng(7102026);
        for (int b = 0; b < N; ++b)
            for (int d = 0; d < 8; ++d)
                f.keys[b * D + d] = float(int(rng() % 2001) - 1000) / 64.f;
        strata::kernels::HyperPhotonSpacetimeIndex t(D, G);
        t.build(f.keys.data(), N);
        for (int step = 0; step < 12; ++step) {
            for (int h = 0; h < H; ++h)
                for (int d = 0; d < 8; ++d)
                    f.queries[h * D + d] = float(int(rng() % 2001) - 1000) / 128.f;
            check(f.name + "/" + std::to_string(step),
                  t.select_topk_exact(f.keys.data(), N, f.queries.data(), H, K), oracle(f));
        }
    }
    std::cout << "RESULT checks=" << checks << " failures=" << failures << '\n';
    return failures == 0 ? 0 : 1;
}
