// Host arithmetic contract examples, not a CUDA parity test.
// Build without -ffast-math; the default IEEE rounding mode is required.
#include <cfenv>
#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
#include <cstdint>

namespace {
int failures = 0;
int checks = 0;

void check(bool condition, const char* message) {
    ++checks;
    if (!condition) {
        ++failures;
        std::cerr << "FAIL: " << message << '\n';
    }
}

std::uint32_t bits(float value) {
    std::uint32_t result;
    static_assert(sizeof(result) == sizeof(value), "32-bit float required");
    std::memcpy(&result, &value, sizeof(result));
    return result;
}
}  // namespace

int main() {
    static_assert(std::numeric_limits<float>::is_iec559, "IEEE floating point required");
    if (std::fegetround() != FE_TONEAREST) {
        std::cerr << "Run this contract test with round-to-nearest enabled.\n";
        return 2;
    }
    const float inf = std::numeric_limits<float>::infinity();
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float retained = 1.25f;

    // Omitting an FMA preserves 'retained'; evaluating the original FMA must
    // propagate these nonfinite V values despite a zero probability.
    check(std::isnan(std::fma(0.0f, inf, retained)), "zero times +Inf propagates NaN");
    check(std::isnan(std::fma(0.0f, -inf, retained)), "zero times -Inf propagates NaN");
    check(std::isnan(std::fma(0.0f, nan, retained)), "zero times NaN propagates NaN");
    check(std::isfinite(retained), "omitting those FMAs would retain a finite accumulator");

    // The ballot must retain NaN probabilities. A positivity check would not.
    check(nan != 0.0f, "NaN is nonzero for the activity predicate");
    check(!(nan > 0.0f), "a positivity predicate incorrectly excludes NaN");
    check(std::isnan(std::fma(nan, 2.0f, retained)), "NaN probability still propagates");
    check(bits(std::fma(0.0f, 7.0f, retained)) == bits(retained), "ordinary finite zero product is inert");

    // Finite V alone is insufficient for bitwise equivalence: +0 + -0 rounds
    // to +0, whereas omitting the operation leaves the old accumulator at -0.
    const float negative_zero = -0.0f;
    const float performed = std::fma(0.0f, 1.0f, negative_zero);
    check(performed == negative_zero, "signed zeros compare numerically equal");
    check(!std::signbit(performed) && std::signbit(negative_zero), "zero FMA changes a negative zero accumulator");
    check(bits(performed) != bits(negative_zero), "finite-V skipping is not unconditional bitwise equivalence");
    const float tiny = std::numeric_limits<float>::denorm_min();
    const float underflowed = std::fma(tiny, -0.25f, 0.0f);
    check(underflowed == 0.0f && std::signbit(underflowed), "finite weighted accumulation can produce negative zero");

    std::cout << checks << " IEEE value-skip contract checks, " << failures << " failures\n";
    return failures == 0 ? 0 : 1;
}
