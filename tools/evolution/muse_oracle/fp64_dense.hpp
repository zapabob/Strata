// Independent dense Muse graph. No production math, generation APIs or GPU state here.
// Batch dimension is [trajectory][absolute position]. Histories never cross trajectories.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace dense_audit {
using Vec = std::vector<double>;
using View = std::span<const double>;
using Row = std::span<double>;

inline void require(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}
inline void finite(View values, const std::string& where) {
    if (std::any_of(values.begin(), values.end(), [](double x) { return !std::isfinite(x); }))
        throw std::runtime_error(where + " has a non-finite value");
}

// This probe targets short teacher-forced and greedy traces. Batches and scratch
// buffers must be bounded before the first weight transfer.
inline constexpr int max_steps = 32, max_sources = 3, max_rows = (max_sources + 1) * max_steps;
inline constexpr int max_columns = 202048, max_input = 19968, tile_rows = 1024;

struct Batch {
    int rows, cols;
    Vec data;
    Batch(int n, int width) : rows(n), cols(width) {
        require(n > 0 && n <= max_rows && width > 0 && width <= max_columns, "invalid batch geometry");
        data.resize(size_t(n) * width);
    }
    Row operator[](int i) {
        require(i >= 0 && i < rows, "batch row outside matrix");
        return {data.data() + size_t(i) * cols, size_t(cols)};
    }
    View operator[](int i) const {
        require(i >= 0 && i < rows, "batch row outside matrix");
        return {data.data() + size_t(i) * cols, size_t(cols)};
    }
    void set(int i, View values) {
        require(values.size() == size_t(cols), "trace width mismatch");
        std::copy(values.begin(), values.end(), (*this)[i].begin());
    }
};

struct Shape {
    int hidden, heads, kv_heads, width, ff, vocabulary, window;
    double eps, base, scale, cap;
    int qw() const { return heads * width; }
    int kw() const { return kv_heads * width; }
    void validate() const {
        require(hidden > 0 && hidden <= max_input && ff > 0 && ff <= max_input &&
                width > 0 && width <= max_input && width % 2 == 0 &&
                heads > 0 && heads <= max_input / width && kv_heads > 0 && heads % kv_heads == 0 &&
                vocabulary > 0 && vocabulary <= max_columns && window > 0 &&
                eps > 0 && base > 0 && scale > 0 && cap > 0, "bad dense geometry");
    }
};

inline void rms(Row row, double epsilon, View gain = {}) {
    require(!row.empty() && (gain.empty() || gain.size() == row.size()), "RMS geometry");
    double squares = 0;
    for (double x : row) squares = std::fma(x, x, squares);
    require(std::isfinite(squares), "RMS accumulation overflow");
    const double r = 1.0 / std::sqrt(squares / double(row.size()) + epsilon);
    for (size_t i = 0; i < row.size(); ++i)
        row[i] = (row[i] * r) * (gain.empty() ? 1.0 : gain[i]);
}
inline Batch normalized(Batch x, View weights, double eps) {
    for (int i = 0; i < x.rows; ++i) rms(x[i], eps, weights);
    return x;
}
inline double sigmoid(double x) {
    const double e = std::exp(-std::abs(x));
    return x < 0 ? e / (1.0 + e) : 1.0 / (1.0 + e);
}
inline void prepare_heads(Batch& x, const Shape& s, int steps, View norm, bool sliding) {
    require(norm.size() == size_t(s.width) && x.cols % s.width == 0 &&
            steps > 0 && x.rows % steps == 0, "Q/K head geometry");
    for (int r = 0; r < x.rows; ++r) {
        for (int h = 0; h < x.cols; h += s.width) {
            Row v = x[r].subspan(h, s.width);
            rms(v, s.eps, norm);
            if (!sliding) continue; // Full Muse layers use no rotary positions.
            for (int j = 0; j < s.width; j += 2) {
                const double angle = (r % steps) * std::pow(s.base, -double(j) / s.width);
                const double co = std::cos(angle), si = std::sin(angle);
                const double a = v[j], b = v[j + 1];
                v[j] = a * co - b * si;
                v[j + 1] = a * si + b * co;
            }
        }
    }
}

inline Batch attention(const Shape& s, int steps, bool sliding,
                       const Batch& q, const Batch& k, const Batch& v, const Batch& gate) {
    require(steps > 0 && steps <= max_steps && q.rows % steps == 0 &&
            q.rows == k.rows && q.rows == v.rows && q.rows == gate.rows &&
            q.cols == s.qw() && gate.cols == s.qw() && k.cols == s.kw() && v.cols == s.kw(),
            "attention geometry");
    Batch out(q.rows, q.cols);
    Vec weights(steps);
    const double scale = 1.0 / std::sqrt(double(s.width));
    for (int r = 0; r < q.rows; ++r) {
        const int start = r - r % steps;
        const int lo = sliding ? std::max(start, r + 1 - s.window) : start;
        for (int h = 0; h < s.heads; ++h) {
            const int qi = h * s.width, ki = (h / (s.heads / s.kv_heads)) * s.width;
            double largest = -std::numeric_limits<double>::infinity();
            for (int t = lo; t <= r; ++t) {
                const auto query = q[r], key = k[t];
                double score = 0;
                for (int j = 0; j < s.width; ++j) score = std::fma(query[qi+j], key[ki+j], score);
                weights[t-lo] = score * scale;
                largest = std::max(largest, weights[t-lo]);
            }
            double denominator = 0;
            for (int t = lo; t <= r; ++t) {
                weights[t-lo] = std::exp(weights[t-lo] - largest);
                denominator += weights[t-lo];
            }
            require(denominator > 0 && std::isfinite(denominator), "invalid softmax");
            Row dst = out[r];
            for (int t = lo; t <= r; ++t) {
                const auto val = v[t];
                const double p = weights[t-lo] / denominator;
                for (int j = 0; j < s.width; ++j) dst[qi+j] = std::fma(p, val[ki+j], dst[qi+j]);
            }
            const auto z = gate[r];
            for (int j = 0; j < s.width; ++j) dst[qi+j] *= sigmoid(z[qi+j]);
        }
    }
    return out;
}

inline void residual_add(Batch& x, Batch y, View gain) {
    require(x.rows == y.rows && x.cols == y.cols, "residual geometry");
    // This epsilon is part of Muse's post-sublayer rule, independent of the pre-norm metadata.
    for (int i = 0; i < x.rows; ++i) rms(y[i], double(1e-8f), gain);
    for (size_t i = 0; i < x.data.size(); ++i) x.data[i] += y.data[i];
    finite(x.data, "residual");
}

// Projectors consume [column] rows and return the entire tensor product in double.
// A local trial gets the candidate's previous residual at ALL positions. Thus K/V
// are rederived from that same layer input, never borrowed from another trial.
template<class Weights>
void block(Weights& w, const Shape& s, int layer, bool sliding, int steps, Batch& x) {
    require(x.cols == s.hidden, "wrong hidden size");
    const std::string p = "blk." + std::to_string(layer) + ".";
    {
        const auto h = normalized(x, w.vector(p + "attn_norm.weight"), s.eps);
        auto q = w.project(p + "attn_q.weight", h, s.qw());
        auto k = w.project(p + "attn_k.weight", h, s.kw());
        auto v = w.project(p + "attn_v.weight", h, s.kw());
        auto gate = w.project(p + "attn_gate.weight", h, s.qw());
        prepare_heads(q, s, steps, w.vector(p + "attn_q_norm.weight"), sliding);
        prepare_heads(k, s, steps, w.vector(p + "attn_k_norm.weight"), sliding);
        const auto out = attention(s, steps, sliding, q, k, v, gate);
        auto add = w.project(p + "attn_output.weight", out, s.hidden);
        residual_add(x, std::move(add), w.vector(p + "post_attention_norm.weight"));
    }
    const auto h = normalized(x, w.vector(p + "ffn_norm.weight"), s.eps);
    auto gate = w.project(p + "ffn_gate.weight", h, s.ff);
    const auto up = w.project(p + "ffn_up.weight", h, s.ff);
    for (size_t j = 0; j < gate.data.size(); ++j) gate.data[j] *= sigmoid(gate.data[j]) * up.data[j];
    auto add = w.project(p + "ffn_down.weight", gate, s.hidden);
    residual_add(x, std::move(add), w.vector(p + "post_ffw_norm.weight"));
}
template<class Weights>
Batch head(Weights& w, const Shape& s, Batch x) {
    x = normalized(std::move(x), w.vector("output_norm.weight"), s.eps);
    auto logits = w.project("output.weight", x, s.vocabulary);
    for (double& z : logits.data) z = s.cap * std::tanh((z * s.scale) / s.cap);
    finite(logits.data, "logits");
    return logits;
}

struct Error {
    double max_abs = 0, squares = 0;
    size_t worst = 0, unequal = 0;
    Error(View reference, View observed) {
        require(reference.size() == observed.size() && !reference.empty(), "metric shape");
        finite(reference, "FP64");
        finite(observed, "production");
        for (size_t i = 0; i < reference.size(); ++i) {
            const double delta = std::abs(reference[i] - observed[i]);
            squares = std::fma(delta, delta, squares);
            if (delta > max_abs) { max_abs = delta; worst = i; }
            unequal += delta != 0;
        }
        require(std::isfinite(squares), "error sum overflow");
    }
};
inline int top(View scores) {
    require(!scores.empty(), "empty logits");
    finite(scores, "greedy");
    return int(std::max_element(scores.begin(), scores.end()) - scores.begin());
}
inline double kl(View a, View b) {
    require(!a.empty() && a.size() == b.size(), "KL shape");
    const double ma = a[top(a)], mb = b[top(b)];
    double sa = 0, sb = 0, weighted = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        const double p = std::exp(a[i]-ma);
        sa += p;
        sb += std::exp(b[i]-mb);
        weighted += p * ((a[i]-ma) - (b[i]-mb));
    }
    const double result = weighted / sa + std::log(sb / sa);
    require(std::isfinite(result) && result >= -1e-10, "invalid KL divergence");
    return std::max(0.0, result);
}

// Reuse a teacher row only while the *whole* conditioning prefix still agrees.
// A divergence permanently leaves that trajectory, even if a later ID coincides.
template<class Rerun>
std::vector<int> greedy(const std::vector<int>& teacher, int prompt, int count, const Batch& logits,
                        Rerun rerun) {
    require(prompt >= 1 && prompt <= int(teacher.size()) && logits.rows == int(teacher.size()) &&
            count >= 1 && count <= max_steps - prompt + 1, "greedy geometry");
    std::vector<int> ids(teacher.begin(), teacher.begin() + prompt);
    bool on_trace = true;
    for (int step = 0; step < count; ++step) {
        const int pos = int(ids.size()) - 1;
        const int picked = on_trace ? top(logits[pos]) : rerun(ids);
        require(picked >= 0 && picked < logits.cols, "invalid predicted token");
        ids.push_back(picked);
        on_trace = on_trace && ids.size() <= teacher.size() && teacher[ids.size()-1] == picked;
    }
    return {ids.begin() + prompt, ids.end()};
}
} // namespace dense_audit
