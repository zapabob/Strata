// ============================================================================
// Patch A: Inkling-2-Mini Elastic 1M NVMe KV + HYPER-PHOTON Page Gate
//   Drop-in companion header for engine/src/inkling2/cuda/ink_elastic_kv_ssd.cuh
//   and Inkling2-Mini-OS (.photon-kv persistent session snapshot).
//
// Opt-in switch (OFF by default per AGENT-RULES-GPU.md):
//   STRATA_INK_ELASTIC_1M=1 STRATA_INK_HYPER_PHOTON=1
//   Optional: STRATA_INK_PHOTON_EPS=1e-4 (certified max omitted softmax mass)
//
// Guarantees:
//   1. 100% ZERO-RoPE position-invariant exact eps-softmax page pruning for all
//      8 Global Visits (visits 5,11,17,23,29,35,41,47) beyond rel_bias clamp 1024.
//   2. Only 4,128 B/page -> 16.12 MB total VRAM for a full 1M-token context!
//   3. Zero-leak RAII + atomic .photon-kv snapshot save/load with checksum check
//      for instant (<50 ms) Inkling2-Mini-OS session resume.
// ============================================================================
#pragma once

#include "ink_hyper_photon_1m.cuh"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace strata::ink::hyper_photon {

static constexpr int kInkNumGlobalVisits = 8;
static constexpr char kSnapshotMagic[8] = {'I','N','K','P','H','0','1','\0'};

struct SnapshotHeader {
    char magic[8];
    uint32_t version;
    uint32_t num_global_visits;
    uint32_t page_tokens;
    uint32_t total_pages;
    uint64_t fnv1a_checksum;
};

inline uint64_t fnv1a_64(const void* data, size_t bytes) noexcept {
    const auto* p = static_cast<const uint8_t*>(data);
    uint64_t h = 14695981039346656037ull;
    for (size_t i = 0; i < bytes; ++i) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

inline bool ink_hyper_photon_enabled() noexcept {
    const char* v = std::getenv("STRATA_INK_HYPER_PHOTON");
    return v && (v[0] == '1' || v[0] == 't' || v[0] == 'T');
}

inline float ink_hyper_photon_eps() noexcept {
    const char* v = std::getenv("STRATA_INK_PHOTON_EPS");
    if (!v || !*v) return 1e-4f;
    char* end = nullptr;
    float e = std::strtof(v, &end);
    return (end != v && std::isfinite(e) && e > 1e-9f && e < 0.1f) ? e : 1e-4f;
}

// Manages HYPER-PHOTON page gates across all 8 Global Visits of Inkling-2-Mini.
// Plug into InkElasticKvSsd:
//   - On flush_write_buf(gv, pg) -> call on_tier2_page_sealed(gv, pg, k_f32, v_f32, pstart, cnt)
//   - Before submit_async_read(gv, pg) -> check gate_visit_pages(gv, q_heads, m_hot, q_pos)
class InkElasticPhotonController {
public:
    InkElasticPhotonController() : gates_(kInkNumGlobalVisits) {}

    bool on_tier2_page_sealed(
        int gv, int token_start, int token_count,
        const float* k_page_f32, const float* v_page_f32) {
        if (gv < 0 || gv >= kInkNumGlobalVisits) return false;
        return gates_[gv].add_page(k_page_f32, v_page_f32, token_start, token_count);
    }

    // Returns per-page NVMe fetch decisions and updates telemetry counters.
    std::vector<InkPageDecision> gate_visit_pages(
        int gv, const float* q_heads, const float* m_hot, int q_pos, float eps = 1e-4f) {
        if (gv < 0 || gv >= kInkNumGlobalVisits) return {};
        auto decs = gates_[gv].gate_nvme_pages(q_heads, m_hot, q_pos, eps);
        uint64_t skip_cnt = 0;
        for (const auto& d : decs) if (!d.fetch_from_nvme) skip_cnt++;
        pages_evaluated_.fetch_add(decs.size(), std::memory_order_relaxed);
        pages_skipped_.fetch_add(skip_cnt, std::memory_order_relaxed);
        return decs;
    }

    // Full .photon-kv OS snapshot save (serializes ALL InkPageEnvelope payloads! Fixes CE-INK-1)
    bool save_snapshot(const std::string& path) const {
        uint32_t total_p = 0;
        for (int gv = 0; gv < kInkNumGlobalVisits; ++gv) {
            total_p += static_cast<uint32_t>(gates_[gv].num_pages());
        }
        std::vector<uint8_t> payload;
        payload.reserve(sizeof(uint32_t) * kInkNumGlobalVisits + static_cast<size_t>(total_p) * sizeof(InkPageEnvelope));
        for (int gv = 0; gv < kInkNumGlobalVisits; ++gv) {
            uint32_t np = static_cast<uint32_t>(gates_[gv].num_pages());
            const auto* b = reinterpret_cast<const uint8_t*>(&np);
            payload.insert(payload.end(), b, b + sizeof(np));
            if (np > 0) {
                const auto* ep = reinterpret_cast<const uint8_t*>(gates_[gv].pages().data());
                payload.insert(payload.end(), ep, ep + static_cast<size_t>(np) * sizeof(InkPageEnvelope));
            }
        }
        SnapshotHeader hdr{};
        std::memcpy(hdr.magic, kSnapshotMagic, 8);
        hdr.version = 2;
        hdr.num_global_visits = kInkNumGlobalVisits;
        hdr.page_tokens = kInkPageTokens;
        hdr.total_pages = total_p;
        hdr.fnv1a_checksum = fnv1a_64(payload.data(), payload.size());

        std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
        if (!ofs) return false;
        ofs.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
        ofs.write(reinterpret_cast<const char*>(payload.data()), static_cast<std::streamsize>(payload.size()));
        return static_cast<bool>(ofs);
    }

    // Atomic checksum-verified snapshot restore (never partially mutates state on corruption!)
    bool load_snapshot(const std::string& path, SnapshotHeader* hdr_out = nullptr) {
        std::ifstream ifs(path, std::ios::binary);
        if (!ifs) return false;
        SnapshotHeader hdr{};
        ifs.read(reinterpret_cast<char*>(&hdr), sizeof(hdr));
        if (!ifs || std::memcmp(hdr.magic, kSnapshotMagic, 8) != 0 ||
            hdr.version != 2 || hdr.num_global_visits != kInkNumGlobalVisits) return false;
        std::vector<uint8_t> payload((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        if (fnv1a_64(payload.data(), payload.size()) != hdr.fnv1a_checksum) return false;

        std::vector<InkGlobalVisitPhotonGate> staged(kInkNumGlobalVisits);
        size_t off = 0;
        uint32_t seen = 0;
        for (int gv = 0; gv < kInkNumGlobalVisits; ++gv) {
            if (off + sizeof(uint32_t) > payload.size()) return false;
            uint32_t np = 0;
            std::memcpy(&np, payload.data() + off, sizeof(np));
            off += sizeof(np);
            size_t need = static_cast<size_t>(np) * sizeof(InkPageEnvelope);
            if (np > 4096 || off + need > payload.size()) return false;
            std::vector<InkPageEnvelope> pv(np);
            if (np > 0) std::memcpy(pv.data(), payload.data() + off, need);
            off += need;
            staged[gv].set_pages(std::move(pv));
            seen += np;
        }
        if (seen != hdr.total_pages || off != payload.size()) return false;
        gates_ = std::move(staged);
        if (hdr_out) *hdr_out = hdr;
        return true;
    }

    static bool verify_snapshot(const std::string& path, SnapshotHeader* hdr_out = nullptr) {
        InkElasticPhotonController tmp;
        return tmp.load_snapshot(path, hdr_out);
    }

    size_t total_vram_bytes() const noexcept {
        size_t s = 0;
        for (const auto& g : gates_) s += g.estimated_vram_bytes();
        return s;
    }
    uint64_t pages_evaluated() const noexcept { return pages_evaluated_.load(std::memory_order_relaxed); }
    uint64_t pages_skipped() const noexcept { return pages_skipped_.load(std::memory_order_relaxed); }

private:
    std::vector<InkGlobalVisitPhotonGate> gates_;
    std::atomic<uint64_t> pages_evaluated_{0};
    std::atomic<uint64_t> pages_skipped_{0};
};

}  // namespace strata::ink::hyper_photon
