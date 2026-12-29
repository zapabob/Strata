// Offline regression. A local SFQSA002 file is optional, never downloaded.
#include "glimmer_qsa_guard.cuh"
#include "glimmer_flash_attn_tc.cuh"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <numeric>
#include <sstream>
#include <string>
#include <vector>

namespace qsa = strata::glimmer::qsa;

namespace {

void require(bool condition, const char* what) {
    if (!condition) throw std::runtime_error(what);
}

template<class F>
void rejects(F f) {
    try { f(); }
    catch (const std::exception&) { return; }
    throw std::runtime_error("malformed input accepted");
}

void test_file() {
    std::string header("SFQSA002", 8);
    const std::uint32_t layout[] = {2, 13, 6656, 4, 1, 128, 4, 16, 128, 512, 0, 0, 0, 0};
    header.append(reinterpret_cast<const char*>(layout), sizeof(layout));
    const auto check = [](const std::string& bytes, std::streamoff size) {
        std::istringstream f(bytes, std::ios::binary);
        qsa::validate_header(f, size);
    };
    check(header, 55424992);
    for (std::size_t i = 0; i < header.size(); ++i) {
        auto damaged = header;
        damaged[i] ^= 1;
        rejects([&] { check(damaged, 55424992); });
    }
    for (int size : {0, 55424991, 55424993}) rejects([&] { check(header, size); });
    rejects([&] { check(header.substr(0, 63), 55424992); });

    // Distinguish Q and K offsets, scales and norm conversion. No host-side
    // dependence on the writer that produced the public checkpoint.
    std::string data(512 * 6656, char(0xff));
    const auto append = [&](int n, float x) {
        for (int i = 0; i < n; ++i) data.append(reinterpret_cast<const char*>(&x), 4);
    };
    append(512, .25f);
    data.append(128 * 6656, char(0x80));
    append(128, .125f);
    append(128, 2.f);
    append(128, .75f);
    append(4, .5f);
    append(4, -.5f);
    qsa::Layer layer;
    const auto parse = [&](const std::string& s) {
        std::istringstream f(s, std::ios::binary);
        layer.read(f);
        require(f.peek() == EOF, "layer bytes");
    };
    parse(data);
    require(layer.weights.front() == -1 && layer.weights[512 * 6656] == -128 &&
            layer.scales[511] == .25f && layer.scales[512] == .125f &&
            layer.norm_delta[127] == 1 && layer.norm_delta[128] == -.25f &&
            layer.calibration.gain[3] == .5f && layer.calibration.bias[3] == -.5f,
            "layout or signedness");
    rejects([&] { parse(data.substr(0, data.size() - 1)); });
    for (auto off : {512 * 6656, 640 * 6656 + 512 * 4, 640 * 6656 + 640 * 4,
                     int(data.size()) - 32, int(data.size()) - 4}) {
        auto damaged = data;
        float invalid = std::numeric_limits<float>::quiet_NaN();
        std::memcpy(damaged.data() + off, &invalid, sizeof(invalid));
        rejects([&] { parse(damaged); });
    }
    data.replace(512 * 6656, 4, 4, '\0');
    rejects([&] { parse(data); });
    static_assert(!qsa::window(4115).needs_selection());
    static_assert(qsa::window(4116).needs_selection());
}

void checked(cudaError_t result) {
    if (result != cudaSuccess) throw std::runtime_error(cudaGetErrorString(result));
}

template<typename T>
struct Buffer {
    T* p = nullptr;
    std::size_t n;
    explicit Buffer(std::size_t count) : n(count) { checked(cudaMalloc(&p, n * sizeof(T))); }
    Buffer(const Buffer&) = delete;
    Buffer& operator=(const Buffer&) = delete;
    ~Buffer() { cudaFree(p); }
    void put(const T* src, cudaStream_t stream) const {
        checked(cudaMemcpyAsync(p, src, n * sizeof(T), cudaMemcpyHostToDevice, stream));
    }
    std::vector<T> get() const {
        std::vector<T> result(n);
        checked(cudaMemcpy(result.data(), p, n * sizeof(T), cudaMemcpyDeviceToHost));
        return result;
    }
};

void test_projection(cudaStream_t stream, const char* path) {
    using namespace qsa;
    constexpr int tokens = 4;
    std::ifstream f;
    if (path) {
        f.open(path, std::ios::binary | std::ios::ate);
        require(bool(f), "cannot open requested index");
        const auto length = f.tellg();
        f.seekg(0);
        validate_header(f, length);
    }
    std::vector<float> x(tokens * hidden);
    for (int i = 0; i < tokens * hidden; ++i)
        x[i] = i < 3 * hidden ? float((i * 107 + 13) % 31 - 15) / 16.f :
                                float(std::cos(.017 * i));
    Buffer<std::int8_t> weights(rows * hidden);
    Buffer<float> scales(rows), input(x.size()), output(tokens * rows), keys(tokens * dim);
    input.put(x.data(), stream);
    rejects([&] { project_i8(nullptr, nullptr, nullptr, nullptr, 512, 1, stream); });
    rejects([&] { project_i8(nullptr, nullptr, nullptr, nullptr, dim, 0, stream); });
    Layer layer;
    double maximum = 0, sum_sq = 0;
    int count = 0, rounded = 0, worst = -1;
    const int layers = path ? globals : 1;
    for (int l = 0; l < layers; ++l) {
        if (path) layer.read(f);
        else {
            for (int i = 0; i < rows * hidden; ++i)
                layer.weights[i] = std::int8_t((i * 37 + i / hidden) % 256 - 128);
            for (int i = 0; i < rows; ++i) layer.scales[i] = .007f / (i + 1);
        }
        weights.put(layer.weights.data(), stream);
        scales.put(layer.scales.data(), stream);
        project_i8(weights.p, scales.p, input.p, output.p, rows, tokens, stream);
        project_i8(weights.p + queries * hidden, scales.p + queries, input.p, keys.p, dim, tokens, stream);
        checked(cudaStreamSynchronize(stream));
        auto all = output.get();
        auto k = keys.get();
        for (int t = 0; t < tokens; ++t) {
            for (int r = 0; r < rows; ++r) {
                double ref = 0, absolute = 0;
                for (int j = 0; j < hidden; ++j) {
                    double term = double(layer.weights[r * hidden + j]) * x[t * hidden + j];
                    ref += term;
                    absolute += std::abs(term);
                }
                ref *= layer.scales[r];
                float y = all[t * rows + r];
                const double delta = std::abs(double(y) - ref);
                // 26 serial FMAs, eight reduction stages and one scaling step.
                const double bound = 40 * 0x1p-24 * absolute * layer.scales[r] + 1.e-35;
                require(std::isfinite(y) && delta <= bound, "outside FP64 projection error bound");
                if (t < 3) {
                    // Every signed sum divided by 16 fits exactly in binary32.
                    require(y == float(ref), "rounded exact projection");
                    ++rounded;
                }
                if (r >= queries) require(k[t * dim + r - queries] == y, "K-only panel mismatch");
                if (delta > maximum) { maximum = delta; worst = count; }
                sum_sq += delta * delta;
                ++count;
            }
        }
    }
    if (path) require(f.peek() == EOF, "unexpected tail");
    std::printf("projection layers=%d outputs=%d exact_rounded=%d keys=%d max_abs=%.12g "
                "rmse=%.12g worst_linear=%d\n", layers, count, rounded, layers * tokens * dim,
                maximum, std::sqrt(sum_sq / count), worst);
}

enum class Pattern { concentrated, flat, low_mass, zero, nonfinite, tied_cutoff };

void test_selection(cudaStream_t stream, int tokens, Pattern pattern) {
    using namespace qsa;
    const Window w = window(tokens);
    const int stop = (tokens - 2048) / 4;
    const int pages = tokens / 4;
    require(w.pages == pages && w.far_end == stop, "window");
    Calibration cal{{.5f, -.25f, .125f, 2.f}, {-3.f, .25f, -1.f, 0.f}};
    std::vector<float> query(queries, 0), keys(pages * dim, 0);
    for (int h = 0; h < heads; ++h) query[h * dim + 31 * h] = 2;
    std::vector<std::pair<double,int>> order;
    double total = 0;
    for (int i = 4; i < stop; ++i) {
        float* key = &keys[i * dim];
        bool high = (i >= stop - 512);
        if (pattern == Pattern::tied_cutoff && i == 4) high = true;
        key[0] = high ? 100.f : 0.f;
        key[31] = high ? -12.f : 1.f;
        key[62] = high ? 64.f : 0.f;
        key[93] = .125f;
        if (pattern == Pattern::low_mass) key[0] = high ? 128.f : 120.f;
        if (pattern == Pattern::flat || pattern == Pattern::zero) {
            key[0] = 0;
            key[31] = 1;
            key[62] = 0;
            key[93] = pattern == Pattern::zero ? 0.f : 1.f;
        }
        double score = 0;
        for (int h = 0; h < heads; ++h) {
            double dot = std::inner_product(query.begin() + h * dim,
                                            query.begin() + (h + 1) * dim, key, 0.);
            score += std::max(0., dot * cal.gain[h] + cal.bias[h]);
        }
        order.emplace_back(score, i);
        total += score;
    }
    if (pattern == Pattern::nonfinite) keys[4 * dim] = std::numeric_limits<float>::infinity();
    std::sort(order.rbegin(), order.rend());
    double mass = 0;
    for (int i = 0; i < 512; ++i) mass += order[i].first;
    bool sparse = pattern != Pattern::nonfinite && mass >= .88 * total &&
                  total > 0 && order[511].first > order[512].first;
    require(sparse == (pattern == Pattern::concentrated), "degenerate test");
    std::vector<std::uint8_t> expected(pages + 2, 1);
    expected.back() = 0xa5;
    if (sparse) for (std::size_t i = 512; i < order.size(); ++i) expected[order[i].second] = 0;
    Buffer<float> q(query.size()), k(keys.size());
    Buffer<std::uint64_t> ranks(pages + 1);
    Buffer<std::uint8_t> mask(expected.size());
    q.put(query.data(), stream);
    k.put(keys.data(), stream);
    checked(cudaMemsetAsync(mask.p, 0xa5, expected.size(), stream));
    qsa::select(q.p, k.p, cal, w, ranks.p, mask.p, stream);
    checked(cudaStreamSynchronize(stream));
    auto actual = mask.get();
    if (actual != expected) {
        const auto i = std::mismatch(actual.begin(), actual.end(), expected.begin()).first - actual.begin();
        std::fprintf(stderr, "tokens=%d pattern=%d page=%td got=%d expected=%d dropped=%td mass=%.9g\n",
                     tokens, int(pattern), i, int(actual[i]), int(expected[i]),
                     std::count(actual.begin(), actual.end(), std::uint8_t(0)), mass / total);
    }
    // Only far pages have ranks. Sink, recent and partial pages bypass
    // scoring, so reading those cells back would inspect undefined data.
    std::vector<std::uint64_t> observed(stop);
    checked(cudaMemcpy(observed.data() + 4, ranks.p + 4, (stop - 4) * sizeof(std::uint64_t),
                       cudaMemcpyDeviceToHost));
    for (const auto& [score, page] : order) {
        if (pattern == Pattern::nonfinite && page == 4) continue;
        const auto raw = std::uint32_t(observed[page] >> 32);
        float gpu;
        std::memcpy(&gpu, &raw, 4);
        if (gpu != score) std::fprintf(stderr, "page=%d rank=%.9g ref=%.9g\n", page, gpu, score);
        require(gpu == score, "calibrated rank");
    }
    require(actual == expected, "selected page, pinned region, tail or guard byte");
}

// Replay a captured plan on both sides of the first pruneable position.
// A negative ReLU margin permits a temporal skip, a jump or rewind does not.
void replay_control(cudaStream_t stream) {
    using namespace qsa;
    constexpr int cap = 8224;
    constexpr auto sizes = window(cap);
    Buffer<float> q(queries), keys(sizes.pages * dim);
    Buffer<Control> ctrl(1);
    Buffer<Bound> bounds(sizes.pages);
    Buffer<std::uint64_t> ranks(sizes.pages + 1);
    Buffer<std::uint8_t> mask(sizes.pages + 1);
    Buffer<int> ordered(1 + far_budget), cursor(1);
    checked(cudaMemsetAsync(ctrl.p, 0, sizeof(Control), stream));
    checked(cudaMemsetAsync(ordered.p, 0, ordered.n * sizeof(int), stream));
    std::vector<float> x(queries, 0), y(keys.n, 0);
    for (int h = 0; h < heads; ++h) x[h * dim] = 1.f;
    // Deliberately non-contiguous selection. All other pages are negative.
    for (int p = 0; p < sizes.pages; ++p)
        y[p * dim] = p >= 4 && p < 1028 && (p % 2 == 0) ? 8.f : -8.f;
    q.put(x.data(), stream);
    keys.put(y.data(), stream);
    checked(cudaStreamSynchronize(stream));
    const Calibration cal{{1,1,1,1}, {0,0,0,0}};
    cudaGraph_t graph{};
    cudaGraphExec_t exec{};
    checked(cudaStreamBeginCapture(stream, cudaStreamCaptureModeThreadLocal));
    qsa::select(q.p, keys.p, cal, sizes, ranks.p, mask.p, stream, ctrl.p, bounds.p, ordered.p, cursor.p);
    checked(cudaStreamEndCapture(stream, &graph));
    checked(cudaGraphInstantiate(&exec, graph, nullptr, nullptr, 0));
    auto run = [&](int tokens, float scale) {
        int pos = tokens - 1;
        for (int h = 0; h < heads; ++h) x[h * dim] = scale;
        q.put(x.data(), stream);
        cursor.put(&pos, stream);
        checked(cudaGraphLaunch(exec, stream));
        checked(cudaStreamSynchronize(stream));
        return ctrl.get().front().totals;
    };
    auto c = run(4115, 1);
    require(!c.decisions && !ordered.get()[0], "premature pruning");
    c = run(4116, 1);
    require(c.decisions == 1 && c.tied == 1 && !ordered.get()[0], "first frontier tie");
    c = run(8192, 1);
    require(c.sparse == 1 && !c.skipped, "initial distant plan");
    auto pages = ordered.get();
    require(pages[0] == 1020, "omitted pages");
    for (int p = 0; p < 512; ++p) require(pages[p+1] == 4 + 2*p, "ordered page");
    c = run(8193, 1.0001f);
    require(c.skipped == 1020 && c.sparse == 2 && ordered.get() == pages, "safe temporal skip");
    c = run(8194, -1);
    require(c.skipped == 1020 && c.tied == 2 && !ordered.get()[0], "stale temporal bound");
    c = run(8192, 1);
    require(c.skipped == 1020 && c.sparse == 3 && ordered.get() == pages, "rewound cursor");
    c = run(32, 1);
    require(c.decisions == 5 && !ordered.get()[0], "short replay still indexed");
    checked(cudaGraphExecDestroy(exec));
    checked(cudaGraphDestroy(graph));
}

// Compare native page-indirect Tensor Core attention against a compacted
// copy of exactly the same K/V records. Include the final one-token page.
void check_tensor_attention(cudaStream_t stream, int sm, int fmt) {
    namespace tc = strata::glimmer::fatc;
    constexpr int n = 8201, splits = 32, width = 256, out_size = 32 * 128;
    constexpr int end = (n - 2048) / 4, drop = end - 516;
    const int stride = fmt == tc::kKvFp16 ? width * 2 : width + 16;
    std::vector<int> mapping(513, 0);
    mapping[0] = drop;
    for (int j = 0; j < 512; ++j) mapping[j+1] = 4+2*j;
    std::vector<std::uint8_t> cache(n * stride), compact;
    for (int i = 0; i < n; ++i) {
        auto* ptr = cache.data() + i * stride;
        for (int j = 0; j < width; ++j) {
            int v = ((i * 17 + j * 37 + i / 64) % 63) - 31;
            if (fmt == tc::kKvFp16) {
                const auto half = __float2half(float(v) / 32);
                std::memcpy(ptr + j*2, &half, 2);
            } else {
                ptr[j] = std::uint8_t(v);
                if (j % 32 == 0) {
                    const auto scale = __float2half(1.f / 32);
                    std::memcpy(ptr + width + (j/32)*2, &scale, 2);
                }
            }
        }
        const int page = i/4;
        if (page < 4 || page >= end || (page < 1028 && page % 2 == 0))
            compact.insert(compact.end(), ptr, ptr + stride);
    }
    require(compact.size() == (n - 4*drop) * stride, "bad reference page count");
    Buffer<int> map(mapping.size()), cursor(1);
    Buffer<std::uint8_t> key(cache.size()), value(cache.size());
    Buffer<float> q(out_size), po(out_size*splits), pm(32*splits), pl(32*splits), out(out_size);
    std::vector<float> query(q.n);
    for (int i = 0; i < out_size; ++i) query[i] = float((i*23)%125 - 62)/64;
    q.put(query.data(), stream);
    auto run = [&](const std::vector<std::uint8_t>& records, bool indexed) {
        const int pos = int(records.size()/stride) - 1;
        cursor.put(&pos, stream);
        checked(cudaMemcpyAsync(key.p, records.data(), records.size(), cudaMemcpyHostToDevice, stream));
        checked(cudaMemcpyAsync(value.p, records.data(), records.size(), cudaMemcpyHostToDevice, stream));
        require(tc::launch_gqa16_splitk_tc(fmt, q.p, key.p, value.p, po.p, pm.p, pl.p,
            cursor.p, 1, 32, 2, 128, 0, n, true, .08838835f, splits, sm, stream, 0, indexed ? map.p : nullptr),
            "Tensor Core dispatch");
        tc::launch_gqa_split_reduce_wide(po.p, pm.p, pl.p, out.p, 1, 32, splits, stream);
        checked(cudaStreamSynchronize(stream));
        return out.get();
    };
    map.put(mapping.data(), stream);
    const auto expected = run(compact, false);
    require(run(cache, true) == expected, "indirect vs compact KV");
    const auto dense = run(cache, false);
    require(dense != expected, "degenerate KV fixture");
    mapping[0] = 0;
    map.put(mapping.data(), stream);
    require(run(cache, true) == dense, "unfiltered attention changed");
}

} // namespace

int main(int argc, char** argv) try {
    test_file();
    int devices = 0;
    auto result = cudaGetDeviceCount(&devices);
    if (argc == 1 && (result == cudaErrorNoDevice || result == cudaErrorInsufficientDriver ||
                      (result == cudaSuccess && !devices))) {
        std::puts("SFQSA002 file tests passed. No CUDA device");
        return 77;
    }
    checked(result);
    const int dev = argc > 1 ? std::stoi(argv[1]) : 0;
    checked(cudaSetDevice(dev));
    cudaDeviceProp props{};
    checked(cudaGetDeviceProperties(&props, dev));
    std::printf("gpu=%d model=%s sm=%d%d\n", dev, props.name, props.major, props.minor);
    cudaStream_t stream{};
    checked(cudaStreamCreateWithFlags(&stream, cudaStreamNonBlocking));
    test_projection(stream, argc > 2 ? argv[2] : nullptr);
    for (int n : {4116, 4117, 4118, 4119, 8192, 32769}) test_selection(stream, n, Pattern::concentrated);
    for (auto p : {Pattern::flat, Pattern::low_mass, Pattern::zero, Pattern::nonfinite,
                   Pattern::tied_cutoff}) test_selection(stream, 8195, p);
    replay_control(stream);
    if (props.major >= 8) {
        check_tensor_attention(stream, props.major, strata::glimmer::fatc::kKvFp16);
        check_tensor_attention(stream, props.major, strata::glimmer::fatc::kKvQ8_0);
        std::puts("Tensor Core indexed vs compact and dense FP16/Q8 OK");
    }
    checked(cudaStreamDestroy(stream));
    std::puts("SFQSA002 file, projection, 11 mask cases OK");
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "FAIL %s\n", e.what());
    return 1;
}
