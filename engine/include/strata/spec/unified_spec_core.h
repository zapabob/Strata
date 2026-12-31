/* SPDX-License-Identifier: MIT */
/* include/strata/spec/unified_spec_core.h - C99 core state machine & ABI for unified speculative control.
 *
 * Designed for direct compilation by Hakua GPUCC (C99 -> Win64 COFF / ELF64) and seamless C++20 interop.
 * Zero dynamic allocation, bounded loops, explicit status codes (NASA JPL Power of 10 baseline).
 */
#ifndef STRATA_SPEC_UNIFIED_SPEC_CORE_H
#define STRATA_SPEC_UNIFIED_SPEC_CORE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define STRATA_SPEC_MAX_CANDIDATES 32
#define STRATA_SPEC_MAX_WINDOW     33

typedef enum strata_spec_backend {
    STRATA_SPEC_BACKEND_MTP = 0,
    STRATA_SPEC_BACKEND_DFLASH2 = 1,
    STRATA_SPEC_BACKEND_DFLY20 = 2,
    STRATA_SPEC_BACKEND_DFLY21 = 3,
    STRATA_SPEC_BACKEND_SUFFIX = 4
} strata_spec_backend_t;

typedef enum strata_spec_dist {
    STRATA_SPEC_DIST_NONE_POINT_MASS = 0,
    STRATA_SPEC_DIST_SPARSE_Q_EXACT = 1
} strata_spec_dist_t;

typedef enum strata_spec_status {
    STRATA_SPEC_STATUS_OK = 0,
    STRATA_SPEC_STATUS_SAFE_FALLBACK = 1,
    STRATA_SPEC_STATUS_REBUILD_REQUIRED = 2,
    STRATA_SPEC_STATUS_FATAL_ABORT = 3
} strata_spec_status_t;

typedef enum strata_spec_state {
    STRATA_SPEC_STATE_ACTIVE = 0,
    STRATA_SPEC_STATE_PLAIN_FALLBACK_ONE_STEP = 1,
    STRATA_SPEC_STATE_REBUILDING = 2,
    STRATA_SPEC_STATE_PLAIN_ONLY_DEGRADED = 3,
    STRATA_SPEC_STATE_FATAL = 4
} strata_spec_state_t;

typedef struct strata_spec_proposal {
    strata_spec_backend_t backend;
    strata_spec_dist_t dist_kind;
    int tokenizer_compatible;
    int32_t anchor_token;
    int64_t anchor_pos;
    int count;
    int32_t tokens[STRATA_SPEC_MAX_CANDIDATES];
    float confidences[STRATA_SPEC_MAX_CANDIDATES];
    const int32_t* q_rows_dev;
    int n_q_rows;
} strata_spec_proposal_t;

typedef struct strata_spec_verify_plan {
    int window_t;
    int32_t tokens[STRATA_SPEC_MAX_WINDOW];
    int use_prob_q;
    const int32_t* q_rows_dev;
    int n_q_rows;
} strata_spec_verify_plan_t;

typedef struct strata_spec_outcome {
    int window_t;
    int accepted;
    int emitted;
    int32_t verified_tokens[STRATA_SPEC_MAX_WINDOW];
    int used_prob_acceptance;
    strata_spec_status_t status;
} strata_spec_outcome_t;

typedef struct strata_spec_telemetry {
    uint64_t rounds;
    uint64_t spec_rounds;
    uint64_t fallback_rounds;
    uint64_t rebuild_attempts;
    uint64_t rebuild_successes;
    uint64_t retok_attempts;
    uint64_t retok_boundary_misses;
    uint64_t total_offered;
    uint64_t total_accepted;
    uint64_t total_emitted;
    uint64_t offered_by_depth[STRATA_SPEC_MAX_CANDIDATES];
    uint64_t accepted_by_depth[STRATA_SPEC_MAX_CANDIDATES];
} strata_spec_telemetry_t;

typedef struct strata_spec_runner {
    strata_spec_state_t state;
    int consecutive_fallbacks;
    int max_consecutive_fallbacks;
    strata_spec_telemetry_t telemetry;
} strata_spec_runner_t;

void strata_spec_runner_init(strata_spec_runner_t* runner, int max_consecutive_fallbacks);

void strata_spec_proposal_init(
    strata_spec_proposal_t* proposal,
    strata_spec_backend_t backend,
    int64_t anchor_pos,
    int32_t anchor_token);

/* Enforces safety invariants: incompatible tokenizers or missing q buffers never carry sparse_q_exact. */
void strata_spec_sanitize_proposal(strata_spec_proposal_t* proposal);

/* Builds the target verification window [anchor, draft_0, ..., draft_{k-1}].
 * Returns 1 on success, 0 on invalid arguments or fatal state. */
int strata_spec_build_verify_plan(
    const strata_spec_runner_t* runner,
    const strata_spec_proposal_t* proposal,
    int max_window_t,
    int allow_prob_q,
    strata_spec_verify_plan_t* out_plan);

/* Evaluates exact-match acceptance (used for greedy and target-only sampled verification).
 * target_tokens[i] is the target model's chosen token at window row i (length >= plan->window_t).
 * Returns 1 on success, 0 on invalid arguments. */
int strata_spec_evaluate_exact_match(
    const strata_spec_verify_plan_t* plan,
    const int32_t* target_tokens,
    int n_target,
    strata_spec_outcome_t* out_outcome);

/* Updates runner state and telemetry from a proposal failure/fallback status before verification. */
strata_spec_state_t strata_spec_handle_propose_status(
    strata_spec_runner_t* runner,
    strata_spec_status_t status);

/* Updates runner state and telemetry after a verification round completes. */
strata_spec_state_t strata_spec_record_round(
    strata_spec_runner_t* runner,
    const strata_spec_verify_plan_t* plan,
    const strata_spec_outcome_t* outcome);

/* Records the result of a rebuild_from_committed attempt. */
strata_spec_state_t strata_spec_record_rebuild_result(
    strata_spec_runner_t* runner,
    int rebuild_ok);

#ifdef __cplusplus
}
#endif

#endif /* STRATA_SPEC_UNIFIED_SPEC_CORE_H */
