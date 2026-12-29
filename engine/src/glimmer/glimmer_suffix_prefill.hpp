#pragma once

#include "glimmer_suffix.hpp"

#include <future>
#include <system_error>

namespace strata::glimmer {

// One outstanding CPU index build per solo generate call. The prompt outlives
// this object. On early EOS, cancellation or a prefill exception the future
// joins before any subsequent request can use the same drafter.
class SuffixPrefill {
public:
    static constexpr size_t kMinUncached = 1024;

    SuffixPrefill(SuffixDrafter& dst, const std::vector<int32_t>& prompt,
                  size_t uncached, bool overlap) : dst_(dst), prompt_(prompt) {
        if (!overlap || uncached < kMinUncached || !dst_.room_for_first_token(prompt.size())) return;
        try {
            work_ = std::async(std::launch::async, [&dst, &prompt] { dst.reset(prompt); });
        } catch (const std::system_error&) {
            // Thread limits should only affect throughput.
        }
    }
    SuffixPrefill(const SuffixPrefill&) = delete;
    SuffixPrefill& operator=(const SuffixPrefill&) = delete;
    bool started() const noexcept { return work_.valid(); }

    void finish(int32_t first) {
        if (!work_.valid()) {
            dst_.reset(prompt_, first);
            return;
        }
        work_.get();
        dst_.commit(1, &first);
    }

private:
    SuffixDrafter& dst_;
    const std::vector<int32_t>& prompt_;
    std::future<void> work_;
};

} // namespace strata::glimmer
