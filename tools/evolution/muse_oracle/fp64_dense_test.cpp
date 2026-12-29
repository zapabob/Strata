// Fast tests for the independent graph, with toy matrices and no model loader.
#include "fp64_dense_trace.hpp"
#include <cstdio>
#include <functional>
#include <sstream>
#include <string>

namespace {
using namespace dense_audit;
constexpr Shape tiny{2, 2, 1, 2, 2, 3, 2, 1e-5, 500000.0, 0.25, 20.0};

void near(double actual, double expected) {
    require(std::isfinite(actual) && std::abs(actual-expected) <= 1e-12, "unexpected FP64 result");
}
void reject(const std::function<void()>& fn) {
    try { fn(); } catch (const std::runtime_error&) { return; }
    throw std::runtime_error("invalid input accepted");
}
void heads_and_history() {
    const Vec one{1, 1};
    Batch h(4, 2);
    h.data = {1, 0, 1, 0, 1, 0, 1, 0};
    auto full = h;
    prepare_heads(h, tiny, 2, one, true);
    prepare_heads(full, tiny, 2, one, false);
    const double r = 1.0 / std::sqrt(0.5 + tiny.eps);
    near(h[0][0], r);
    near(h[1][0], r * std::cos(1.0));
    near(h[1][1], r * std::sin(1.0));
    near(h[2][1], 0);
    near(full[1][0], r);
    near(full[1][1], 0);

    Batch q(6, 4), k(6, 2), v(6, 2), gate(6, 4);
    v.data = {2,4, 6,8, 10,12, 20,22, 30,32, 40,42};
    const auto all = attention(tiny, 3, false, q, k, v, gate);
    const auto window = attention(tiny, 3, true, q, k, v, gate);
    near(all[0][0], 1);
    near(all[1][2], 2);
    near(all[2][3], 4);
    near(window[2][3], 5);
    near(all[3][0], 10);
    near(window[5][2], 17.5);
    // The second query head has a different probability vector over the same KV head.
    q[1][2] = std::sqrt(2.0);
    k[1][0] = std::log(3.0);
    const auto mixed = attention(tiny, 3, false, q, k, v, gate);
    near(mixed[1][2], 2.5);
    near(mixed[1][0], 2.0);
}

struct TinyWeights {
    Vec vector(const std::string&) const { return {1, 1}; }
    Batch project(const std::string& name, const Batch& input, int cols) const {
        Batch out(input.rows, cols);
        for (int r = 0; r < input.rows; ++r) {
            if (name.ends_with("attn_v.weight") || name.ends_with("attn_output.weight") ||
                name.ends_with("ffn_up.weight") || name.ends_with("ffn_down.weight")) {
                out[r][0] = input[r][0];
                out[r][1] = input[r][1];
            } else if (name.ends_with("ffn_gate.weight")) {
                out[r][0] = 1;
                out[r][1] = -1;
            } else if (name == "output.weight") {
                out[r][0] = -input[r][0];
                out[r][1] = input[r][0];
                out[r][2] = input[r][1];
            }
        }
        return out;
    }
};
void graph_and_metrics() {
    TinyWeights fixture;
    Batch x(2, 2);
    x.data = {3, 0, -2, 0};
    block(fixture, tiny, 0, true, 1, x);
    const auto norm = [](double a, double e) { return a / std::sqrt(a*a*0.5 + e); };
    const auto z = head(fixture, tiny, x);
    for (int r = 0; r < 2; ++r) {
        double a = r ? -2 : 3;
        a += norm(0.5 * norm(a, tiny.eps), 1e-8f);
        a += norm(norm(a, tiny.eps) / (1 + std::exp(-1.0)), 1e-8f);
        near(x[r][0], a);
        near(x[r][1], 0);
        near(z[r][1], 20 * std::tanh(0.25 * norm(a, tiny.eps) / 20));
        near(z[r][0], -z[r][1]);
        near(kl(z[r], z[r]), 0);
    }
    require(top(z[0]) == 1 && top(z[1]) == 0 && kl(z[0], z[1]) > 0, "head or KL");
    const Error err(Vec{0, 1, 2}, Vec{3, 1, 6});
    require(err.unequal == 2 && err.worst == 2 && err.max_abs == 4 && err.squares == 25, "error stats");
    require(top(Vec{2, 2, 1}) == 0, "greedy tie");
    reject([] { (void)top(Vec{1, std::numeric_limits<double>::quiet_NaN()}); });
    reject([] { (void)Batch(max_rows + 1, 1); });
}
void rollout() {
    Batch logits(4, 4);
    logits[0][1] = logits[1][2] = logits[2][3] = logits[3][1] = 1;
    const auto never = [](const std::vector<int>&) -> int { throw std::runtime_error("unneeded pass"); };
    require(greedy({0,1,2,3}, 1, 4, logits, never) == std::vector<int>{1,2,3,1}, "prefix reuse");
    int calls = 0;
    const auto miss = [&](const std::vector<int>& ids) {
        require(ids[2] == 2, "teacher prefix leaked");
        return ++calls == 1 ? 3 : 0;
    };
    require(greedy({0,1,0,3}, 1, 4, logits, miss) == std::vector<int>{1,2,3,0} && calls == 2,
            "must not rejoin after a mismatch");
    reject([&] { (void)greedy({0,1,2,3}, 0, 4, logits, never); });
}

void trace_inputs() {
    const std::vector<int> ids{0, 202047};
    require(parse_ids("\xef\xbb\xbf 0 , 202047\r\n", false) == ids &&
            parse_ids("gen: 0 202047\n", true) == ids, "token syntax");
    for (auto text : {"", ",0", "3,", "1,,2", "1, ,2", "1,2 3", "-1", "202048", "gen: "})
        reject([&] { (void)parse_ids(text, true); });
    std::string too_many = "1";
    for (int i = 0; i < max_steps; ++i) too_many += " 1";
    reject([&] { (void)parse_ids(too_many, true); });
    require(first_mismatch(ids, ids) == -1 && first_mismatch(ids, {0}) == 1 &&
            first_mismatch(ids, {1, 202047}) == 0 && first_eos(ids, 202047) == 1 &&
            first_eos(ids, -1) == -1, "EOS or first mismatch");
    Vec one(1);
    std::istringstream empty;
    reject([&] { read_row(empty, one); });
    const float bad = std::numeric_limits<float>::infinity();
    std::istringstream nonfinite(std::string(reinterpret_cast<const char*>(&bad), sizeof bad));
    reject([&] { read_row(nonfinite, one); });
    Aggregate a;
    reject([&] { (void)a.rmse(); });
    const Vec zero{0, 0}, sample{3, -4};
    a.add(0, zero, zero, Error(zero, zero));
    a.add(1, zero, sample, Error(zero, sample));
    a.add(2, zero, sample, Error(zero, sample));
    near(a.rmse(), std::sqrt(50.0/6));
    require(a.n == 6 && a.unequal == 4 && a.worst_position == 1 && a.coordinate == 1 &&
            a.actual == -4 && a.max_abs == 4, "worst coordinate or pooled error");
}

// One generated row per production file exercises the exact dimensions and
// both on-disk layouts with less than five MiB of synthesized trace data.
void trace_files(const std::filesystem::path& dir) {
    using namespace muse_audit;
    require(std::filesystem::create_directory(dir), "test directory must be new");
    const auto other = dir/"independent";
    require(std::filesystem::create_directory(other), "unable to create trace fixture");
    distinct_traces(dir, other);
    reject([&] { distinct_traces(dir, dir); });
    reject([&] { distinct_traces(dir, other/".."); });
    auto tokens = output_file(dir/"tokens.txt");
    tokens << "7\n";
    tokens.close();
    auto generated = output_file(dir/"gen.txt");
    generated << "gen: 8 9\n";
    generated.close();
    auto cpu = output_file(dir/"cpu.f32");
    for (int layer = -1; layer <= L; ++layer) {
        std::vector<float> values(layer == L ? VOC : N, float(layer));
        values.back() += 0.5f;
        const auto* data = reinterpret_cast<const char*>(values.data());
        const auto size = std::streamsize(values.size()*sizeof(float));
        cpu.write(data, size);
        if (layer < 0) continue;
        auto cuda = output_file(dir/(layer == L ? "logits.f32" :
                                         "step0_layer" + std::to_string(layer) + ".f32"));
        cuda.write(data, size);
        cuda.close();
    }
    cpu.close();
    const Trace host("cpu", true, dir), gpu("gpu0", false, dir);
    require(host.has_embedding && !gpu.has_embedding && host.teacher == std::vector<int>{7} &&
            gpu.generated == std::vector<int>{8,9}, "trace labels or tokens");
    near(host.read(-1)[0].front(), -1);
    reject([&] { (void)gpu.read(-1); });
    for (int layer = 0; layer <= L; ++layer) {
        const auto on_gpu = gpu.read(layer), on_cpu = host.read(layer);
        require(on_gpu.data == on_cpu.data, "trace order or size mismatch");
        near(on_gpu[0].back(), layer + 0.5);
    }
    auto corrupt = output_file(dir/"step0_layer-1.f32");
    corrupt << "x";
    corrupt.close();
    reject([&] { (void)Trace("gpu0", false, dir); });
    reject([&] { (void)Trace("a,b", true, dir); });
    reject([&] { (void)output_file(dir/"cpu.f32"); });
}
} // namespace

int main(int argc, char** argv) try {
    tiny.validate();
    heads_and_history();
    graph_and_metrics();
    rollout();
    trace_inputs();
    std::puts("PASS Dense FP64 toy graph, SWA/full, GQA, positions, batch isolation, metrics, greedy branch, trace validation");
    if (argc == 2) {
        trace_files(argv[1]);
        std::puts("PASS synthetic production-shaped CPU and CUDA traces, all 52 layers and logits");
    }
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "FAIL %s\n", e.what());
    return 1;
}
