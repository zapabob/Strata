#pragma once
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <span>
#include <stdexcept>
#include <vector>

// Only the comparison program reads these rows. No official decoder is
// included in, linked with, or used as a fallback by the candidate.
namespace hakua::audit {
class ReferenceRows {
    using u32 = std::uint32_t;
    std::ifstream input;
    std::ofstream report;
    static void require(bool ok, const char* problem) {
        if (!ok) throw std::runtime_error(problem);
    }
    void exact(void* p, size_t n) {
        require(bool(input.read(static_cast<char*>(p), n)), "short Strata reference");
    }
    void expect(const std::string& wanted) {
        std::string got(wanted.size(), '\0');
        exact(got.data(), got.size());
        require(got == wanted, "unexpected Strata reference identity");
    }
public:
    ReferenceRows(const char* file, const char* csv)
        : input(file, std::ios::binary), report(csv) {
        static_assert(std::endian::native == std::endian::little);
        static_assert(sizeof(float) == 4 && std::numeric_limits<float>::is_iec559);
        expect("HKOR0001");
        expect(HAKUA_REFERENCE_REV);
        report.exceptions(std::ios::failbit | std::ios::badbit);
        report << std::setprecision(17)
               << "index,type,n,decoder,reference_max,reference_ss,reference_worst,cpu_diff,cuda_diff,"
                  "reference_fp32_diff,nonfinite,decoded_dot_error,decoded_dot_bound,decoded_dot_failed\n";
    }

    // A dot on the official decoded values, with FP64 accumulation. This
    // isolates codec differences from changes to the accumulation order.
    template<class Sample>
    int compare(u32 index, const Sample& w, std::span<const float> x,
                std::span<const float> cpu, std::span<const float> gpu, double dot, double bound) {
        std::array<u32, 5> h{};
        exact(h.data(), sizeof h);
        const u32 id = w.kind.id;
        const bool quant = (id >= 2 && id <= 29) || id == 39 || id == 40 || id == 42;
        const u32 expected = quant ? 3u : (id == 0 || id == 1 || id == 30) ? 2u : id == 43 ? 4u : 0u;
        require(h[0] == index && h[1] == id && h[2] == u32(w.n) &&
                h[3] == w.bytes.size() && h[4] == expected, "wrong row or missing reference decoder");
        std::vector<std::uint8_t> raw(h[3]);
        exact(raw.data(), raw.size());
        require(raw == w.bytes, "reference used different GGUF bytes");
        if (!expected) {
            report << index << ',' << w.kind.name << ',' << w.n << ",unsupported,,,,,,,,,,\n";
            return 0;
        }
        int errors = 0;
        for (const u32 bit : {1u, 2u, 4u}) {
            if (!(expected & bit)) continue;
            std::vector<float> v(w.n);
            exact(v.data(), v.size()*sizeof(float));
            double worst = 0, ss = 0, sum = 0;
            int pos = 0, cd = 0, gd = 0, rd = 0, nf = 0;
            for (int i = 0; i < w.n; ++i) {
                if (!std::isfinite(v[i])) { ++nf; continue; }
                const double ref = muse_audit::at(w.kind, w.bytes.data(), i);
                const double d = std::abs(ref - double(v[i]));
                if (d > worst) { worst = d; pos = i; }
                ss += d*d;
                cd += v[i] != cpu[i];
                gd += v[i] != gpu[i];
                rd += v[i] != float(ref);
                sum += double(v[i])*x[i];
            }
            const double error = std::abs(dot - sum);
            const int failed = !std::isfinite(error) || error > bound;
            report << index << ',' << w.kind.name << ',' << w.n << ','
                   << (bit == 1 ? "quant" : bit == 2 ? "glimmer" : "hy4") << ','
                   << worst << ',' << ss << ',' << pos << ',' << cd << ',' << gd << ','
                   << rd << ',' << nf << ',' << error << ',' << bound << ',' << failed << '\n';
            errors += cd + gd + rd + nf + failed;
        }
        return errors;
    }
    void finish() {
        expect("HKEND001");
        require(input.peek() == std::char_traits<char>::eof() && !input.bad(), "trailing Strata data");
        report.close();
    }
};
}  // namespace hakua::audit
