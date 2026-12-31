// SPDX-License-Identifier: MIT
// include/strata/spec/core_spec_backends.hpp - C++20 method-specific compatibility & backend adapters
// for MTP, DFlash2, and DFly2 (2.0 / 2.1).
//
// Keeps weight/input-projection/cache management strictly separated per method while exposing a uniform
// proposal/commit/rollback/rebuild control contract for UnifiedSpecCoordinator and runtime loops.
#pragma once

#include "strata/spec/unified_spec_cpp20.hpp"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace strata::spec {

struct TargetModelGeometry {
    int64_t hidden_size = 0;
    int64_t vocab_size = 0;
    int num_layers = 0;
    int device_id = 0;
    bool has_hy4_sparse_indexer = false;
};

struct Dflash2WeightSpec {
    int64_t hidden_size = 0;
    int64_t vocab_size = 0;
    int n_taps = 0;
    int max_drafts = 7;
};

struct MtpWeightSpec {
    int64_t hidden_size = 0;
    int64_t vocab_size = 0;
    int device_id = 0;
    int head_dtype = 0;
    int max_drafts = 7;
    bool shares_draft_head_with_dflash2 = false;
};

struct DflyWeightSpec {
    uint32_t schema_version = 2; // 1 = DFly2.0 (kMaxK=5, hidden_correction), 2 = DFly2.1 (kMaxK=7, logit_correction)
    int64_t hidden_size = 0;
    int64_t vocab_size = 0;
    int tap_layers = 5;
    int max_drafts = 7;
    bool requires_sparse_selection = true;
};

/// Validates DFlash2 structural compatibility (mirrors dflash2.cpp:505/1000 rejection rules).
inline bool validate_dflash2_compatibility(
    const TargetModelGeometry& target, const Dflash2WeightSpec& df2, std::string& err) {
    if (df2.hidden_size != target.hidden_size || df2.vocab_size != target.vocab_size) {
        err = "dflash2: target and drafter hidden or vocabulary sizes differ";
        return false;
    }
    if (df2.n_taps <= 0 || df2.n_taps > target.num_layers) {
        err = "dflash2: invalid tap layer count for target model";
        return false;
    }
    return true;
}

/// Validates MTP structural compatibility and optional DFlash2 head-sharing rules (mirrors mtp.hpp:110).
inline bool validate_mtp_compatibility(
    const TargetModelGeometry& target, const MtpWeightSpec& mtp,
    int target_head_dtype, bool same_vocab_subset_file, std::string& err) {
    if (mtp.hidden_size != target.hidden_size || mtp.vocab_size != target.vocab_size) {
        err = "mtp: target and drafter hidden or vocabulary sizes differ";
        return false;
    }
    if (mtp.shares_draft_head_with_dflash2) {
        if (mtp.device_id != target.device_id || mtp.head_dtype != target_head_dtype || !same_vocab_subset_file) {
            err = "mtp: draft-head sharing with DFlash2 requires identical device, layout dtype, and vocab subset";
            return false;
        }
    }
    return true;
}

/// Validates DFly2.0 / DFly2.1 structural compatibility (mirrors dfly.hpp:2 & dfly21_schema.hpp:13).
inline bool validate_dfly_compatibility(
    const TargetModelGeometry& target, const DflyWeightSpec& dfly, std::string& err) {
    if (dfly.tap_layers != 5 || !target.has_hy4_sparse_indexer || !dfly.requires_sparse_selection) {
        err = "dfly: requires Hy4 5-layer hidden states and sparse selection metadata";
        return false;
    }
    if (dfly.hidden_size != target.hidden_size || dfly.vocab_size != target.vocab_size) {
        err = "dfly: target and drafter hidden or vocabulary sizes differ";
        return false;
    }
    if (dfly.schema_version == 1 && dfly.max_drafts > 5) {
        err = "dfly2.0: schema v1 supports at most 5 draft candidates";
        return false;
    }
    if (dfly.schema_version == 2 && dfly.max_drafts > 7) {
        err = "dfly2.1: schema v2 supports at most 7 draft candidates";
        return false;
    }
    if (dfly.schema_version != 1 && dfly.schema_version != 2) {
        err = "dfly: unsupported schema version";
        return false;
    }
    return true;
}

/// Callback-based C++20 DraftBackend adapter that wraps any method-specific runtime (MTP, DFlash2, DFly2.0/2.1)
/// without exposing GPU/CUDA headers to strata::spec.
class CallbackDraftBackend {
public:
    using ProposeFn = std::function<strata_spec_status_t(int64_t, int32_t, int, strata_spec_proposal_t&)>;
    using CommitFn = std::function<strata_spec_status_t(int64_t, std::span<const int32_t>, int)>;
    using RollbackFn = std::function<strata_spec_status_t(int64_t)>;
    using RebuildFn = std::function<bool(std::span<const int32_t>)>;

    CallbackDraftBackend(strata_spec_backend_t kind,
                         ProposeFn propose_fn,
                         CommitFn commit_fn,
                         RollbackFn rollback_fn,
                         RebuildFn rebuild_fn)
        : kind_(kind),
          propose_fn_(std::move(propose_fn)),
          commit_fn_(std::move(commit_fn)),
          rollback_fn_(std::move(rollback_fn)),
          rebuild_fn_(std::move(rebuild_fn)) {}

    strata_spec_backend_t kind() const noexcept { return kind_; }

    strata_spec_status_t propose(
        int64_t anchor_pos, int32_t anchor_token, int max_k, strata_spec_proposal_t& proposal) {
        strata_spec_proposal_init(&proposal, kind_, anchor_pos, anchor_token);
        if (!propose_fn_) return STRATA_SPEC_STATUS_SAFE_FALLBACK;
        const strata_spec_status_t st = propose_fn_(anchor_pos, anchor_token, max_k, proposal);
        proposal.backend = kind_;
        strata_spec_sanitize_proposal(&proposal);
        return st;
    }

    strata_spec_status_t commit(int64_t anchor_pos, std::span<const int32_t> verified, int accepted) {
        return commit_fn_ ? commit_fn_(anchor_pos, verified, accepted) : STRATA_SPEC_STATUS_OK;
    }

    strata_spec_status_t rollback_or_discard(int64_t anchor_pos) {
        return rollback_fn_ ? rollback_fn_(anchor_pos) : STRATA_SPEC_STATUS_OK;
    }

    bool rebuild_from_committed(std::span<const int32_t> committed) {
        return rebuild_fn_ ? rebuild_fn_(committed) : false;
    }

private:
    strata_spec_backend_t kind_;
    ProposeFn propose_fn_;
    CommitFn commit_fn_;
    RollbackFn rollback_fn_;
    RebuildFn rebuild_fn_;
};

static_assert(DraftBackend<CallbackDraftBackend>);

} // namespace strata::spec
