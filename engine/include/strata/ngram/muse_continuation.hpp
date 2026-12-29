#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace strata::ngram {

// Only committed token IDs enter the lookup. An overlapping continuation is
// a proposal with a known period, never a reason to skip target verification.
struct MuseMatch {
    size_t length = 0;
    size_t period = 0;
};

inline MuseMatch recent_muse_match(const int32_t* ids, size_t n, size_t minimum = 3) noexcept {
    if (!ids || !minimum || minimum > 32 || n <= minimum) return {};
    const size_t horizon = std::min<size_t>(n - 1, 8192);
    size_t best = minimum - 1, period = 0;
    for (size_t lag = 1; lag <= horizon && n - lag > best; ++lag) {
        if (ids[n - lag - 1] != ids[n - 1]) continue;
        const size_t limit = std::min<size_t>(n - lag, 32);
        size_t match = 1;
        while (match < limit && ids[n - lag - 1 - match] == ids[n - 1 - match]) ++match;
        if (match <= best) continue;
        period = lag;
        best = match;
        if (best == 32) break;
    }
    return period ? MuseMatch{best, period} : MuseMatch{};
}

template <class Token>
inline bool copy_muse_period(const int32_t* history, size_t n, size_t period,
                             Token* continuation, size_t count) noexcept {
    if (!history || !continuation || !period || period >= n || !count) return false;
    for (size_t i = 0; i < count; ++i)
        continuation[i] = history[n - period + i % period];
    return true;
}

} // namespace strata::ngram
