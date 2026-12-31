// SPDX-License-Identifier: MIT
// src/spec/unified_spec_test.cpp - C++20 verification suite linked against GPUCC-compiled C99 core.
#include "strata/spec/unified_spec_cpp20.hpp"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace {

int g_failures = 0;

void expect_true(bool cond, const char* msg) {
    if (!cond) {
        std::fprintf(stderr, "[FAIL] %s\n", msg);
        ++g_failures;
    }
}

// Simple deterministic greedy-table tokenizer for cross-tokenizer unit tests.
class TableTokenizer {
public:
    explicit TableTokenizer(std::vector<std::string> vocab) : id_to_str_(std::move(vocab)) {
        for (std::size_t i = 0; i < id_to_str_.size(); ++i) {
            str_to_id_[id_to_str_[i]] = static_cast<int32_t>(i);
        }
    }

    bool decode(std::span<const int32_t> ids, std::string& out) const {
        out.clear();
        for (int32_t id : ids) {
            if (id < 0 || static_cast<std::size_t>(id) >= id_to_str_.size()) {
                return false;
            }
            out.append(id_to_str_[static_cast<std::size_t>(id)]);
        }
        return true;
    }

    bool encode(std::string_view text, std::vector<int32_t>& out) const {
        out.clear();
        std::size_t pos = 0;
        while (pos < text.size()) {
            std::size_t best_len = 0;
            int32_t best_id = -1;
            for (const auto& [piece, id] : str_to_id_) {
                if (piece.size() > best_len &&
                    pos + piece.size() <= text.size() &&
                    text.substr(pos, piece.size()) == piece) {
                    best_len = piece.size();
                    best_id = id;
                }
            }
            if (best_id < 0) return false;
            out.push_back(best_id);
            pos += best_len;
        }
        return true;
    }

private:
    std::vector<std::string> id_to_str_;
    std::map<std::string, int32_t> str_to_id_;
};

// Mock target verifier that reproduces a fixed ground-truth sequence.
struct SequenceVerifier {
    std::vector<int32_t> truth;
    std::size_t cursor = 0;
    bool last_saw_prob_q = false;

    bool verify(const strata_spec_verify_plan_t& plan, strata_spec_outcome_t& outcome) {
        last_saw_prob_q = (plan.use_prob_q != 0);
        std::vector<int32_t> target_row;
        target_row.reserve(static_cast<std::size_t>(plan.window_t));
        for (int i = 0; i < plan.window_t; ++i) {
            const std::size_t idx = cursor + static_cast<std::size_t>(i);
            target_row.push_back(idx < truth.size() ? truth[idx] : 0);
        }
        if (!strata_spec_evaluate_exact_match(&plan, target_row.data(), plan.window_t, &outcome)) {
            return false;
        }
        cursor += static_cast<std::size_t>(outcome.emitted);
        return true;
    }
};

struct MockDraftBackend {
    strata_spec_backend_t kind = STRATA_SPEC_BACKEND_MTP;
    std::vector<std::vector<int32_t>> scripted_drafts;
    std::vector<strata_spec_status_t> scripted_statuses;
    std::size_t call_idx = 0;
    bool allow_rebuild = true;
    int rebuild_calls = 0;
    int rollback_calls = 0;
    int32_t dummy_q_slot = 1;
    bool attach_q = false;

    strata_spec_status_t propose(
        int64_t anchor_pos, int32_t anchor_token, int max_k, strata_spec_proposal_t& proposal) {
        strata_spec_proposal_init(&proposal, kind, anchor_pos, anchor_token);
        const std::size_t idx = call_idx++;
        if (idx < scripted_statuses.size() && scripted_statuses[idx] != STRATA_SPEC_STATUS_OK) {
            return scripted_statuses[idx];
        }
        if (idx < scripted_drafts.size()) {
            const auto& d = scripted_drafts[idx];
            const int n = std::min<int>(max_k, static_cast<int>(d.size()));
            for (int i = 0; i < n; ++i) {
                proposal.tokens[i] = d[static_cast<std::size_t>(i)];
                proposal.confidences[i] = 0.9f;
            }
            proposal.count = n;
            if (attach_q && n > 0) {
                proposal.dist_kind = STRATA_SPEC_DIST_SPARSE_Q_EXACT;
                proposal.q_rows_dev = &dummy_q_slot;
                proposal.n_q_rows = n;
            }
        }
        return STRATA_SPEC_STATUS_OK;
    }

    strata_spec_status_t commit(int64_t, std::span<const int32_t>, int) {
        return STRATA_SPEC_STATUS_OK;
    }

    strata_spec_status_t rollback_or_discard(int64_t) {
        ++rollback_calls;
        return STRATA_SPEC_STATUS_OK;
    }

    bool rebuild_from_committed(std::span<const int32_t>) {
        ++rebuild_calls;
        return allow_rebuild;
    }
};

void test_greedy_exact_match_and_depth_telemetry() {
    const std::vector<int32_t> truth = {10, 11, 12, 13, 14, 15, 16, 17};
    SequenceVerifier ver{truth, 0, false};
    MockDraftBackend backend{};
    backend.kind = STRATA_SPEC_BACKEND_DFLY21;
    // Round 0: 3 drafts, first 2 match (10, 11), 3rd mismatches (99 != 12) -> emits 10, 11, 12
    // Round 1: 4 drafts, all 4 match (13, 14, 15, 16) + bonus 17 -> emits 13..17
    backend.scripted_drafts = {{10, 11, 99}, {13, 14, 15, 16}};

    strata::spec::UnifiedSpecCoordinator coord(backend, ver, {.max_window_t = 8});
    std::vector<int32_t> history = {1}; // anchor
    int64_t pos = 0;

    while (history.size() - 1 < truth.size()) {
        strata_spec_outcome_t out{};
        const auto st = coord.step(pos, history.back(), history, out);
        expect_true(st == STRATA_SPEC_STATUS_OK, "greedy round status ok");
        pos += out.emitted;
    }

    std::vector<int32_t> emitted(history.begin() + 1, history.end());
    expect_true(emitted == truth, "greedy tokens match no-spec baseline 100%");
    expect_true(coord.telemetry().offered_by_depth[0] == 2, "depth 0 offered == 2");
    expect_true(coord.telemetry().accepted_by_depth[0] == 2, "depth 0 accepted == 2");
    expect_true(coord.telemetry().offered_by_depth[2] == 2, "depth 2 offered == 2");
    expect_true(coord.telemetry().accepted_by_depth[2] == 1, "depth 2 accepted == 1");
    expect_true(coord.telemetry().accepted_by_depth[3] == 1, "depth 3 accepted == 1");
}

void test_cross_tokenizer_alignment_and_q_stripping() {
    // Target vocab: 0="hello", 1=" ", 2="world", 3="!", 4="wo", 5="rld", 6="hello world"
    // Notice: if target prefix is [0="hello", 1=" "] and draft outputs "world!",
    // combined "hello world!" re-encodes as [6="hello world", 3="!"] -> boundary mismatch!
    TableTokenizer target_tok({"hello", " ", "world", "!", "wo", "rld", "hello world"});
    TableTokenizer draft_tok({"wor", "ld", "!", "ok"});

    // Case A: clean boundary ("!" followed by "world!") -> target prefix [3="!"], draft [0="wor",1="ld",2="!"]
    {
        strata_spec_proposal_t p{};
        strata_spec_proposal_init(&p, STRATA_SPEC_BACKEND_MTP, 1, 3);
        int32_t fake_q = 7;
        p.dist_kind = STRATA_SPEC_DIST_SPARSE_Q_EXACT;
        p.q_rows_dev = &fake_q;
        p.n_q_rows = 2;

        const std::vector<int32_t> committed = {3};
        const std::vector<int32_t> draft_ids = {0, 1, 2};
        strata_spec_telemetry_t tel{};
        const auto res = strata::spec::CrossTokenizerBridge::translate_and_align(
            committed, draft_ids, target_tok, draft_tok, 4, p, &tel);

        expect_true(res == strata::spec::BoundaryResult::aligned_ok, "cross-tok clean boundary ok");
        expect_true(p.count == 2 && p.tokens[0] == 2 && p.tokens[1] == 3,
                    "cross-tok retokenized to target [world, !]");
        expect_true(p.tokenizer_compatible == 0, "cross-tok marks tokenizer_compatible=0");
        expect_true(p.dist_kind == STRATA_SPEC_DIST_NONE_POINT_MASS && p.q_rows_dev == nullptr && p.n_q_rows == 0,
                    "cross-tok strips draft q distribution unconditionally");
    }

    // Case B: merge-crossing boundary ("hello" + " " merged into "hello world") -> safe fallback!
    {
        strata_spec_proposal_t p{};
        strata_spec_proposal_init(&p, STRATA_SPEC_BACKEND_DFLASH2, 2, 1);
        const std::vector<int32_t> committed = {0, 1};
        const std::vector<int32_t> draft_ids = {0, 1, 2};
        strata_spec_telemetry_t tel{};
        const auto res = strata::spec::CrossTokenizerBridge::translate_and_align(
            committed, draft_ids, target_tok, draft_tok, 4, p, &tel);

        expect_true(res == strata::spec::BoundaryResult::mismatch_fallback,
                    "cross-tok detects merge-crossing boundary mismatch");
        expect_true(p.count == 0 && tel.retok_boundary_misses == 1,
                    "cross-tok mismatch drops candidates and records miss");
    }

    // Case C: UTF-8 incomplete trailing multibyte trimmed safely
    {
        const std::string valid_jp = "\xE6\x97\xA5\xE6\x9C\xAC"; // "日本"
        std::string broken_jp = valid_jp;
        broken_jp.push_back(static_cast<char>(0xE8)); // incomplete 3-byte char start
        expect_true(strata::spec::utf8_complete_prefix_len(broken_jp) == valid_jp.size(),
                    "utf8_complete_prefix_len trims incomplete trailing multibyte");
    }
}

void test_fallback_and_rebuild_state_machine() {
    const std::vector<int32_t> truth = {20, 21, 22, 23, 24};
    SequenceVerifier ver{truth, 0, false};
    MockDraftBackend backend{};
    backend.scripted_statuses = {
        STRATA_SPEC_STATUS_SAFE_FALLBACK,    // Round 0: 1-step plain fallback -> emits 20
        STRATA_SPEC_STATUS_REBUILD_REQUIRED, // Round 1: rebuild succeeds -> emits 21
        STRATA_SPEC_STATUS_OK,               // Round 2: active spec resumes -> matches 22, 23 + bonus 24
    };
    backend.scripted_drafts = {{}, {}, {22, 23}};
    backend.allow_rebuild = true;

    strata::spec::UnifiedSpecCoordinator coord(backend, ver, {.max_window_t = 4});
    std::vector<int32_t> history = {9};
    int64_t pos = 0;

    while (history.size() - 1 < truth.size()) {
        strata_spec_outcome_t out{};
        const auto st = coord.step(pos, history.back(), history, out);
        expect_true(st == STRATA_SPEC_STATUS_OK, "fallback/rebuild round completes ok");
        pos += out.emitted;
    }

    std::vector<int32_t> emitted(history.begin() + 1, history.end());
    expect_true(emitted == truth, "fallback + rebuild preserves exact greedy output");
    expect_true(backend.rebuild_calls == 1, "rebuild_from_committed invoked once");
    expect_true(coord.telemetry().rebuild_successes == 1, "telemetry recorded rebuild success");
    expect_true(coord.state() == STRATA_SPEC_STATE_ACTIVE, "state recovered to ACTIVE");
}

void test_failed_rebuild_degrades_to_plain_only() {
    const std::vector<int32_t> truth = {30, 31, 32};
    SequenceVerifier ver{truth, 0, false};
    MockDraftBackend backend{};
    backend.scripted_statuses = {STRATA_SPEC_STATUS_REBUILD_REQUIRED};
    backend.allow_rebuild = false;

    strata::spec::UnifiedSpecCoordinator coord(backend, ver, {.max_window_t = 4});
    std::vector<int32_t> history = {5};
    int64_t pos = 0;

    while (history.size() - 1 < truth.size()) {
        strata_spec_outcome_t out{};
        const auto st = coord.step(pos, history.back(), history, out);
        expect_true(st == STRATA_SPEC_STATUS_OK, "degraded plain round completes ok");
        pos += out.emitted;
    }

    std::vector<int32_t> emitted(history.begin() + 1, history.end());
    expect_true(emitted == truth, "degraded plain mode preserves exact greedy output");
    expect_true(coord.state() == STRATA_SPEC_STATE_PLAIN_ONLY_DEGRADED,
                "failed rebuild degrades cleanly to PLAIN_ONLY_DEGRADED");
    expect_true(coord.telemetry().spec_rounds == 0, "no spec rounds run after degradation");
}

} // namespace

int main() {
    test_greedy_exact_match_and_depth_telemetry();
    test_cross_tokenizer_alignment_and_q_stripping();
    test_fallback_and_rebuild_state_machine();
    test_failed_rebuild_degrades_to_plain_only();

    if (g_failures == 0) {
        std::printf("[PASS] unified_spec_test: all checks passed (C99 GPUCC core + C++20 coordinator)\n");
        return 0;
    }
    std::fprintf(stderr, "[FAIL] unified_spec_test: %d failure(s)\n", g_failures);
    return 1;
}
