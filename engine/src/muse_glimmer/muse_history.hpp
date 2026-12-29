#pragma once

#include <algorithm>
#include <cstdint>
#include <span>
#include "../../include/strata/ngram/muse_continuation.hpp"
#include <vector>

namespace strata::muse_glimmer {

// The last emitted token is the first input. Copy a continuation from
// the longest recent matching suffix. An overlapping match repeats its
// period. No proposal is sent to the client until the target model checks it.
inline bool muse_history_proposal(std::span<const int32_t> history,
                                  std::span<int64_t> inputs, size_t minimum = 3) {
    if (inputs.size() < 2) return false;
    const auto match = ngram::recent_muse_match(history.data(), history.size(), minimum);
    if (!match.period) return false;
    inputs[0] = history.back();
    return ngram::copy_muse_period(history.data(), history.size(), match.period,
                                    inputs.data() + 1, inputs.size() - 1);
}

// The first mismatch is itself an exact target prediction. It becomes
// the input of the next step. Discard only model states after this point.
inline size_t muse_verified_prefix(std::span<const int64_t> inputs,
                                   std::span<const int64_t> predictions) {
    if (inputs.size() != predictions.size() || inputs.empty()) return 0;
    size_t keep = 1;
    while (keep < inputs.size() && inputs[keep] == predictions[keep-1]) ++keep;
    return keep;
}

} // namespace strata::muse_glimmer
