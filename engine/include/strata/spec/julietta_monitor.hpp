#pragma once

// Joint CPU and CUDA policy for the JTD1 head. The extra class is an
// abstention. A proposal is never a target token until independently verified.
namespace strata::spec {

#ifdef __CUDACC__
__host__ __device__
#endif
inline constexpr bool julietta_confident(int index, int classes, float best, float second) noexcept {
    constexpr float largest = 0x1.fffffep127f;
    return index >= 0 && index < classes && best <= largest && second >= -largest &&
           best - second >= 2.0f;
}

} // namespace strata::spec
