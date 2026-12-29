// C++20 driver for the standalone FP64 reference. The traces come from
// unmodified production programs. Model-specific constants are checked in
// fp64_gguf.hpp before any payload can be sent to the device.
#include "fp64_dense_store.hpp"
#include "fp64_dense_trace.hpp"
#include <array>
#include <chrono>
#include <iostream>

namespace dense_audit {
namespace {
struct Outputs {
    fs::path root;
    std::ofstream layers, logits, totals, generation, summary;
    explicit Outputs(const fs::path& out) : root(out) {
        require(fs::create_directory(root), "output directory must be new");
        layers = output_file(root/"layers.csv");
        logits = output_file(root/"logits.csv");
        totals = output_file(root/"layer_totals.csv");
        generation = output_file(root/"greedy.csv");
        summary = output_file(root/"summary.txt");
        const std::string fields = "source,mode,input,position,token,layer,n,max_abs,rmse,squared_error,worst_index,"
                                   "reference_at_worst,actual_at_worst,unequal";
        layers << fields << '\n';
        logits << fields << ",ref_id,actual_id,top1_match,kl_ref_actual\n";
        totals << "source,mode,input,layer,output,n,max_abs,rmse,squared_error,worst_position,"
                  "worst_index,reference_at_worst,actual_at_worst,unequal\n";
        generation << "source,position,ref_id,actual_id,match\n";
    }
    void close() {
        layers.close();
        logits.close();
        totals.close();
        generation.close();
        summary.close();
        auto complete = output_file(root/"COMPLETE");
        complete << "All comparisons finished. See summary.txt for differences.\n";
        complete.close();
    }
};

struct Trial {
    // Slot 0 is the normalized embedding. Slot L+1 is the final logits.
    std::array<Aggregate, ma::L + 2> cumulative{}, local{};
    int matched = 0;
    int first = -1;
    double max_kl = 0, sum_kl = 0;
    void record(int pos, double divergence, bool equal) {
        matched += equal;
        if (!equal && first < 0) first = pos;
        max_kl = std::max(max_kl, divergence);
        sum_kl += divergence;
    }
};
const char* input_kind(bool local, int layer, bool has_embedding) {
    if (!local || layer < 0) return "token_ids";
    return layer == 0 && !has_embedding ? "embedding_plus_block0" : "observed_residual";
}
void report_layers(Outputs& out, const Trace& target, const Trial& stats) {
    for (int layer = target.has_embedding ? -1 : 0; layer <= ma::L; ++layer) {
        const std::string signal = layer < 0 ? "normalized_embedding" :
            layer == ma::L ? "logits" : "blk." + std::to_string(layer) + ".residual";
        for (const bool local : {false, true}) {
            if (local && layer < 0) continue;
            const auto& a = (local ? stats.local : stats.cumulative)[layer+1];
            require(a.n == size_t(target.steps())*(layer == ma::L ? ma::VOC : ma::N),
                    "incomplete layer aggregate");
            out.totals << target.name << ',' << (local ? "local" : "cumulative") << ','
                       << input_kind(local, layer, target.has_embedding) << ',' << layer << ','
                       << signal << ',' << a.n << ',' << a.max_abs << ',' << a.rmse() << ','
                       << a.squares << ',' << a.worst_position << ',' << a.coordinate << ','
                       << a.reference << ',' << a.actual << ',' << a.unequal << '\n';
        }
    }
}
void measure(Outputs& out, const Trace& target, int pos, int layer, bool local,
             View ref, View actual, Trial& stats) {
    const bool final = layer == ma::L;
    auto& file = final ? out.logits : out.layers;
    const Error e(ref, actual);
    const char* input = input_kind(local, layer, target.has_embedding);
    (local ? stats.local : stats.cumulative)[layer+1].add(pos, ref, actual, e);
    file << target.name << ',' << (local ? "local" : "cumulative") << ',' << input << ',' << pos
         << ',' << target.teacher[pos] << ',' << layer << ',' << ref.size() << ',' << e.max_abs
         << ',' << std::sqrt(e.squares/double(ref.size())) << ',' << e.squares << ',' << e.worst
         << ',' << ref[e.worst] << ',' << actual[e.worst] << ',' << e.unequal;
    if (final) {
        const int a = top(ref), b = top(actual);
        const double divergence = kl(ref, actual);
        file << ',' << a << ',' << b << ',' << int(a==b) << ',' << divergence;
        if (!local) stats.record(pos, divergence, a==b);
    }
    file << '\n';
}

// The first trajectory remains cumulative. After taking measurements,
// replace every other trajectory with the actual input to the next layer.
void compare(Batch& states, int layer, const std::vector<Trace>& sources,
             std::vector<Trial>& stats, Outputs& out) {
    const int n = sources.front().steps();
    for (size_t i = 0; i < sources.size(); ++i) {
        const auto& run = sources[i];
        const int local = (int(i)+1)*n;
        if (layer < 0 && !run.has_embedding) {
            for (int t = 0; t < n; ++t) states.set(local+t, states[t]);
            continue;
        }
        const Batch actual = run.read(layer);
        for (int t = 0; t < n; ++t) {
            measure(out, run, t, layer, false, states[t], actual[t], stats[i]);
            if (layer >= 0) measure(out, run, t, layer, true, states[local+t], actual[t], stats[i]);
            if (layer != ma::L) states.set(local+t, actual[t]);
        }
    }
}

Batch teacher_pass(Weights& weights, const Shape& s, const ma::Directory& d,
                   const std::vector<Trace>& sources, std::vector<Trial>& stats, Outputs& out) {
    const auto& ids = sources.front().teacher;
    const int n = int(ids.size());
    Batch states((int(sources.size())+1)*n, s.hidden);
    const auto embedded = weights.embed(ids, s.eps);
    for (int t = 0; t < n; ++t) states.set(t, embedded[t]);
    compare(states, -1, sources, stats, out);
    for (int l = 0; l < ma::L; ++l) {
        block(weights, s, l, d.sliding[l] != 0, n, states);
        compare(states, l, sources, stats, out);
        if ((l+1) % 4 == 0) std::cout << "completed_layer=" << l << std::endl;
    }
    auto scores = head(weights, s, std::move(states));
    compare(scores, ma::L, sources, stats, out);
    Batch result(n, s.vocabulary);
    std::copy_n(scores.data.begin(), result.data.size(), result.data.begin());
    auto raw = output_file(out.root/"teacher.f64");
    raw.write(reinterpret_cast<const char*>(result.data.data()), std::streamsize(result.data.size()*sizeof(double)));
    raw.close();
    return result;
}
int next_own_token(Weights& weights, const Shape& s, const ma::Directory& d, const std::vector<int>& ids) {
    auto states = weights.embed(ids, s.eps);
    for (int l = 0; l < ma::L; ++l)
        block(weights, s, l, d.sliding[l] != 0, int(ids.size()), states);
    Batch last(1, s.hidden);
    last.set(0, states[states.rows-1]);
    return top(head(weights, s, std::move(last))[0]);
}

std::vector<Trace> traces(int argc, char** argv, int prompt, int count) {
    require(argc >= 9 && (argc-6)%3 == 0 && (argc-6)/3 <= max_sources, "expected 1..3 trace descriptors");
    std::vector<Trace> rows;
    std::set<std::string> labels;
    for (int i = 6; i < argc; i += 3) {
        const std::string option = argv[i];
        require(option == "--cuda" || option == "--cpu", "use --cuda or --cpu");
        require(labels.insert(argv[i+1]).second, "duplicate trace label");
        const fs::path dir(argv[i+2]);
        for (const auto& previous : rows) distinct_traces(previous.dir, dir);
        rows.emplace_back(argv[i+1], option == "--cpu", dir);
        const auto& run = rows.back();
        require(run.teacher == rows.front().teacher, "teacher IDs differ across traces");
        require(run.steps() >= prompt && run.generated.size() == size_t(count),
                "wrong prompt or fixed-length generation count");
    }
    return rows;
}
bool report(Outputs& out, const std::vector<Trace>& sources, const std::vector<Trial>& stats,
            const std::vector<int>& own, int eos) {
    bool match = true;
    out.summary << "teacher_ids=";
    for (int id : sources.front().teacher) out.summary << ' ' << id;
    out.summary << "\nreference_generated=";
    for (int id : own) out.summary << ' ' << id;
    out.summary << "\nreference_length=" << own.size() << " eos_id=" << eos
                << " reference_first_eos=" << first_eos(own, eos) << " stop=fixed_count\n";
    for (size_t i = 0; i < sources.size(); ++i) {
        const auto& run = sources[i];
        const auto& tr = stats[i];
        const int first = first_mismatch(own, run.generated);
        report_layers(out, run, tr);
        const auto& last = tr.cumulative.back();
        out.summary << "source=" << run.name << " engine=" << (run.cpu ? "cpu" : "cuda")
                    << " embedding_trace=" << run.has_embedding << " teacher_top1=" << tr.matched
                    << '/' << run.steps() << " first_teacher_difference=" << tr.first
                    << " max_teacher_kl=" << tr.max_kl << " mean_teacher_kl=" << tr.sum_kl/run.steps()
                    << " logits_max_abs=" << last.max_abs << " logits_rmse=" << last.rmse()
                    << " worst_position=" << last.worst_position << " worst_id=" << last.coordinate
                    << " generation_length=" << run.generated.size()
                    << " first_generation_difference=" << first
                    << " first_eos=" << first_eos(run.generated, eos) << '\n';
        for (size_t j = 0; j < own.size(); ++j)
            out.generation << run.name << ',' << j << ',' << own[j] << ',' << run.generated[j]
                           << ',' << int(own[j] == run.generated[j]) << '\n';
        if (first != -1 || tr.first != -1) match = false;
    }
    return match;
}
int run(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--self-test") {
        Device gpu(integer(argv[2], 0, 255));
        gpu.self_test();
        return 0;
    }
    require(argc >= 9, "usage: fp64_dense DEVICE MODEL NEW_DIR PROMPT_LENGTH COUNT "
                       "(--cuda|--cpu LABEL TRACE_DIR)...");
    const int device = integer(argv[1], 0, 255);
    const int prompt = integer(argv[4], 1, max_steps), count = integer(argv[5], 1, max_steps-prompt+1);
    const auto sources = traces(argc, argv, prompt, count);
    File file(argv[2]);
    const auto d = inventory(file);
    const auto s = shape(d);
    const auto eos = d.meta.find("tokenizer.ggml.eos_token_id");
    require(eos == d.meta.end() || (eos->second >= 0 && eos->second < s.vocabulary &&
            std::floor(eos->second) == eos->second), "invalid model EOS");
    const int stop = eos == d.meta.end() ? -1 : int(eos->second);
    Device gpu(device);
    gpu.self_test();
    Outputs out(argv[3]);
    d.write((out.root/"inventory.csv").string());
    out.summary << "architecture=" << d.arch << " tensors=" << d.tensors.size()
                << " file_bytes=" << file.size() << " layers=" << ma::L << " prompt_length=" << prompt
                << " requested=" << count << " ordinal=" << device << '\n';
    Weights weights(gpu, file, d);
    std::vector<Trial> stats(sources.size());
    const auto start = std::chrono::steady_clock::now();
    const auto logits = teacher_pass(weights, s, d, sources, stats, out);
    int reruns = 0;
    const auto prediction = greedy(sources.front().teacher, prompt, count, logits,
        [&](const std::vector<int>& ids) {
            std::cout << "independent_pass=" << ++reruns << " prefix_length=" << ids.size() << std::endl;
            return next_own_token(weights, s, d, ids);
        });
    const bool parity = report(out, sources, stats, prediction, stop);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
    out.summary << "own_prefix_reruns=" << reruns << " reader_bytes=" << file.consumed
                << " comparison_seconds=" << seconds << " all_ids_match=" << parity << '\n';
    out.close();
    std::cout << "complete positions=" << logits.rows << " n_vocab=" << logits.cols
              << " independent_passes=" << reruns << " all_ids_match=" << parity << std::endl;
    return parity ? 0 : 3;
}
} // namespace
} // namespace dense_audit

int main(int argc, char** argv) try {
    return dense_audit::run(argc, argv);
} catch (const std::exception& e) {
    std::cerr << "FP64 Dense audit incomplete: " << e.what() << '\n';
    return 2;
}
