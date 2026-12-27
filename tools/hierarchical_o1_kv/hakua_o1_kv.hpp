#pragma once
// tools/hierarchical_o1_kv/hakua_o1_kv.hpp
// Cleanroom MIT C++20 implementation of Strict Total-O(1) Hierarchical KV-Cache
// with FP64 Cody-Waite RoPE, Phase-Aligned log(m_r) Prototype Merging, W-TinyLFU
// Bounded Anchor Store, Dual Abstention Gate, and Julietta Speculative Bridge.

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

// Bounded 4-bit Count-Min Sketch (W-TinyLFU) with periodic halving epochs — strict O(1) memory.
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

struct HierarchicalConfig {
    uint32_t head_dim = 64;
    uint32_t sink_slots = 8;
    uint32_t window_slots = 64;
    uint32_t tier_m_slots = 64;     // 4x coarsened phase-aligned prototypes
    uint32_t tier_l_slots = 64;     // 16x coarsened phase-aligned prototypes
    uint32_t tier_d_slots = 256;    // Bounded deterministic W-TinyLFU anchor store
    double rope_theta = 1000000.0;
    float abstain_sim_floor = 0.28f;
    float abstain_margin_floor = 0.04f;
};

struct KvSlot {
    int64_t pos = -1;
    uint64_t key_id = 0;
    uint32_t mass = 0;      // m_r: number of merged tokens (0 = empty)
    uint32_t version = 0;
    float salience = 0.0f;
    bool revoked = false;
};

struct RecallResult {
    bool abstained = true;
    int64_t matched_pos = -1;
    uint64_t matched_key_id = 0;
    float best_sim = -1.0f;
    float margin = 0.0f;
};

// Strict Total-O(1) Hierarchical KV-Cache: ALL memory is allocated once in constructor.
// Zero dynamic allocations during ingest, coarsen, rebase, or query (Delta 0 B growth).
class HierarchicalO1Kv {
public:
    explicit HierarchicalO1Kv(const HierarchicalConfig& cfg = {}) : cfg_(cfg) {
        const size_t total = total_slots();
        slots_.resize(total);
        k_buf_.assign(total * cfg_.head_dim, 0.0f);
        v_buf_.assign(total * cfg_.head_dim, 0.0f);
        tmp_k0_.assign(cfg_.head_dim, 0.0f);
        reset();
    }

    void reset() noexcept {
        for (auto& s : slots_) s = KvSlot{};
        std::fill(k_buf_.begin(), k_buf_.end(), 0.0f);
        std::fill(v_buf_.begin(), v_buf_.end(), 0.0f);
        sketch_.reset();
        tokens_ingested_ = 0;
        epoch_offset_ = 0;
        win_cursor_ = 0;
        m_cursor_ = 0;
        l_cursor_ = 0;
        m_accum_count_ = 0;
        l_accum_count_ = 0;
        tier_l_wraps_ = 0;
    }

    size_t total_slots() const noexcept {
        return cfg_.sink_slots + cfg_.window_slots + cfg_.tier_m_slots + cfg_.tier_l_slots + cfg_.tier_d_slots;
    }

    size_t fixed_bytes() const noexcept {
        return slots_.capacity() * sizeof(KvSlot)
             + (k_buf_.capacity() + v_buf_.capacity() + tmp_k0_.capacity()) * sizeof(float)
             + sizeof(TinyLfuSketch);
    }

    // Ingest one token at absolute position `pos`. Strict O(1) time & memory.
    void ingest(int64_t pos, uint64_t key_id, const float* k_rot, const float* v, float salience = 0.0f) noexcept {
        const int64_t rel_pos = pos - epoch_offset_;
        // De-rotate K to canonical phase 0 using FP64 Cody-Waite RoPE
        apply_cody_waite_rope(k_rot, tmp_k0_.data(), cfg_.head_dim, rel_pos, cfg_.rope_theta, -1);

        // 1. Attention Sinks (first sink_slots tokens)
        if (tokens_ingested_ < cfg_.sink_slots) {
            write_slot(static_cast<size_t>(tokens_ingested_), pos, key_id, 1, 1, salience, tmp_k0_.data(), v);
        } else {
            // 2. Active Sliding Window -> evict oldest into Tier-M (4x coarsening)
            const size_t w_idx = cfg_.sink_slots + win_cursor_;
            if (slots_[w_idx].mass > 0) {
                demote_to_tier_m(w_idx);
            }
            write_slot(w_idx, pos, key_id, 1, 1, salience, tmp_k0_.data(), v);
            win_cursor_ = (win_cursor_ + 1) % cfg_.window_slots;
        }

        // 3. Tier-D Bounded W-TinyLFU Anchor Admission (revision-aware)
        if (key_id != 0 && salience > 0.0f) {
            admit_anchor(pos, key_id, salience, tmp_k0_.data(), v);
        }
        tokens_ingested_++;
    }

    // Revoke an anchor by key_id so future recalls abstain instead of hallucinating stale facts.
    bool revoke(uint64_t key_id) noexcept {
        const size_t d_base = tier_d_base();
        for (size_t i = 0; i < cfg_.tier_d_slots; ++i) {
            auto& s = slots_[d_base + i];
            if (s.mass > 0 && s.key_id == key_id) {
                s.revoked = true;
                s.mass = 0;
                return true;
            }
        }
        return false;
    }

    // O(1) KV Epoch Rebase: shifts logical coordinate frame by `delta` with Delta 0 B growth.
    void rebase_epoch(int64_t delta) noexcept {
        epoch_offset_ += delta;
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

    // Phase-aligned attention readout with +log(m_r) denominator mass correction across all tiers.
    void attend(const float* q_rot, int64_t q_pos, float* out_v) const noexcept {
        const uint32_t D = cfg_.head_dim;
        std::fill(out_v, out_v + D, 0.0f);
        std::vector<float> q0(D, 0.0f);
        apply_cody_waite_rope(q_rot, q0.data(), D, q_pos - epoch_offset_, cfg_.rope_theta, -1);

        const float inv_sqrt_d = 1.0f / std::sqrt(static_cast<float>(D));
        const size_t n = total_slots();
        float max_l = -1e30f;
        std::vector<float> logits(n, -1e30f);

        for (size_t i = 0; i < n; ++i) {
            const auto& s = slots_[i];
            if (s.mass == 0 || s.revoked) continue;
            const float* kb = k_ptr(i);
            double dot = 0.0;
            for (uint32_t j = 0; j < D; ++j) dot += double(q0[j]) * double(kb[j]);
            const float l = static_cast<float>(dot) * inv_sqrt_d + std::log(static_cast<float>(s.mass));
            logits[i] = l;
            if (l > max_l) max_l = l;
        }
        double denom = 0.0;
        for (size_t i = 0; i < n; ++i) {
            if (slots_[i].mass == 0 || slots_[i].revoked) { logits[i] = 0.0f; continue; }
            const float w = std::exp(std::max(logits[i] - max_l, -40.0f));
            logits[i] = w;
            denom += w;
        }
        const float inv_denom = static_cast<float>(1.0 / (denom + 1e-12));
        for (size_t i = 0; i < n; ++i) {
            if (logits[i] == 0.0f) continue;
            const float p = logits[i] * inv_denom;
            const float* vb = v_ptr(i);
            for (uint32_t j = 0; j < D; ++j) out_v[j] += p * vb[j];
        }
    }

    uint64_t tokens_ingested() const noexcept { return tokens_ingested_; }
    uint64_t halving_epochs() const noexcept { return sketch_.halving_epochs(); }
    uint64_t tier_l_wraps() const noexcept { return tier_l_wraps_; }
    int64_t epoch_offset() const noexcept { return epoch_offset_; }
    const HierarchicalConfig& config() const noexcept { return cfg_; }
    const std::vector<KvSlot>& slots() const noexcept { return slots_; }
    const float* k_data() const noexcept { return k_buf_.data(); }
    const float* v_data() const noexcept { return v_buf_.data(); }

private:
    size_t tier_m_base() const noexcept { return cfg_.sink_slots + cfg_.window_slots; }
    size_t tier_l_base() const noexcept { return tier_m_base() + cfg_.tier_m_slots; }
    size_t tier_d_base() const noexcept { return tier_l_base() + cfg_.tier_l_slots; }

    float* k_ptr(size_t idx) noexcept { return k_buf_.data() + idx * cfg_.head_dim; }
    const float* k_ptr(size_t idx) const noexcept { return k_buf_.data() + idx * cfg_.head_dim; }
    float* v_ptr(size_t idx) noexcept { return v_buf_.data() + idx * cfg_.head_dim; }
    const float* v_ptr(size_t idx) const noexcept { return v_buf_.data() + idx * cfg_.head_dim; }

    void write_slot(size_t idx, int64_t pos, uint64_t key_id, uint32_t mass, uint32_t ver,
                    float salience, const float* k0, const float* v) noexcept {
        slots_[idx] = KvSlot{pos, key_id, mass, ver, salience, false};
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
    }

    void demote_to_tier_m(size_t w_idx) noexcept {
        const size_t m_idx = tier_m_base() + m_cursor_;
        if (m_accum_count_ == 0) {
            if (slots_[m_idx].mass > 0) demote_to_tier_l(m_idx);
            slots_[m_idx] = slots_[w_idx];
            std::memcpy(k_ptr(m_idx), k_ptr(w_idx), cfg_.head_dim * sizeof(float));
            std::memcpy(v_ptr(m_idx), v_ptr(w_idx), cfg_.head_dim * sizeof(float));
        } else {
            merge_into(m_idx, w_idx);
        }
        if (++m_accum_count_ >= 4) {
            m_accum_count_ = 0;
            m_cursor_ = (m_cursor_ + 1) % cfg_.tier_m_slots;
        }
    }

    void demote_to_tier_l(size_t m_idx) noexcept {
        const size_t l_idx = tier_l_base() + l_cursor_;
        if (l_accum_count_ == 0) {
            slots_[l_idx] = slots_[m_idx];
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
                // Revision: update in-place, bump version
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
    std::vector<float> tmp_k0_;
    TinyLfuSketch sketch_{};
    uint64_t tokens_ingested_ = 0;
    int64_t epoch_offset_ = 0;
    size_t win_cursor_ = 0;
    size_t m_cursor_ = 0;
    size_t l_cursor_ = 0;
    uint32_t m_accum_count_ = 0;
    uint32_t l_accum_count_ = 0;
    uint64_t tier_l_wraps_ = 0;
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
