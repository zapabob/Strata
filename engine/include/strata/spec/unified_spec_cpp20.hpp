// SPDX-License-Identifier: MIT
// include/strata/spec/unified_spec_cpp20.hpp - C++20 unified speculative control & cross-tokenizer bridge.
//
// Wraps the GPUCC-compiled C99 core ABI (unified_spec_core.h) with C++20 concepts, std::span,
// cross-tokenizer prefix retokenization + boundary alignment, and safe fallback/rebuild orchestration.
#pragma once

#include "strata/spec/unified_spec_core.h"

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace strata::spec {

template <class T>
concept TokenizerCodec = requires(const T& codec,
                                  std::span<const int32_t> ids,
                                  std::string& utf8_out,
                                  std::string_view text,
                                  std::vector<int32_t>& ids_out) {
    { codec.decode(ids, utf8_out) } -> std::convertible_to<bool>;
    { codec.encode(text, ids_out) } -> std::convertible_to<bool>;
};

template <class B>
concept DraftBackend = requires(B& backend,
                                int64_t anchor_pos,
                                int32_t anchor_token,
                                int max_k,
                                strata_spec_proposal_t& proposal,
                                std::span<const int32_t> verified,
                                int accepted,
                                std::span<const int32_t> committed) {
    { backend.propose(anchor_pos, anchor_token, max_k, proposal) } -> std::same_as<strata_spec_status_t>;
    { backend.commit(anchor_pos, verified, accepted) } -> std::same_as<strata_spec_status_t>;
    { backend.rollback_or_discard(anchor_pos) } -> std::same_as<strata_spec_status_t>;
    { backend.rebuild_from_committed(committed) } -> std::same_as<bool>;
};

template <class V>
concept TargetVerifier = requires(V& verifier,
                                  const strata_spec_verify_plan_t& plan,
                                  strata_spec_outcome_t& outcome) {
    { verifier.verify(plan, outcome) } -> std::same_as<bool>;
};

enum class BoundaryResult : uint8_t {
    aligned_ok = 0,
    mismatch_fallback = 1,
    codec_error = 2
};

/// Trims an incomplete trailing UTF-8 multibyte sequence so retokenization never sees invalid bytes.
inline std::size_t utf8_complete_prefix_len(std::string_view s) noexcept {
    if (s.empty()) return 0;
    const std::size_t n = s.size();
    std::size_t tail = 0;
    while (tail < n && tail < 4) {
        const unsigned char c = static_cast<unsigned char>(s[n - 1 - tail]);
        if ((c & 0x80u) == 0u) {
            return n; // ASCII byte closes any sequence
        }
        if ((c & 0xC0u) == 0xC0u) {
            // Leading byte at index (n - 1 - tail)
            std::size_t expected = 0;
            if ((c & 0xE0u) == 0xC0u) expected = 2;
            else if ((c & 0xF0u) == 0xE0u) expected = 3;
            else if ((c & 0xF8u) == 0xF0u) expected = 4;
            else return n - 1 - tail; // invalid lead byte
            const std::size_t have = tail + 1;
            return (have == expected) ? n : (n - 1 - tail);
        }
        ++tail;
    }
    return n - tail;
}

class CrossTokenizerBridge {
public:
    static constexpr std::size_t kDefaultPrefixWindow = 16;

    /// Retokenizes draft candidates together with the committed target prefix and verifies exact boundary alignment.
    /// Always strips draft probability distributions (enforces NONE_POINT_MASS) because probability mass cannot be
    /// safely transported across non-bijective tokenizations.
    template <TokenizerCodec TargetCodec, TokenizerCodec DraftCodec>
    static BoundaryResult translate_and_align(
        std::span<const int32_t> committed_target_tokens,
        std::span<const int32_t> draft_candidate_tokens,
        const TargetCodec& target_codec,
        const DraftCodec& draft_codec,
        int max_k,
        strata_spec_proposal_t& io_proposal,
        strata_spec_telemetry_t* telemetry = nullptr,
        std::size_t prefix_window = kDefaultPrefixWindow) {
        if (telemetry != nullptr) {
            telemetry->retok_attempts += 1;
        }
        io_proposal.tokenizer_compatible = 0;
        io_proposal.dist_kind = STRATA_SPEC_DIST_NONE_POINT_MASS;
        io_proposal.q_rows_dev = nullptr;
        io_proposal.n_q_rows = 0;
        io_proposal.count = 0;

        if (draft_candidate_tokens.empty() || max_k <= 0) {
            strata_spec_sanitize_proposal(&io_proposal);
            return BoundaryResult::aligned_ok;
        }

        const std::size_t prefix_len = std::min(committed_target_tokens.size(), prefix_window);
        const auto target_prefix = committed_target_tokens.subspan(
            committed_target_tokens.size() - prefix_len, prefix_len);

        std::string prefix_utf8;
        if (!target_codec.decode(target_prefix, prefix_utf8)) {
            if (telemetry != nullptr) telemetry->retok_boundary_misses += 1;
            strata_spec_sanitize_proposal(&io_proposal);
            return BoundaryResult::codec_error;
        }

        std::string draft_suffix_utf8;
        if (!draft_codec.decode(draft_candidate_tokens, draft_suffix_utf8)) {
            if (telemetry != nullptr) telemetry->retok_boundary_misses += 1;
            strata_spec_sanitize_proposal(&io_proposal);
            return BoundaryResult::codec_error;
        }

        const std::size_t complete_len = utf8_complete_prefix_len(draft_suffix_utf8);
        if (complete_len == 0) {
            if (telemetry != nullptr) telemetry->retok_boundary_misses += 1;
            strata_spec_sanitize_proposal(&io_proposal);
            return BoundaryResult::mismatch_fallback;
        }

        std::string combined;
        combined.reserve(prefix_utf8.size() + complete_len);
        combined.append(prefix_utf8);
        combined.append(draft_suffix_utf8.data(), complete_len);

        std::vector<int32_t> retokenized;
        if (!target_codec.encode(combined, retokenized)) {
            if (telemetry != nullptr) telemetry->retok_boundary_misses += 1;
            strata_spec_sanitize_proposal(&io_proposal);
            return BoundaryResult::codec_error;
        }

        // Strict boundary check: committed target prefix tokens must match verbatim.
        if (retokenized.size() <= prefix_len ||
            !std::equal(target_prefix.begin(), target_prefix.end(), retokenized.begin())) {
            if (telemetry != nullptr) telemetry->retok_boundary_misses += 1;
            strata_spec_sanitize_proposal(&io_proposal);
            return BoundaryResult::mismatch_fallback;
        }

        const int cap = std::min<int>({
            max_k,
            STRATA_SPEC_MAX_CANDIDATES,
            static_cast<int>(retokenized.size() - prefix_len)
        });
        for (int i = 0; i < cap; ++i) {
            io_proposal.tokens[i] = retokenized[prefix_len + static_cast<std::size_t>(i)];
            io_proposal.confidences[i] = -1.0f;
        }
        io_proposal.count = cap;
        strata_spec_sanitize_proposal(&io_proposal);
        return BoundaryResult::aligned_ok;
    }
};

struct CoordinatorConfig {
    int max_window_t = 8;
    int max_consecutive_fallbacks = 8;
    bool allow_prob_q = false;
    bool cross_tokenizer = false;
};

template <DraftBackend Backend, TargetVerifier Verifier>
class UnifiedSpecCoordinator {
public:
    UnifiedSpecCoordinator(Backend& backend, Verifier& verifier, CoordinatorConfig cfg = {}) noexcept
        : backend_(backend), verifier_(verifier), cfg_(cfg) {
        strata_spec_runner_init(&runner_, cfg_.max_consecutive_fallbacks);
    }

    const strata_spec_runner_t& core() const noexcept { return runner_; }
    const strata_spec_telemetry_t& telemetry() const noexcept { return runner_.telemetry; }
    strata_spec_state_t state() const noexcept { return runner_.state; }

    /// Runs one decode round (propose -> optional cross-tokenizer bridge -> verify -> commit/rollback/rebuild).
    template <class TargetCodec = void, class DraftCodec = void>
    strata_spec_status_t step(
        int64_t anchor_pos,
        int32_t anchor_token,
        std::vector<int32_t>& committed_history,
        strata_spec_outcome_t& out_outcome,
        const TargetCodec* target_codec = nullptr,
        const DraftCodec* draft_codec = nullptr) {
        strata_spec_proposal_t proposal{};
        strata_spec_proposal_init(&proposal, STRATA_SPEC_BACKEND_MTP, anchor_pos, anchor_token);

        if (runner_.state == STRATA_SPEC_STATE_FATAL) {
            out_outcome.status = STRATA_SPEC_STATUS_FATAL_ABORT;
            return STRATA_SPEC_STATUS_FATAL_ABORT;
        }

        if (runner_.state == STRATA_SPEC_STATE_ACTIVE) {
            const int max_k = std::max(0, cfg_.max_window_t - 1);
            const strata_spec_status_t pst = backend_.propose(anchor_pos, anchor_token, max_k, proposal);
            if (pst != STRATA_SPEC_STATUS_OK) {
                (void)backend_.rollback_or_discard(anchor_pos);
                const strata_spec_state_t next_st = strata_spec_handle_propose_status(&runner_, pst);
                if (next_st == STRATA_SPEC_STATE_FATAL) {
                    out_outcome.status = STRATA_SPEC_STATUS_FATAL_ABORT;
                    return STRATA_SPEC_STATUS_FATAL_ABORT;
                }
                if (next_st == STRATA_SPEC_STATE_REBUILDING) {
                    const bool ok = backend_.rebuild_from_committed(committed_history);
                    (void)strata_spec_record_rebuild_result(&runner_, ok ? 1 : 0);
                }
                proposal.count = 0;
            } else if constexpr (!std::is_void_v<TargetCodec> && !std::is_void_v<DraftCodec>) {
                if (cfg_.cross_tokenizer && target_codec != nullptr && draft_codec != nullptr) {
                    std::vector<int32_t> raw_draft(
                        proposal.tokens, proposal.tokens + std::max(0, proposal.count));
                    const BoundaryResult br = CrossTokenizerBridge::translate_and_align(
                        committed_history,
                        raw_draft,
                        *target_codec,
                        *draft_codec,
                        max_k,
                        proposal,
                        &runner_.telemetry);
                    if (br != BoundaryResult::aligned_ok) {
                        (void)backend_.rollback_or_discard(anchor_pos);
                        (void)strata_spec_handle_propose_status(
                            &runner_, STRATA_SPEC_STATUS_SAFE_FALLBACK);
                        proposal.count = 0;
                    }
                }
            }
        }

        strata_spec_sanitize_proposal(&proposal);

        strata_spec_verify_plan_t plan{};
        if (!strata_spec_build_verify_plan(
                &runner_, &proposal, cfg_.max_window_t, cfg_.allow_prob_q ? 1 : 0, &plan)) {
            out_outcome.status = STRATA_SPEC_STATUS_FATAL_ABORT;
            return STRATA_SPEC_STATUS_FATAL_ABORT;
        }

        if (!verifier_.verify(plan, out_outcome)) {
            (void)backend_.rollback_or_discard(anchor_pos);
            (void)strata_spec_record_round(&runner_, &plan, &out_outcome);
            return out_outcome.status;
        }

        const strata_spec_state_t post_state = strata_spec_record_round(&runner_, &plan, &out_outcome);
        if (post_state == STRATA_SPEC_STATE_FATAL) {
            return STRATA_SPEC_STATUS_FATAL_ABORT;
        }

        if (out_outcome.status == STRATA_SPEC_STATUS_OK && out_outcome.emitted > 0) {
            const std::span<const int32_t> emitted_span(
                out_outcome.verified_tokens, static_cast<std::size_t>(out_outcome.emitted));
            committed_history.insert(committed_history.end(), emitted_span.begin(), emitted_span.end());
            const strata_spec_status_t cst = backend_.commit(anchor_pos, emitted_span, out_outcome.accepted);
            if (cst == STRATA_SPEC_STATUS_REBUILD_REQUIRED) {
                const bool ok = backend_.rebuild_from_committed(committed_history);
                (void)strata_spec_record_rebuild_result(&runner_, ok ? 1 : 0);
            } else if (cst == STRATA_SPEC_STATUS_FATAL_ABORT) {
                (void)strata_spec_handle_propose_status(&runner_, cst);
                return cst;
            }
        }
        return out_outcome.status;
    }

private:
    Backend& backend_;
    Verifier& verifier_;
    CoordinatorConfig cfg_;
    strata_spec_runner_t runner_{};
};

} // namespace strata::spec
