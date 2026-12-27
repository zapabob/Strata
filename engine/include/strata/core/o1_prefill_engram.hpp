#pragma once
// engine/include/strata/core/o1_prefill_engram.hpp
// Cleanroom MIT C++20 O(1) Engram / N-gram Search & Prefill-Overlapped Read-Hiding Engine.
//
// Core Design:
//   1. Strict O(1) lookup: fixed-capacity 4-way set-associative hash cache
//      (exact 4-tag bucket probe, zero tree/linear scan, zero heap allocation in hot path, bounded memory).
//   2. Persistent zero-spawn worker thread: eliminates OS thread-creation jitter during Prefill.
//   3. Prefill Latency Hiding: as soon as prompt tokens[0..L-1] enter Prefill (Layer 0),
//      `launch_prefill_prefetch(...)` runs O(1) lookup + backing gather in parallel with Layer 0 GPU GEMMs.
//      When Layer 1 / Layer 14 calls `await_prefill_batch()`, the rows are already staged — hiding read latency inside Prefill!

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace strata::core {

struct O1PrefillStats {
    uint64_t lookups = 0;
    uint64_t cache_hits = 0;
    uint64_t cache_misses = 0;
    double read_us = 0.0;         // background gather/read wall time
    double exposed_wait_us = 0.0; // foreground wait time after Layer 0 Prefill compute overlap
    double overlap_ratio() const noexcept {
        if (read_us <= 1e-6) return 1.0;
        const double hidden = (read_us > exposed_wait_us) ? (read_us - exposed_wait_us) : 0.0;
        return hidden / read_us;
    }
};

// Deterministic 64-bit SplitMix64 O(1) hash
inline constexpr uint64_t o1_mix64(uint64_t x) noexcept {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}

// Compute O(1) N-gram hash key from up to 4 preceding tokens
inline constexpr uint64_t o1_ngram_key(int32_t t0, int32_t t1, int32_t t2, int32_t t3, uint32_t order) noexcept {
    uint64_t h = static_cast<uint64_t>(order) * 0xD6E8FEB86659FD93ULL;
    h = o1_mix64(h ^ static_cast<uint32_t>(t0));
    if (order >= 2) h = o1_mix64(h ^ static_cast<uint32_t>(t1));
    if (order >= 3) h = o1_mix64(h ^ static_cast<uint32_t>(t2));
    if (order >= 4) h = o1_mix64(h ^ static_cast<uint32_t>(t3));
    return h;
}

// Strict O(1) Bounded 4-Way Set-Associative Row Cache (zero dynamic allocation after init)
class O1RowCache {
public:
    static constexpr size_t kWays = 4;

    static constexpr size_t sanitize_slots(size_t n) noexcept {
        size_t s = 4;
        while (s < n && s < (size_t(1) << 30)) s <<= 1;
        return s;
    }

    O1RowCache(size_t total_slots_pow2, size_t row_bytes)
        : num_sets_(sanitize_slots(total_slots_pow2) / kWays),
          set_mask_((sanitize_slots(total_slots_pow2) / kWays) - 1),
          row_bytes_(row_bytes),
          tags_(sanitize_slots(total_slots_pow2), kEmptyTag),
          rr_(sanitize_slots(total_slots_pow2) / kWays, 0),
          data_(sanitize_slots(total_slots_pow2) * row_bytes, 0) {}

    // O(1) lookup: checks exactly 4 fixed ways in one cache line
    const uint8_t* find_o1(uint64_t key) const noexcept {
        const size_t base = (static_cast<size_t>(o1_mix64(key)) & set_mask_) * kWays;
        for (size_t w = 0; w < kWays; ++w) {
            if (tags_[base + w] == key) return data_.data() + (base + w) * row_bytes_;
        }
        return nullptr;
    }

    // O(1) insert: fills empty way or round-robin evicts within the 4-way set
    uint8_t* insert_o1(uint64_t key, const uint8_t* src) noexcept {
        const size_t set_idx = static_cast<size_t>(o1_mix64(key)) & set_mask_;
        const size_t base = set_idx * kWays;
        size_t victim = base + (rr_[set_idx] & (kWays - 1));
        for (size_t w = 0; w < kWays; ++w) {
            if (tags_[base + w] == key || tags_[base + w] == kEmptyTag) {
                victim = base + w;
                break;
            }
        }
        rr_[set_idx] = static_cast<uint8_t>((rr_[set_idx] + 1) & (kWays - 1));
        tags_[victim] = key;
        uint8_t* dst = data_.data() + victim * row_bytes_;
        std::memcpy(dst, src, row_bytes_);
        return dst;
    }

    size_t capacity() const noexcept { return num_sets_ * kWays; }
    size_t row_bytes() const noexcept { return row_bytes_; }
    size_t memory_bytes() const noexcept { return tags_.size() * sizeof(uint64_t) + rr_.size() + data_.size(); }

private:
    static constexpr uint64_t kEmptyTag = ~0ULL;
    size_t num_sets_;
    size_t set_mask_;
    size_t row_bytes_;
    std::vector<uint64_t> tags_;
    std::vector<uint8_t> rr_;
    std::vector<uint8_t> data_;
};

// Prefill-Overlapped O(1) Engram / N-gram Prefetcher with Persistent Zero-Spawn Worker Thread
class O1PrefillHiddenReader {
public:
    using FetchRowFn = std::function<void(uint64_t key, uint8_t* dst_row)>;

    O1PrefillHiddenReader(size_t cache_slots_pow2, size_t row_bytes, size_t max_batch_tokens = 4096)
        : cache_(cache_slots_pow2, row_bytes),
          row_bytes_(row_bytes),
          staging_(max_batch_tokens * row_bytes, 0),
          worker_([this]() { worker_loop(); }) {}

    ~O1PrefillHiddenReader() {
        {
            std::lock_guard<std::mutex> lk(mu_);
            stop_ = true;
        }
        cv_work_.notify_one();
        if (worker_.joinable()) worker_.join();
    }

    O1PrefillHiddenReader(const O1PrefillHiddenReader&) = delete;
    O1PrefillHiddenReader& operator=(const O1PrefillHiddenReader&) = delete;

    void launch_prefill_prefetch(std::vector<uint64_t> keys, FetchRowFn fetch_fn) {
        std::unique_lock<std::mutex> lk(mu_);
        cv_done_.wait(lk, [this]() { return !busy_; });
        const size_t n = keys.size();
        if (n * row_bytes_ > staging_.size()) {
            staging_.resize(n * row_bytes_);
        }
        batch_count_ = n;
        pending_keys_ = std::move(keys);
        pending_fn_ = std::move(fetch_fn);
        busy_ = true;
        lk.unlock();
        cv_work_.notify_one();
    }

    const uint8_t* await_prefill_batch(O1PrefillStats* out_stats = nullptr) {
        const auto w0 = std::chrono::steady_clock::now();
        std::unique_lock<std::mutex> lk(mu_);
        cv_done_.wait(lk, [this]() { return !busy_; });
        const auto w1 = std::chrono::steady_clock::now();
        last_stats_.exposed_wait_us = std::chrono::duration<double, std::micro>(w1 - w0).count();
        if (out_stats) *out_stats = last_stats_;
        return staging_.data();
    }

    size_t batch_count() const noexcept { return batch_count_; }
    size_t row_bytes() const noexcept { return row_bytes_; }
    const O1PrefillStats& last_stats() const noexcept { return last_stats_; }

private:
    void worker_loop() {
        while (true) {
            std::vector<uint64_t> keys;
            FetchRowFn fn;
            {
                std::unique_lock<std::mutex> lk(mu_);
                cv_work_.wait(lk, [this]() { return stop_ || busy_; });
                if (stop_ && !busy_) return;
                keys = std::move(pending_keys_);
                fn = std::move(pending_fn_);
            }
            const auto t0 = std::chrono::steady_clock::now();
            uint64_t hits = 0, misses = 0;
            for (size_t i = 0; i < keys.size(); ++i) {
                const uint64_t k = keys[i];
                uint8_t* out = staging_.data() + i * row_bytes_;
                if (const uint8_t* cached = cache_.find_o1(k)) {
                    std::memcpy(out, cached, row_bytes_);
                    ++hits;
                } else {
                    fn(k, out);
                    cache_.insert_o1(k, out);
                    ++misses;
                }
            }
            const auto t1 = std::chrono::steady_clock::now();
            {
                std::lock_guard<std::mutex> lk(mu_);
                last_stats_.lookups = keys.size();
                last_stats_.cache_hits = hits;
                last_stats_.cache_misses = misses;
                last_stats_.read_us = std::chrono::duration<double, std::micro>(t1 - t0).count();
                busy_ = false;
            }
            cv_done_.notify_all();
        }
    }

    O1RowCache cache_;
    size_t row_bytes_;
    std::vector<uint8_t> staging_;
    size_t batch_count_ = 0;
    std::mutex mu_;
    std::condition_variable cv_work_;
    std::condition_variable cv_done_;
    bool busy_ = false;
    bool stop_ = false;
    std::vector<uint64_t> pending_keys_;
    FetchRowFn pending_fn_;
    O1PrefillStats last_stats_{};
    std::thread worker_;
};

}  // namespace strata::core
