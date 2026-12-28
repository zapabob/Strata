// CPU-only regression for the same ownership and phase contract as the CUDA harness.
#include "hakua_o1_kv.hpp"
#include <array>
#include <cstdio>
#include <cstdlib>

namespace {
using namespace hakua::o1kv;
using Vec = std::array<float, 32>;

void require(bool ok, const char* label) {
    if (!ok) {
        std::fprintf(stderr, "FAILED %s\n", label);
        std::exit(1);
    }
}

void expect(const Vec& result, double scalar) {
    for (float x : result) require(std::abs(x - scalar) < 2e-6, "attention coordinate");
}

void ownership(bool pin) {
    HierarchicalConfig cfg;
    cfg.head_dim = 32;
    cfg.sink_slots = 4;
    cfg.window_slots = 8;
    cfg.tier_m_slots = 2;
    cfg.tier_l_slots = 2;
    cfg.cold_tile_slots = 32;
    cfg.sparse_cold_budget = 16;
    cfg.refresh_interval = 1;
    HierarchicalO1Kv cache(cfg);
    const size_t bytes = cache.fixed_bytes();
    Vec zero{}, unit{}, result{};
    unit.fill(1.f);
    // The first 75 positions fit into the combined hot and cold budgets.
    // With refresh on every read all older tiles are visible while the budget permits.
    for (int i = 0; i < 75; ++i) {
        const bool marked = i == 4;
        cache.ingest(i, pin && marked ? 1 : 0, zero.data(), marked ? unit.data() : zero.data(),
                     pin && marked ? 1.f : 0.f);
        if (i < 12) continue;
        cache.attend(zero.data(), i + 1, result.data(), true);
        expect(result, 1. / (i + 1));
    }
    require(cache.fixed_bytes() == bytes, "fixed size");
}

void epoch_ingest() {
    HierarchicalConfig cfg;
    cfg.head_dim = 32;
    cfg.sink_slots = 0;
    cfg.window_slots = 1;
    HierarchicalO1Kv cache(cfg);
    Vec axis{}, zero{}, unit{}, result{}, q{}, k{};
    unit.fill(1.f);
    axis[0] = 1.f;
    for (int i = 0; i < 4; ++i) {
        cache.rebase_epoch(29 * i);
        apply_cody_waite_rope(axis.data(), k.data(), 32, i - cache.epoch_offset(), cfg.rope_theta, +1);
        cache.ingest(i, 0, k.data(), i == 1 ? unit.data() : zero.data());
    }
    apply_cody_waite_rope(axis.data(), q.data(), 32, 4 - cache.epoch_offset(), cfg.rope_theta, +1);
    auto weight = [](int i) { return std::exp(std::cos(4. - i) / std::sqrt(32.)); };
    cache.attend(q.data(), 4, result.data());
    expect(result, weight(1) / (weight(0) + weight(1) + weight(2) + weight(3)));
    cache.tombstone_range(0, 1);
    cache.attend(q.data(), 4, result.data());
    expect(result, weight(1) / (weight(1) + weight(2) + weight(3)));
}

void collisions() {
    SalienceNeedleVault vault(4, 32);
    Vec zero{};
    for (int i = 1; i <= 4; ++i) require(vault.admit_o1(i, i, 1.f, zero.data(), zero.data()), "fill");
    require(!vault.admit_o1(5, 5, .8f, zero.data(), zero.data()), "rejected admission");
    require(vault.revoke_o1(1), "revoke");
    require(vault.admit_o1(6, 2, 1.f, zero.data(), zero.data()), "replace after hole");
    int copies = 0;
    for (const auto& e : vault.entries()) if (e.valid && e.hash == 2) ++copies;
    require(copies == 1 && vault.recall_o1(2)->pos == 6, "unique replacement");
}
} // namespace

int main() {
    ownership(false);
    ownership(true);
    epoch_ingest();
    collisions();
    std::puts("PASS 126 hot/cold prefixes, mixed epochs, pending deletion and vault collisions");
}
