#pragma once
// tools/hierarchical_o1_kv/hakua_o1_kv.hpp
// Cleanroom MIT C++20 implementation of Strict Total-O(1) Hierarchical Sparse KV-Cache:
//   1. FP64 Cody-Waite modular RoPE (zero phase collapse at 500M+ token horizons)
//   2. 4-Token Strided Phase-Aligned Closed-Form Hyperbolic Interpolation (Z_4 / M_4)
//   3. SalienceNeedleVault (4-way set-associative O(1) exact mid-context needle pinning)
//   4. HorizonKV-inspired (MIT, Copyright (c) 2026 Ash Hart, cleanroom C++20 adaptation)
//      QBox x KBox (SBOX-8) Dual-Channel (UB u Midpoint) Fixed-Budget Sparse O(1) Selection,
//      Bounded Host-RAM INT8 Cold Tile Ring, ri=16 Staggered Refresh, & Range Tombstoning
//   5. Bounded W-TinyLFU Anchor Store, Dual Abstention Gate, & Julietta Cayley-RoPE Bridge
//
// Zero dynamic heap allocations after construction (NASA JPL Power of 10 Rule 3).

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

namespace hakua::o1kv {

// Exact FP64 Cody-Waite modular angle reduction: theta = pos * inv_freq (mod 2*pi)
// Eliminates FP32 phase collapse at ultra-long horizons (e.g. 500M tokens).
inline void cody_waite_sincos(int64_t pos, double inv_freq, double& out_sin, double& out_cos) noexcept {
    constexpr double kTwoPiHi = 6.28318530717958623200;     // high 53 bits of 2*pi
    constexpr double kTwoPiLo = 2.44929359829470641357e-16; // low residual of 2*pi
    const double theta = static_cast<double>(pos) * inv_freq;
    const double k = std::rint(theta / kTwoPiHi);
    const double rem = (theta - k * kTwoPiHi) - k * kTwoPiLo;
    out_sin = std::sin(rem);
    out_cos = std::cos(rem);
}

// Apply FP64 Cody-Waite RoPE (sign=+1 forward rotate, sign=-1 inverse de-rotate to phase 0)
inline void apply_cody_waite_rope(
    const float* in, float* out, uint32_t head_dim, int64_t pos, double rope_theta, int sign = +1) noexcept
{
    const uint32_t half = head_dim / 2;
    for (uint32_t i = 0; i < half; ++i) {
        const double inv_freq = std::pow(rope_theta, -2.0 * static_cast<double>(i) / static_cast<double>(head_dim));
        double s = 0.0, c = 1.0;
        cody_waite_sincos(pos, inv_freq, s, c);
        if (sign < 0) s = -s;
        const double x0 = static_cast<double>(in[2 * i]);
        const double x1 = static_cast<double>(in[2 * i + 1]);
        out[2 * i]     = static_cast<float>(x0 * c - x1 * s);
        out[2 * i + 1] = static_cast<float>(x0 * s + x1 * c);
    }
}

// Exact overflow-free closed-form hyperbolic log-partition & intra-tile moment for a 4-token
// linearly interpolated tile at offsets u = (-1.5, -0.5, +0.5, +1.5):
//   sum_{j=0}^3 exp(mu + alpha * u_j) = 4 * Z_4(alpha) * exp(mu)
//   sum_{j=0}^3 exp(mu + alpha * u_j) * (mu_V + u_j * delta_V) / denom = mu_V + M_4(alpha) * delta_V
// Strictly bounded: log_z4(0) = 0, M_4(alpha) in [-1.5, +1.5] for all alpha in R.
inline void strided4_hyperbolic_factors(double alpha, float& out_log_z4, float& out_m4) noexcept {
    const double a = std::abs(alpha);
    const double e1 = std::exp(-a);
    const double e2 = e1 * e1;
    const double e3 = e2 * e1;
    const double sum_exp = 1.0 + e1 + e2 + e3;
    out_log_z4 = static_cast<float>(1.5 * a + std::log(0.25 * sum_exp));
    const double num = 1.5 * (1.0 - e3) + 0.5 * (e1 - e2);
    const double m = (alpha >= 0.0 ? 1.0 : -1.0) * (num / sum_exp);
    out_m4 = static_cast<float>(m);
}

// IEEE-754-sound sign-split interval upper bound (adapted from HorizonKV MIT QBox x KBox):
//   UB(q0, [k_lo, k_hi]) = sum_j (max(q0_j, 0) * k_hi_j + min(q0_j, 0) * k_lo_j) + Higham margin.
inline float qbox_kbox_upper_bound(
    const float* q0, double q_l2, const float* k_lo, const float* k_hi, uint32_t head_dim) noexcept
{
    double ub = 0.0;
    double n_lo = 0.0;
    double n_hi = 0.0;
    for (uint32_t j = 0; j < head_dim; ++j) {
        const double qv = static_cast<double>(q0[j]);
        const double klo = static_cast<double>(k_lo[j]);
        const double khi = static_cast<double>(k_hi[j]);
        ub += (qv >= 0.0) ? (qv * khi) : (qv * klo);
        n_lo += klo * klo;
        n_hi += khi * khi;
    }
    constexpr double kFp32UnitRoundoff = 1.1920928955078125e-7; // 2^-23
    const double gamma_d = static_cast<double>(head_dim) * kFp32UnitRoundoff;
    const double k_bound = std::sqrt(std::max(n_lo, n_hi));
    return static_cast<float>(ub + gamma_d * q_l2 * k_bound);
}

// Bounded 4-bit Count-Min Sketch (W-TinyLFU) with periodic halving epochs -- strict O(1) memory.
class TinyLfuSketch {
public:
    static constexpr uint32_t kWidth = 2048;
    static constexpr uint32_t kMask = kWidth - 1;
    static constexpr uint32_t kHalvePeriod = 16384;

    void reset() noexcept {
        for (auto& row : table_) row.fill(0);
        ops_ = 0;
        halving_epochs_ = 0;
    }

    uint8_t increment_and_estimate(uint64_t key) noexcept {
        if (++ops_ >= kHalvePeriod) {
            halve();
        }
        uint8_t mn = 15;
        for (uint32_t r = 0; r < 4; ++r) {
            const uint32_t idx = hash_row(key, r) & kMask;
            if (table_[r][idx] < 15) table_[r][idx]++;
            if (table_[r][idx] < mn) mn = table_[r][idx];
        }
        return mn;
    }

    uint8_t estimate(uint64_t key) const noexcept {
        uint8_t mn = 15;
        for (uint32_t r = 0; r < 4; ++r) {
            const uint32_t idx = hash_row(key, r) & kMask;
            if (table_[r][idx] < mn) mn = table_[r][idx];
        }
        return mn;
    }

    uint64_t halving_epochs() const noexcept { return halving_epochs_; }

private:
    static uint32_t hash_row(uint64_t x, uint32_t r) noexcept {
        x ^= (0x9e3779b97f4a7c15ull * (r + 1));
        x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
        x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
        return static_cast<uint32_t>(x ^ (x >> 31));
    }

    void halve() noexcept {
        for (auto& row : table_) {
            for (uint8_t& c : row) c >>= 1;
        }
        ops_ = 0;
        halving_epochs_++;
    }

    std::array<std::array<uint8_t, kWidth>, 4> table_{};
    uint32_t ops_ = 0;
    uint64_t halving_epochs_ = 0;
};

// Strict O(1) 4-Way Set-Associative Salience Needle Vault (zero VRAM growth).
// Pins high-salience mid-context exact facts (numbers, identifiers, UUIDs, variable names)
// verbatim with exact canonical phase-0 K and V when evicted from the Recent Window.
class SalienceNeedleVault {
public:
    static constexpr size_t kWays = 4;

    struct Entry {
        int64_t pos = -1;
        uint64_t hash = 0;
        float salience = -1.0f;
        bool valid = false;
    };

    static constexpr size_t sanitize_slots(size_t n) noexcept {
        size_t s = 4;
        while (s < n && s < (size_t(1) << 24)) s <<= 1;
        return s;
    }

    SalienceNeedleVault(size_t capacity_pow2 = 64, uint32_t head_dim = 64)
        : num_sets_(sanitize_slots(capacity_pow2) / kWays),
          set_mask_((sanitize_slots(capacity_pow2) / kWays) - 1),
          head_dim_(head_dim),
          entries_(sanitize_slots(capacity_pow2)),
          k_buf_(sanitize_slots(capacity_pow2) * head_dim, 0.0f),
          v_buf_(sanitize_slots(capacity_pow2) * head_dim, 0.0f) {}

    void reset() noexcept {
        for (auto& e : entries_) e = Entry{};
        std::fill(k_buf_.begin(), k_buf_.end(), 0.0f);
        std::fill(v_buf_.begin(), v_buf_.end(), 0.0f);
    }

    static constexpr uint64_t mix64(uint64_t x) noexcept {
        x += 0x9E3779B97F4A7C15ULL;
        x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
        x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
        return x ^ (x >> 31);
    }

    bool admit_o1(int64_t pos, uint64_t hash, float salience, const float* k0, const float* v) noexcept {
        if (hash == 0) return false;
        const size_t base = (static_cast<size_t>(mix64(hash)) & set_mask_) * kWays;
        size_t victim = base;
        float min_sal = 1e30f;
        for (size_t w = 0; w < kWays; ++w) {
            const auto& e = entries_[base + w];
            if (e.valid && e.hash == hash) {
                victim = base + w;
                min_sal = -1.0f;
                break;
            }
            // A hole can precede an existing hash after revocation. Search all ways.
            if (!e.valid) {
                if (min_sal >= 0) victim = base + w;
                min_sal = -1.0f;
            } else if (e.salience < min_sal) {
                min_sal = e.salience;
                victim = base + w;
            }
        }
        if (salience <= min_sal) return false;
        entries_[victim] = Entry{pos, hash, salience, true};
        std::memcpy(k_buf_.data() + victim * head_dim_, k0, head_dim_ * sizeof(float));
        std::memcpy(v_buf_.data() + victim * head_dim_, v, head_dim_ * sizeof(float));
        return true;
    }

    bool revoke_o1(uint64_t hash) noexcept {
        const size_t base = (static_cast<size_t>(mix64(hash)) & set_mask_) * kWays;
        for (size_t w = 0; w < kWays; ++w) {
            auto& e = entries_[base + w];
            if (e.valid && e.hash == hash) {
                e.valid = false;
                return true;
            }
        }
        return false;
    }

    void tombstone_range(int64_t pos_begin, int64_t pos_end) noexcept {
        for (auto& e : entries_) {
            if (e.valid && e.pos >= pos_begin && e.pos < pos_end) e.valid = false;
        }
    }

    const Entry* recall_o1(uint64_t hash, const float** out_k = nullptr, const float** out_v = nullptr) const noexcept {
        const size_t base = (static_cast<size_t>(mix64(hash)) & set_mask_) * kWays;
        for (size_t w = 0; w < kWays; ++w) {
            const auto& e = entries_[base + w];
            if (e.valid && e.hash == hash) {
                if (out_k) *out_k = k_buf_.data() + (base + w) * head_dim_;
                if (out_v) *out_v = v_buf_.data() + (base + w) * head_dim_;
                return &e;
            }
        }
        return nullptr;
    }

    size_t capacity() const noexcept { return entries_.size(); }
    const std::vector<Entry>& entries() const noexcept { return entries_; }
    const float* k_ptr(size_t idx) const noexcept { return k_buf_.data() + idx * head_dim_; }
    const float* v_ptr(size_t idx) const noexcept { return v_buf_.data() + idx * head_dim_; }

    size_t fixed_bytes() const noexcept {
        return entries_.capacity() * sizeof(Entry)
             + (k_buf_.capacity() + v_buf_.capacity()) * sizeof(float);
    }

private:
    size_t num_sets_;
    size_t set_mask_;
    uint32_t head_dim_;
    std::vector<Entry> entries_;
    std::vector<float> k_buf_;
    std::vector<float> v_buf_;
};

// Bounded Host-RAM INT8 Cold Tile Ring with Level-2 SBOX-8 Super-Box Index
// (Cleanroom MIT C++20 adaptation of HorizonKV QBox x KBox + SBOX-8 + ri=16 refresh).
class SBox8ColdRing {
public:
    static constexpr uint32_t kSuperGroup = 8; // 8 tiles * 4 tokens = 32 tokens per SBOX-8

    struct ColdTileMeta {
        int64_t pos_start = -1;
        int64_t pos_end = -1;
        uint32_t mass = 0;
        float scale_mu_k = 0.0f;
        float scale_dk = 0.0f;
        float scale_mu_v = 0.0f;
        float scale_dv = 0.0f;
        bool valid = false;
        bool tombstoned = false;
    };

    struct SuperBoxMeta {
        bool valid = false;
    };

    SBox8ColdRing(uint32_t num_tiles = 128, uint32_t head_dim = 64)
        : num_tiles_(((num_tiles + kSuperGroup - 1) / kSuperGroup) * kSuperGroup),
          num_sboxes_(num_tiles_ / kSuperGroup),
          head_dim_(head_dim),
          tiles_(num_tiles_),
          sboxes_(num_sboxes_),
          q_mu_k_(static_cast<size_t>(num_tiles_) * head_dim, 0),
          q_dk_(static_cast<size_t>(num_tiles_) * head_dim, 0),
          q_mu_v_(static_cast<size_t>(num_tiles_) * head_dim, 0),
          q_dv_(static_cast<size_t>(num_tiles_) * head_dim, 0),
          tile_k_lo_(static_cast<size_t>(num_tiles_) * head_dim, 0.0f),
          tile_k_hi_(static_cast<size_t>(num_tiles_) * head_dim, 0.0f),
          sbox_lo_(static_cast<size_t>(num_sboxes_) * head_dim, 0.0f),
          sbox_hi_(static_cast<size_t>(num_sboxes_) * head_dim, 0.0f),
          sbox_mid_(static_cast<size_t>(num_sboxes_) * head_dim, 0.0f) {}

    void reset() noexcept {
        for (auto& t : tiles_) t = ColdTileMeta{};
        for (auto& sb : sboxes_) sb = SuperBoxMeta{};
        std::fill(q_mu_k_.begin(), q_mu_k_.end(), int8_t{0});
        std::fill(q_dk_.begin(), q_dk_.end(), int8_t{0});
        std::fill(q_mu_v_.begin(), q_mu_v_.end(), int8_t{0});
        std::fill(q_dv_.begin(), q_dv_.end(), int8_t{0});
        std::fill(tile_k_lo_.begin(), tile_k_lo_.end(), 0.0f);
        std::fill(tile_k_hi_.begin(), tile_k_hi_.end(), 0.0f);
        std::fill(sbox_lo_.begin(), sbox_lo_.end(), 0.0f);
        std::fill(sbox_hi_.begin(), sbox_hi_.end(), 0.0f);
        std::fill(sbox_mid_.begin(), sbox_mid_.end(), 0.0f);
        cursor_ = 0;
    }

    // Archive one 4-token interpolated tile into INT8 Host-RAM ring and update its parent SBOX-8.
    size_t push_tile(
        int64_t pos_start, int64_t pos_end, uint32_t mass,
        const float* mu_k, const float* dk,
        const float* mu_v, const float* dv,
        const float* k_lo, const float* k_hi) noexcept
    {
        if (num_tiles_ == 0) return std::numeric_limits<size_t>::max();
        const size_t idx = cursor_;
        cursor_ = (cursor_ + 1) % num_tiles_;

        ColdTileMeta meta{};
        meta.pos_start = pos_start;
        meta.pos_end = pos_end;
        meta.mass = mass;
        meta.scale_mu_k = quantize_row_int8(mu_k, q_mu_k_.data() + idx * head_dim_, head_dim_);
        meta.scale_dk   = quantize_row_int8(dk,   q_dk_.data()   + idx * head_dim_, head_dim_);
        meta.scale_mu_v = quantize_row_int8(mu_v, q_mu_v_.data() + idx * head_dim_, head_dim_);
        meta.scale_dv   = quantize_row_int8(dv,   q_dv_.data()   + idx * head_dim_, head_dim_);
        meta.valid = true;
        meta.tombstoned = false;
        tiles_[idx] = meta;

        std::memcpy(tile_k_lo_.data() + idx * head_dim_, k_lo, head_dim_ * sizeof(float));
        std::memcpy(tile_k_hi_.data() + idx * head_dim_, k_hi, head_dim_ * sizeof(float));
        rebuild_sbox(idx / kSuperGroup);
        return idx;
    }

    void tombstone_range(int64_t pos_begin, int64_t pos_end) noexcept {
        for (size_t i = 0; i < num_tiles_; ++i) {
            auto& t = tiles_[i];
            if (t.valid && t.pos_end >= pos_begin && t.pos_start < pos_end) {
                t.tombstoned = true;
            }
        }
        for (size_t g = 0; g < num_sboxes_; ++g) rebuild_sbox(g);
    }

    // Dual-Channel (UB u Midpoint) SBOX-8 hierarchical fixed-budget selection (strict O(1) output count).
    // Returns number of selected tiles written into `out_indices` (sorted chronologically by pos_start).
    size_t select_sparse_o1(
        const float* q0,
        int64_t max_pos_exclusive,
        size_t budget,
        size_t* out_indices,
        uint32_t& out_pruned_sboxes) const noexcept
    {
        out_pruned_sboxes = 0;
        if (budget == 0 || num_tiles_ == 0) return 0;

        double q_n2 = 0.0;
        for (uint32_t j = 0; j < head_dim_; ++j) q_n2 += double(q0[j]) * double(q0[j]);
        const double q_l2 = std::sqrt(q_n2);

        // Maintain top-K candidates in fixed caller buffer `out_indices` (no heap allocation).
        size_t count = 0;
        float worst_score = -1e30f;
        size_t worst_pos = 0;

        auto recompute_worst = [&](const float* scores) noexcept {
            worst_score = scores[0];
            worst_pos = 0;
            for (size_t k = 1; k < count; ++k) {
                if (scores[k] < worst_score) {
                    worst_score = scores[k];
                    worst_pos = k;
                }
            }
        };

        // Stack-bounded score tracker (capped at 64 fixed sparse budget slots -- Power of 10 Rule 2 & 3)
        constexpr size_t kMaxSparseBudget = 64;
        const size_t eff_budget = std::min(budget, kMaxSparseBudget);
        std::array<float, kMaxSparseBudget> sel_scores{};

        for (size_t g = 0; g < num_sboxes_; ++g) {
            if (!sboxes_[g].valid) continue;
            const float sb_ub = qbox_kbox_upper_bound(
                q0, q_l2, sbox_lo_.data() + g * head_dim_, sbox_hi_.data() + g * head_dim_, head_dim_);
            float sb_mid = 0.0f;
            const float* mid_p = sbox_mid_.data() + g * head_dim_;
            for (uint32_t j = 0; j < head_dim_; ++j) sb_mid += q0[j] * mid_p[j];
            const float sb_dual = std::max(sb_ub, sb_mid);

            // Exact SBOX-8 pruning once budget is full and neither UB nor Midpoint can beat worst selected tile
            if (count == eff_budget && sb_dual <= worst_score) {
                out_pruned_sboxes++;
                continue;
            }

            const size_t base = g * kSuperGroup;
            for (size_t off = 0; off < kSuperGroup; ++off) {
                const size_t idx = base + off;
                const auto& t = tiles_[idx];
                if (!t.valid || t.tombstoned || t.mass == 0 || t.pos_end >= max_pos_exclusive) continue;

                const float t_ub = qbox_kbox_upper_bound(
                    q0, q_l2, tile_k_lo_.data() + idx * head_dim_, tile_k_hi_.data() + idx * head_dim_, head_dim_);
                const int8_t* qmk = q_mu_k_.data() + idx * head_dim_;
                float dot_f = 0.0f;
                for (uint32_t j = 0; j < head_dim_; ++j) {
                    dot_f += q0[j] * (static_cast<float>(qmk[j]) * t.scale_mu_k);
                }
                // Dual-channel score: max(midpoint, 0.5*(UB + midpoint)) keeps both high-midpoint and high-slope tiles
                const float score = std::max(dot_f, 0.5f * (t_ub + dot_f));

                if (count < eff_budget) {
                    out_indices[count] = idx;
                    sel_scores[count] = score;
                    count++;
                    if (count == eff_budget) recompute_worst(sel_scores.data());
                } else if (score > worst_score) {
                    out_indices[worst_pos] = idx;
                    sel_scores[worst_pos] = score;
                    recompute_worst(sel_scores.data());
                }
            }
        }

        // Chronological `birth_id` (`pos_start`) insertion sort (<= 64 elements, strict O(1))
        for (size_t i = 1; i < count; ++i) {
            const size_t key = out_indices[i];
            const int64_t key_pos = tiles_[key].pos_start;
            size_t j = i;
            while (j > 0 && tiles_[out_indices[j - 1]].pos_start > key_pos) {
                out_indices[j] = out_indices[j - 1];
                --j;
            }
            out_indices[j] = key;
        }
        return count;
    }

    // Dequantize & evaluate closed-form 4-token hyperbolic logit and value vector for cold tile `idx`.
    void eval_tile_hyperbolic(
        size_t idx, const float* q0, float inv_sqrt_d, float& out_logit, float* out_v_interp) const noexcept
    {
        const auto& t = tiles_[idx];
        const int8_t* qmk = q_mu_k_.data() + idx * head_dim_;
        const int8_t* qdk = q_dk_.data()   + idx * head_dim_;
        const int8_t* qmv = q_mu_v_.data() + idx * head_dim_;
        const int8_t* qdv = q_dv_.data()   + idx * head_dim_;

        double dot_mu = 0.0;
        double dot_dk = 0.0;
        for (uint32_t j = 0; j < head_dim_; ++j) {
            dot_mu += double(q0[j]) * (double(qmk[j]) * double(t.scale_mu_k));
            dot_dk += double(q0[j]) * (double(qdk[j]) * double(t.scale_dk));
        }
        float log_z4 = 0.0f;
        float m4 = 0.0f;
        strided4_hyperbolic_factors(dot_dk * double(inv_sqrt_d), log_z4, m4);
        out_logit = static_cast<float>(dot_mu) * inv_sqrt_d
                  + std::log(static_cast<float>(t.mass))
                  + log_z4;
        for (uint32_t j = 0; j < head_dim_; ++j) {
            const float mv = static_cast<float>(qmv[j]) * t.scale_mu_v;
            const float dv = static_cast<float>(qdv[j]) * t.scale_dv;
            out_v_interp[j] = mv + m4 * dv;
        }
    }

    uint32_t num_tiles() const noexcept { return num_tiles_; }
    uint32_t num_sboxes() const noexcept { return num_sboxes_; }
    const std::vector<ColdTileMeta>& tiles() const noexcept { return tiles_; }

    size_t fixed_bytes() const noexcept {
        return tiles_.capacity() * sizeof(ColdTileMeta)
             + sboxes_.capacity() * sizeof(SuperBoxMeta)
             + (q_mu_k_.capacity() + q_dk_.capacity() + q_mu_v_.capacity() + q_dv_.capacity()) * sizeof(int8_t)
             + (tile_k_lo_.capacity() + tile_k_hi_.capacity()
                + sbox_lo_.capacity() + sbox_hi_.capacity() + sbox_mid_.capacity()) * sizeof(float);
    }

private:
    static float quantize_row_int8(const float* src, int8_t* dst, uint32_t d) noexcept {
        float amax = 0.0f;
        for (uint32_t j = 0; j < d; ++j) amax = std::max(amax, std::abs(src[j]));
        if (amax < 1e-12f) {
            std::memset(dst, 0, d);
            return 0.0f;
        }
        const float scale = amax / 127.0f;
        const float inv = 127.0f / amax;
        for (uint32_t j = 0; j < d; ++j) {
            const int q = static_cast<int>(std::lrint(src[j] * inv));
            dst[j] = static_cast<int8_t>(std::clamp(q, -127, 127));
        }
        return scale;
    }

    void rebuild_sbox(size_t g) noexcept {
        const size_t base = g * kSuperGroup;
        float* glo = sbox_lo_.data() + g * head_dim_;
        float* ghi = sbox_hi_.data() + g * head_dim_;
        float* gmid = sbox_mid_.data() + g * head_dim_;
        bool any = false;
        for (size_t off = 0; off < kSuperGroup; ++off) {
            const size_t idx = base + off;
            const auto& t = tiles_[idx];
            if (!t.valid || t.tombstoned || t.mass == 0) continue;
            const float* tlo = tile_k_lo_.data() + idx * head_dim_;
            const float* thi = tile_k_hi_.data() + idx * head_dim_;
            if (!any) {
                std::memcpy(glo, tlo, head_dim_ * sizeof(float));
                std::memcpy(ghi, thi, head_dim_ * sizeof(float));
                any = true;
            } else {
                for (uint32_t j = 0; j < head_dim_; ++j) {
                    if (tlo[j] < glo[j]) glo[j] = tlo[j];
                    if (thi[j] > ghi[j]) ghi[j] = thi[j];
                }
            }
        }
        sboxes_[g].valid = any;
        if (any) {
            for (uint32_t j = 0; j < head_dim_; ++j) gmid[j] = 0.5f * (glo[j] + ghi[j]);
        }
    }

    uint32_t num_tiles_;
    uint32_t num_sboxes_;
    uint32_t head_dim_;
    size_t cursor_ = 0;
    std::vector<ColdTileMeta> tiles_;
    std::vector<SuperBoxMeta> sboxes_;
    std::vector<int8_t> q_mu_k_;
    std::vector<int8_t> q_dk_;
    std::vector<int8_t> q_mu_v_;
    std::vector<int8_t> q_dv_;
    std::vector<float> tile_k_lo_;
    std::vector<float> tile_k_hi_;
    std::vector<float> sbox_lo_;
    std::vector<float> sbox_hi_;
    std::vector<float> sbox_mid_;
};

struct HierarchicalConfig {
    uint32_t head_dim = 64;
    uint32_t sink_slots = 8;
    uint32_t window_slots = 64;
    uint32_t tier_m_slots = 64;        // 4-token strided hyperbolic interpolated tiles
    uint32_t tier_l_slots = 64;        // 16x coarsened phase-aligned prototypes
    uint32_t tier_d_slots = 256;       // Bounded deterministic W-TinyLFU anchor store
    uint32_t needle_vault_slots = 64;  // 4-way set-associative O(1) exact mid-context needle vault
    uint32_t cold_tile_slots = 128;    // Bounded Host-RAM INT8 cold ring (SBOX-8 indexed)
    uint32_t sparse_cold_budget = 8;   // Fixed O(1) sparse cold tiles recalled per query
    uint32_t refresh_interval = 16;    // HorizonKV ri=16 staggered active-page refresh cadence
    float needle_salience_floor = 0.70f;
    double rope_theta = 1000000.0;
    float abstain_sim_floor = 0.28f;
    float abstain_margin_floor = 0.04f;
};

struct KvSlot {
    int64_t pos = -1;
    int64_t pos_start = -1;
    uint64_t key_id = 0;
    uint32_t mass = 0;      // m_r: number of represented tokens (0 = empty)
    uint32_t version = 0;
    float salience = 0.0f;
    bool has_interp_slope = false;
    bool revoked = false;
};

struct RecallResult {
    bool abstained = true;
    int64_t matched_pos = -1;
    uint64_t matched_key_id = 0;
    float best_sim = -1.0f;
    float margin = 0.0f;
};

// Strict Total-O(1) Hierarchical Sparse KV-Cache: ALL memory is allocated once in constructor.
// Zero dynamic allocations during ingest, 4-token interpolation, SBOX-8 recall, rebase, or attend.
class HierarchicalO1Kv {
public:
    explicit HierarchicalO1Kv(const HierarchicalConfig& cfg = {})
        : cfg_(cfg),
          needle_vault_(cfg.needle_vault_slots, cfg.head_dim),
          cold_ring_(cfg.cold_tile_slots, cfg.head_dim)
    {
        const size_t total = total_slots();
        const size_t max_eval = total + needle_vault_.capacity() + 64;
        slots_.resize(total);
        k_buf_.assign(total * cfg_.head_dim, 0.0f);
        v_buf_.assign(total * cfg_.head_dim, 0.0f);
        dk_buf_.assign(cfg_.tier_m_slots * cfg_.head_dim, 0.0f);
        dv_buf_.assign(cfg_.tier_m_slots * cfg_.head_dim, 0.0f);
        tmp_k0_.assign(cfg_.head_dim, 0.0f);
        tmp_klo_.assign(cfg_.head_dim, 0.0f);
        tmp_khi_.assign(cfg_.head_dim, 0.0f);
        tmp_q0_.assign(cfg_.head_dim, 0.0f);
        tmp_cold_v_.assign(cfg_.head_dim, 0.0f);
        tmp_logits_.assign(max_eval, -1e30f);
        tmp_m4_.assign(total, 0.0f);
        cached_cold_indices_.assign(64, 0);
        reset();
    }

    void reset() noexcept {
        for (auto& s : slots_) s = KvSlot{};
        std::fill(k_buf_.begin(), k_buf_.end(), 0.0f);
        std::fill(v_buf_.begin(), v_buf_.end(), 0.0f);
        std::fill(dk_buf_.begin(), dk_buf_.end(), 0.0f);
        std::fill(dv_buf_.begin(), dv_buf_.end(), 0.0f);
        sketch_.reset();
        needle_vault_.reset();
        cold_ring_.reset();
        tokens_ingested_ = 0;
        epoch_offset_ = 0;
        win_cursor_ = 0;
        m_cursor_ = 0;
        l_cursor_ = 0;
        m_accum_count_ = 0;
        l_accum_count_ = 0;
        tier_l_wraps_ = 0;
        attend_step_ = 0;
        cached_cold_count_ = 0;
        last_pruned_sboxes_ = 0;
    }

    size_t total_slots() const noexcept {
        return cfg_.sink_slots + cfg_.window_slots + cfg_.tier_m_slots + cfg_.tier_l_slots + cfg_.tier_d_slots + 4;
    }

    size_t fixed_bytes() const noexcept {
        return slots_.capacity() * sizeof(KvSlot)
             + (k_buf_.capacity() + v_buf_.capacity() + dk_buf_.capacity() + dv_buf_.capacity()
                + tmp_k0_.capacity() + tmp_klo_.capacity() + tmp_khi_.capacity()
                + tmp_q0_.capacity() + tmp_cold_v_.capacity()
                + tmp_logits_.capacity() + tmp_m4_.capacity()) * sizeof(float)
             + cached_cold_indices_.capacity() * sizeof(size_t)
             + sizeof(TinyLfuSketch)
             + needle_vault_.fixed_bytes()
             + cold_ring_.fixed_bytes();
    }

    // Ingest one token at absolute position `pos`. Strict O(1) time & memory.
    void ingest(int64_t pos, uint64_t key_id, const float* k_rot, const float* v, float salience = 0.0f) noexcept {
        // Restore only the epoch shift. Per-token de-rotation destroys relative phase.
        apply_cody_waite_rope(k_rot, tmp_k0_.data(), cfg_.head_dim, epoch_offset_, cfg_.rope_theta, +1);

        if (tokens_ingested_ < cfg_.sink_slots) {
            write_slot(static_cast<size_t>(tokens_ingested_), pos, key_id, 1, 1, salience, tmp_k0_.data(), v);
        } else {
            const size_t w_idx = cfg_.sink_slots + win_cursor_;
            if (slots_[w_idx].mass > 0 && !slots_[w_idx].revoked) {
                demote_from_window(w_idx);
            }
            write_slot(w_idx, pos, key_id, 1, 1, salience, tmp_k0_.data(), v);
            win_cursor_ = (win_cursor_ + 1) % cfg_.window_slots;
        }

        if (key_id != 0 && salience > 0.0f) {
            // Search-only anchors use content vectors and carry no attention mass.
            apply_cody_waite_rope(k_rot, tmp_k0_.data(), cfg_.head_dim, pos - epoch_offset_, cfg_.rope_theta, -1);
            admit_anchor(pos, key_id, salience, tmp_k0_.data(), v);
        }
        tokens_ingested_++;
    }

    // Revoke a fact by key_id across both Tier-D anchors and SalienceNeedleVault.
    bool revoke(uint64_t key_id) noexcept {
        bool hit = needle_vault_.revoke_o1(key_id);
        const size_t d_base = tier_d_base();
        for (size_t i = 0; i < cfg_.tier_d_slots; ++i) {
            auto& s = slots_[d_base + i];
            if (s.mass > 0 && s.key_id == key_id) {
                s.revoked = true;
                s.mass = 0;
                hit = true;
            }
        }
        return hit;
    }

    // Tombstone a position span [pos_begin, pos_end) (e.g. discarded </think> draft reasoning).
    void tombstone_range(int64_t pos_begin, int64_t pos_end) noexcept {
        for (auto& s : slots_) {
            if (s.mass > 0 && s.pos >= pos_begin && s.pos_start < pos_end) {
                s.revoked = true;
                s.mass = 0;
            }
        }
        uint32_t kept = 0;
        for (uint32_t t = 0; t < m_accum_count_; ++t) {
            const auto& src = slots_[stage_base() + t];
            if (!src.mass || src.revoked) continue;
            if (kept != t) {
                write_slot(stage_base() + kept, src.pos, src.key_id, 1, src.version,
                           src.salience, k_ptr(stage_base() + t), v_ptr(stage_base() + t));
                slots_[stage_base() + t] = KvSlot{};
            }
            ++kept;
        }
        m_accum_count_ = kept;
        needle_vault_.tombstone_range(pos_begin, pos_end);
        cold_ring_.tombstone_range(pos_begin, pos_end);
        cached_cold_count_ = 0;
    }

    // O(1) KV Epoch Rebase: shifts logical coordinate frame by `delta` with Delta 0 B growth.
    void rebase_epoch(int64_t delta) noexcept {
        epoch_offset_ += delta;
    }

    // Direct O(1) 4-way exact needle lookup from SalienceNeedleVault.
    const SalienceNeedleVault::Entry* recall_needle(
        uint64_t key_hash, const float** out_k0 = nullptr, const float** out_v = nullptr) const noexcept
    {
        return needle_vault_.recall_o1(key_hash, out_k0, out_v);
    }

    // Dual Abstention Gate recall over Tier-D anchors (cosine similarity + margin guard).
    RecallResult recall_anchor(const float* q_canonical) const noexcept {
        RecallResult res{};
        const size_t d_base = tier_d_base();
        double q_norm_sq = 0.0;
        for (uint32_t j = 0; j < cfg_.head_dim; ++j) q_norm_sq += double(q_canonical[j]) * double(q_canonical[j]);
        const double q_inv = 1.0 / (std::sqrt(q_norm_sq) + 1e-12);

        float best1 = -2.0f, best2 = -2.0f;
        size_t best_idx = total_slots();
        for (size_t i = 0; i < cfg_.tier_d_slots; ++i) {
            const auto& s = slots_[d_base + i];
            if (s.mass == 0 || s.revoked) continue;
            const float* kb = k_ptr(d_base + i);
            double dot = 0.0, kn_sq = 0.0;
            for (uint32_t j = 0; j < cfg_.head_dim; ++j) {
                dot += double(q_canonical[j]) * double(kb[j]);
                kn_sq += double(kb[j]) * double(kb[j]);
            }
            const float sim = static_cast<float>(dot * q_inv / (std::sqrt(kn_sq) + 1e-12));
            if (sim > best1) {
                best2 = best1;
                best1 = sim;
                best_idx = d_base + i;
            } else if (sim > best2) {
                best2 = sim;
            }
        }
        if (best_idx < total_slots()) {
            const float margin = (best2 > -1.5f) ? (best1 - best2) : best1;
            res.best_sim = best1;
            res.margin = margin;
            if (best1 >= cfg_.abstain_sim_floor && margin >= cfg_.abstain_margin_floor) {
                res.abstained = false;
                res.matched_pos = slots_[best_idx].pos;
                res.matched_key_id = slots_[best_idx].key_id;
            }
        }
        return res;
    }

    // Phase-aligned attention readout with closed-form 4-token hyperbolic interpolation (Tier-M),
    // +log(m_r) mass correction, SalienceNeedleVault, and optional SBOX-8 sparse cold recall.
    // Strictly zero dynamic heap allocations (uses pre-allocated scratch buffers).
    void attend(const float* q_rot, int64_t q_pos, float* out_v, bool include_sparse_cold = false) const noexcept {
        const uint32_t D = cfg_.head_dim;
        std::fill(out_v, out_v + D, 0.0f);
        (void)q_pos; // Already encoded by the caller.
        apply_cody_waite_rope(q_rot, tmp_q0_.data(), D, epoch_offset_, cfg_.rope_theta, +1);

        const float inv_sqrt_d = 1.0f / std::sqrt(static_cast<float>(D));
        const size_t n_hot = total_slots();
        const size_t m_base = tier_m_base();
        const size_t m_end = tier_l_base();
        float max_l = -1e30f;

        int64_t oldest_hot_pos = std::numeric_limits<int64_t>::max();
        for (size_t i = cfg_.sink_slots; i < tier_d_base(); ++i) {
            if (slots_[i].mass > 0 && !slots_[i].revoked && slots_[i].pos_start >= 0) {
                oldest_hot_pos = std::min(oldest_hot_pos, slots_[i].pos_start);
            }
        }
        if (oldest_hot_pos == std::numeric_limits<int64_t>::max()) oldest_hot_pos = 0;

        for (size_t i = 0; i < n_hot; ++i) {
            const auto& s = slots_[i];
            if (!attention_mass(i)) {
                tmp_logits_[i] = -1e30f;
                tmp_m4_[i] = 0.0f;
                continue;
            }
            const float* kb = k_ptr(i);
            double dot = 0.0;
            for (uint32_t j = 0; j < D; ++j) dot += double(tmp_q0_[j]) * double(kb[j]);

            float log_z4 = 0.0f;
            float m4 = 0.0f;
            if (i >= m_base && i < m_end && s.has_interp_slope && s.mass == 4) {
                const float* dkb = dk_ptr(i - m_base);
                double dot_dk = 0.0;
                for (uint32_t j = 0; j < D; ++j) dot_dk += double(tmp_q0_[j]) * double(dkb[j]);
                strided4_hyperbolic_factors(dot_dk * double(inv_sqrt_d), log_z4, m4);
            }
            const float l = static_cast<float>(dot) * inv_sqrt_d
                          + std::log(static_cast<float>(s.mass))
                          + log_z4;
            tmp_logits_[i] = l;
            tmp_m4_[i] = m4;
            if (l > max_l) max_l = l;
        }

        // Optional SBOX-8 sparse O(1) cold recall with ri=16 refresh cadence
        size_t n_cold = 0;
        if (include_sparse_cold && cfg_.sparse_cold_budget > 0) {
            const uint32_t ri = std::max<uint32_t>(1u, cfg_.refresh_interval);
            if ((attend_step_ % ri) == 0 || cached_cold_count_ == 0) {
                cached_cold_count_ = cold_ring_.select_sparse_o1(
                    tmp_q0_.data(), oldest_hot_pos, cfg_.sparse_cold_budget,
                    cached_cold_indices_.data(), last_pruned_sboxes_);
            }
            attend_step_++;
            n_cold = cached_cold_count_;
            for (size_t c = 0; c < n_cold; ++c) {
                float cl = -1e30f;
                cold_ring_.eval_tile_hyperbolic(
                    cached_cold_indices_[c], tmp_q0_.data(), inv_sqrt_d, cl, tmp_cold_v_.data());
                tmp_logits_[n_hot + c] = cl;
                if (cl > max_l) max_l = cl;
            }
        }

        // Vault ownership is independent of sparse cold selection.
        const auto& n_entries = needle_vault_.entries();
        const size_t n_vault = n_entries.size();
        const size_t vault_offset = n_hot + n_cold;
        for (size_t v_i = 0; v_i < n_vault; ++v_i) {
            const auto& ne = n_entries[v_i];
            if (!ne.valid) {
                tmp_logits_[vault_offset + v_i] = -1e30f;
                continue;
            }
            const float* nkb = needle_vault_.k_ptr(v_i);
            double dot = 0.0;
            for (uint32_t j = 0; j < D; ++j) dot += double(tmp_q0_[j]) * double(nkb[j]);
            const float l = static_cast<float>(dot) * inv_sqrt_d;
            tmp_logits_[vault_offset + v_i] = l;
            if (l > max_l) max_l = l;
        }

        const size_t total_eval = vault_offset + n_vault;
        double denom = 0.0;
        for (size_t i = 0; i < total_eval; ++i) {
            if (tmp_logits_[i] <= -1e29f) {
                tmp_logits_[i] = 0.0f;
                continue;
            }
            const float w = std::exp(std::max(tmp_logits_[i] - max_l, -40.0f));
            tmp_logits_[i] = w;
            denom += w;
        }
        const float inv_denom = static_cast<float>(1.0 / (denom + 1e-12));

        for (size_t i = 0; i < n_hot; ++i) {
            const float w = tmp_logits_[i];
            if (w == 0.0f) continue;
            const float p = w * inv_denom;
            const float* vb = v_ptr(i);
            const float m4 = tmp_m4_[i];
            if (i >= m_base && i < m_end && slots_[i].has_interp_slope && m4 != 0.0f) {
                const float* dvb = dv_ptr(i - m_base);
                for (uint32_t j = 0; j < D; ++j) out_v[j] += p * (vb[j] + m4 * dvb[j]);
            } else {
                for (uint32_t j = 0; j < D; ++j) out_v[j] += p * vb[j];
            }
        }
        for (size_t c = 0; c < n_cold; ++c) {
            const float w = tmp_logits_[n_hot + c];
            if (w == 0.0f) continue;
            const float p = w * inv_denom;
            float dummy_l = 0.0f;
            cold_ring_.eval_tile_hyperbolic(
                cached_cold_indices_[c], tmp_q0_.data(), inv_sqrt_d, dummy_l, tmp_cold_v_.data());
            for (uint32_t j = 0; j < D; ++j) out_v[j] += p * tmp_cold_v_[j];
        }
        for (size_t v_i = 0; v_i < n_vault; ++v_i) {
            const float w = tmp_logits_[vault_offset + v_i];
            if (w == 0.0f) continue;
            const float p = w * inv_denom;
            const float* nvb = needle_vault_.v_ptr(v_i);
            for (uint32_t j = 0; j < D; ++j) out_v[j] += p * nvb[j];
        }
    }

    uint64_t tokens_ingested() const noexcept { return tokens_ingested_; }
    uint64_t halving_epochs() const noexcept { return sketch_.halving_epochs(); }
    uint64_t tier_l_wraps() const noexcept { return tier_l_wraps_; }
    uint32_t last_pruned_sboxes() const noexcept { return last_pruned_sboxes_; }
    int64_t epoch_offset() const noexcept { return epoch_offset_; }
    const HierarchicalConfig& config() const noexcept { return cfg_; }
    const std::vector<KvSlot>& slots() const noexcept { return slots_; }
    const SalienceNeedleVault& needle_vault() const noexcept { return needle_vault_; }
    const SBox8ColdRing& cold_ring() const noexcept { return cold_ring_; }
    const float* k_data() const noexcept { return k_buf_.data(); }
    const float* v_data() const noexcept { return v_buf_.data(); }
    const float* dk_data() const noexcept { return dk_buf_.data(); }
    const float* dv_data() const noexcept { return dv_buf_.data(); }
    uint32_t attention_mass(size_t i) const noexcept {
        if (i >= tier_d_base() && i < stage_base()) return 0;
        return slots_[i].revoked ? 0u : slots_[i].mass;
    }
    size_t tier_m_offset() const noexcept { return tier_m_base(); }

private:
    size_t stage_base() const noexcept { return tier_d_base() + cfg_.tier_d_slots; }
    size_t tier_m_base() const noexcept { return cfg_.sink_slots + cfg_.window_slots; }
    size_t tier_l_base() const noexcept { return tier_m_base() + cfg_.tier_m_slots; }
    size_t tier_d_base() const noexcept { return tier_l_base() + cfg_.tier_l_slots; }

    float* k_ptr(size_t idx) noexcept { return k_buf_.data() + idx * cfg_.head_dim; }
    const float* k_ptr(size_t idx) const noexcept { return k_buf_.data() + idx * cfg_.head_dim; }
    float* v_ptr(size_t idx) noexcept { return v_buf_.data() + idx * cfg_.head_dim; }
    const float* v_ptr(size_t idx) const noexcept { return v_buf_.data() + idx * cfg_.head_dim; }
    float* dk_ptr(size_t m_off) noexcept { return dk_buf_.data() + m_off * cfg_.head_dim; }
    const float* dk_ptr(size_t m_off) const noexcept { return dk_buf_.data() + m_off * cfg_.head_dim; }
    float* dv_ptr(size_t m_off) noexcept { return dv_buf_.data() + m_off * cfg_.head_dim; }
    const float* dv_ptr(size_t m_off) const noexcept { return dv_buf_.data() + m_off * cfg_.head_dim; }

    void write_slot(size_t idx, int64_t pos, uint64_t key_id, uint32_t mass, uint32_t ver,
                    float salience, const float* k0, const float* v) noexcept {
        slots_[idx] = KvSlot{pos, pos, key_id, mass, ver, salience, false, false};
        std::memcpy(k_ptr(idx), k0, cfg_.head_dim * sizeof(float));
        std::memcpy(v_ptr(idx), v, cfg_.head_dim * sizeof(float));
    }

    void merge_into(size_t dst_idx, size_t src_idx) noexcept {
        auto& d = slots_[dst_idx];
        const auto& s = slots_[src_idx];
        const uint32_t new_mass = d.mass + s.mass;
        const float wd = static_cast<float>(d.mass) / static_cast<float>(new_mass);
        const float ws = static_cast<float>(s.mass) / static_cast<float>(new_mass);
        float* dk = k_ptr(dst_idx);
        float* dv = v_ptr(dst_idx);
        const float* sk = k_ptr(src_idx);
        const float* sv = v_ptr(src_idx);
        for (uint32_t j = 0; j < cfg_.head_dim; ++j) {
            dk[j] = wd * dk[j] + ws * sk[j];
            dv[j] = wd * dv[j] + ws * sv[j];
        }
        d.mass = new_mass;
        d.pos = s.pos;
        d.has_interp_slope = false;
    }

    void demote_from_window(size_t w_idx) noexcept {
        const auto& ws = slots_[w_idx];
        // 1. Pin high-salience exact mid-context needles verbatim into SalienceNeedleVault in O(1)
        if (ws.key_id != 0 && ws.salience >= cfg_.needle_salience_floor) {
            if (needle_vault_.admit_o1(ws.pos, ws.key_id, ws.salience, k_ptr(w_idx), v_ptr(w_idx))) return;
        }

        // 2. Stage into 4-token strided interpolation buffer & update Tier-M slot
        const uint32_t D = cfg_.head_dim;
        const size_t m_off = m_cursor_;
        const size_t m_idx = tier_m_base() + m_off;
        write_slot(stage_base() + m_accum_count_, ws.pos, ws.key_id, 1, ws.version,
                   ws.salience, k_ptr(w_idx), v_ptr(w_idx));
        if (++m_accum_count_ == 4) {
            // Pending tokens remain individual attention slots until a complete tile commits.
            if (slots_[m_idx].mass && !slots_[m_idx].revoked) demote_to_tier_l(m_idx);
            const int64_t first = slots_[stage_base()].pos;
            write_slot(m_idx, first, 0, 1, 1, 0, k_ptr(stage_base()), v_ptr(stage_base()));
            for (size_t t = 1; t < 4; ++t) merge_into(m_idx, stage_base() + t);
            // Finalize 4-token strided least-squares slope across u = (-1.5, -0.5, +0.5, +1.5)
            // sum(u_j^2) = 2.25 + 0.25 + 0.25 + 2.25 = 5.0
            static constexpr float kU[4] = {-1.5f, -0.5f, 0.5f, 1.5f};
            float* dkp = dk_ptr(m_off);
            float* dvp = dv_ptr(m_off);
            for (uint32_t j = 0; j < D; ++j) {
                float sk = 0.0f;
                float sv = 0.0f;
                float klo = k_ptr(stage_base())[j];
                float khi = k_ptr(stage_base())[j];
                for (uint32_t t = 0; t < 4; ++t) {
                    const float kv_t = k_ptr(stage_base() + t)[j];
                    const float vv_t = v_ptr(stage_base() + t)[j];
                    sk += kU[t] * kv_t;
                    sv += kU[t] * vv_t;
                    if (kv_t < klo) klo = kv_t;
                    if (kv_t > khi) khi = kv_t;
                }
                dkp[j] = sk * 0.2f; // 1 / 5.0
                dvp[j] = sv * 0.2f;
                tmp_klo_[j] = klo;
                tmp_khi_[j] = khi;
            }
            slots_[m_idx].pos_start = first;
            slots_[m_idx].pos = ws.pos;
            slots_[m_idx].has_interp_slope = true;

            // Archive 4-token interpolated tile + KBox envelope into Host-RAM INT8 SBOX-8 Cold Ring
            const size_t written = cold_ring_.push_tile(
                first, ws.pos, 4u,
                k_ptr(m_idx), dkp, v_ptr(m_idx), dvp,
                tmp_klo_.data(), tmp_khi_.data());

            for (size_t t = 0; t < 4; ++t) slots_[stage_base() + t] = KvSlot{};
            // Preserve the refresh cadence unless a selected index changed generation.
            for (size_t i = 0; i < cached_cold_count_; ++i) {
                if (cached_cold_indices_[i] == written) cached_cold_count_ = 0;
            }
            m_accum_count_ = 0;
            m_cursor_ = (m_cursor_ + 1) % cfg_.tier_m_slots;
        }
    }

    void demote_to_tier_l(size_t m_idx) noexcept {
        const size_t l_idx = tier_l_base() + l_cursor_;
        if (l_accum_count_ == 0) {
            slots_[l_idx] = slots_[m_idx];
            slots_[l_idx].has_interp_slope = false;
            std::memcpy(k_ptr(l_idx), k_ptr(m_idx), cfg_.head_dim * sizeof(float));
            std::memcpy(v_ptr(l_idx), v_ptr(m_idx), cfg_.head_dim * sizeof(float));
        } else {
            merge_into(l_idx, m_idx);
        }
        if (++l_accum_count_ >= 4) { // 4 * 4 = 16x coarsening
            l_accum_count_ = 0;
            l_cursor_ = (l_cursor_ + 1) % cfg_.tier_l_slots;
            if (l_cursor_ == 0) tier_l_wraps_++;
        }
    }

    void admit_anchor(int64_t pos, uint64_t key_id, float salience, const float* k0, const float* v) noexcept {
        const uint8_t freq = sketch_.increment_and_estimate(key_id);
        const size_t d_base = tier_d_base();
        size_t empty_idx = total_slots();
        size_t victim_idx = total_slots();
        float victim_score = std::numeric_limits<float>::max();

        for (size_t i = 0; i < cfg_.tier_d_slots; ++i) {
            auto& s = slots_[d_base + i];
            if (s.mass > 0 && !s.revoked && s.key_id == key_id) {
                write_slot(d_base + i, pos, key_id, 1, s.version + 1, salience, k0, v);
                return;
            }
            if ((s.mass == 0 || s.revoked) && empty_idx == total_slots()) {
                empty_idx = d_base + i;
            } else if (s.mass > 0) {
                const float sc = s.salience + 0.1f * static_cast<float>(sketch_.estimate(s.key_id));
                if (sc < victim_score) {
                    victim_score = sc;
                    victim_idx = d_base + i;
                }
            }
        }
        if (empty_idx < total_slots()) {
            write_slot(empty_idx, pos, key_id, 1, 1, salience, k0, v);
        } else if (victim_idx < total_slots()) {
            const float cand_score = salience + 0.1f * static_cast<float>(freq);
            if (cand_score >= victim_score) {
                write_slot(victim_idx, pos, key_id, 1, 1, salience, k0, v);
            }
        }
    }

    HierarchicalConfig cfg_{};
    std::vector<KvSlot> slots_;
    std::vector<float> k_buf_;
    std::vector<float> v_buf_;
    std::vector<float> dk_buf_;
    std::vector<float> dv_buf_;
    std::vector<float> tmp_k0_;
    std::vector<float> tmp_klo_;
    std::vector<float> tmp_khi_;
    mutable std::vector<float> tmp_q0_;
    mutable std::vector<float> tmp_cold_v_;
    mutable std::vector<float> tmp_logits_;
    mutable std::vector<float> tmp_m4_;
    mutable std::vector<size_t> cached_cold_indices_;
    TinyLfuSketch sketch_{};
    SalienceNeedleVault needle_vault_;
    SBox8ColdRing cold_ring_;
    uint64_t tokens_ingested_ = 0;
    int64_t epoch_offset_ = 0;
    size_t win_cursor_ = 0;
    size_t m_cursor_ = 0;
    size_t l_cursor_ = 0;
    uint32_t m_accum_count_ = 0;
    uint32_t l_accum_count_ = 0;
    uint64_t tier_l_wraps_ = 0;
    mutable uint64_t attend_step_ = 0;
    mutable size_t cached_cold_count_ = 0;
    mutable uint32_t last_pruned_sboxes_ = 0;
};

// Julietta 3-gram + Cayley-RoPE O(1) Speculative Context Bridge
// Keeps Julietta's 3-token tail window synchronized with HierarchicalO1Kv epoch rebases.
struct JuliettaO1Bridge {
    std::array<int32_t, 3> tail{-1, -1, -1};
    uint64_t accepted_drafts = 0;
    uint64_t rejected_drafts = 0;
    int64_t last_rebase_epoch = 0;

    void push_token(int32_t tok) noexcept {
        tail[0] = tail[1];
        tail[1] = tail[2];
        tail[2] = tok;
    }

    // Orthogonal Cayley transform rotation step: R(theta) = (I - A)(I + A)^{-1} for 2x2 pair
    // Exact unit-norm preservation across unbounded rebase steps.
    static void cayley_rotate_pair(float& x0, float& x1, double t) noexcept {
        const double denom = 1.0 + t * t;
        const double c = (1.0 - t * t) / denom;
        const double s = (2.0 * t) / denom;
        const double nx0 = x0 * c - x1 * s;
        const double nx1 = x0 * s + x1 * c;
        x0 = static_cast<float>(nx0);
        x1 = static_cast<float>(nx1);
    }

    void sync_rebase(HierarchicalO1Kv& kv, int64_t delta) noexcept {
        kv.rebase_epoch(delta);
        last_rebase_epoch = kv.epoch_offset();
    }
};

}  // namespace hakua::o1kv
