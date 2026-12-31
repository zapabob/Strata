/* SPDX-License-Identifier: MIT */
/* src/spec/unified_spec_core.c - Pure C99 unified speculative decoding control core.
 *
 * Compiles directly on NVIDIA GPU via Hakua GPUCC (C99 -> Win64 COFF / ELF64).
 */
#include "strata/spec/unified_spec_core.h"

static void zero_telemetry(strata_spec_telemetry_t* t) {
    int i;
    t->rounds = 0;
    t->spec_rounds = 0;
    t->fallback_rounds = 0;
    t->rebuild_attempts = 0;
    t->rebuild_successes = 0;
    t->retok_attempts = 0;
    t->retok_boundary_misses = 0;
    t->total_offered = 0;
    t->total_accepted = 0;
    t->total_emitted = 0;
    for (i = 0; i < STRATA_SPEC_MAX_CANDIDATES; ++i) {
        t->offered_by_depth[i] = 0;
        t->accepted_by_depth[i] = 0;
    }
}

void strata_spec_runner_init(strata_spec_runner_t* runner, int max_consecutive_fallbacks) {
    if (runner == NULL) {
        return;
    }
    runner->state = STRATA_SPEC_STATE_ACTIVE;
    runner->consecutive_fallbacks = 0;
    runner->max_consecutive_fallbacks =
        (max_consecutive_fallbacks > 0) ? max_consecutive_fallbacks : 8;
    zero_telemetry(&runner->telemetry);
}

void strata_spec_proposal_init(
    strata_spec_proposal_t* proposal,
    strata_spec_backend_t backend,
    int64_t anchor_pos,
    int32_t anchor_token) {
    int i;
    if (proposal == NULL) {
        return;
    }
    proposal->backend = backend;
    proposal->dist_kind = STRATA_SPEC_DIST_NONE_POINT_MASS;
    proposal->tokenizer_compatible = 1;
    proposal->anchor_token = anchor_token;
    proposal->anchor_pos = anchor_pos;
    proposal->count = 0;
    proposal->q_rows_dev = NULL;
    proposal->n_q_rows = 0;
    for (i = 0; i < STRATA_SPEC_MAX_CANDIDATES; ++i) {
        proposal->tokens[i] = -1;
        proposal->confidences[i] = -1.0f;
    }
}

void strata_spec_sanitize_proposal(strata_spec_proposal_t* proposal) {
    int i;
    int valid_count = 0;
    if (proposal == NULL) {
        return;
    }
    if (proposal->count < 0) {
        proposal->count = 0;
    }
    if (proposal->count > STRATA_SPEC_MAX_CANDIDATES) {
        proposal->count = STRATA_SPEC_MAX_CANDIDATES;
    }
    for (i = 0; i < proposal->count; ++i) {
        if (proposal->tokens[i] < 0) {
            break;
        }
        valid_count = i + 1;
    }
    proposal->count = valid_count;

    /* Never reuse draft q across incompatible tokenizers or when q buffer is absent. */
    if (!proposal->tokenizer_compatible ||
        proposal->dist_kind != STRATA_SPEC_DIST_SPARSE_Q_EXACT ||
        proposal->q_rows_dev == NULL ||
        proposal->n_q_rows <= 0) {
        proposal->dist_kind = STRATA_SPEC_DIST_NONE_POINT_MASS;
        proposal->q_rows_dev = NULL;
        proposal->n_q_rows = 0;
    } else if (proposal->n_q_rows > proposal->count) {
        proposal->n_q_rows = proposal->count;
    }
}

int strata_spec_build_verify_plan(
    const strata_spec_runner_t* runner,
    const strata_spec_proposal_t* proposal,
    int max_window_t,
    int allow_prob_q,
    strata_spec_verify_plan_t* out_plan) {
    int i;
    int cap_t;
    int k;
    if (runner == NULL || proposal == NULL || out_plan == NULL) {
        return 0;
    }
    if (runner->state == STRATA_SPEC_STATE_FATAL || proposal->anchor_token < 0) {
        return 0;
    }
    cap_t = max_window_t;
    if (cap_t < 1) {
        cap_t = 1;
    }
    if (cap_t > STRATA_SPEC_MAX_WINDOW) {
        cap_t = STRATA_SPEC_MAX_WINDOW;
    }

    out_plan->tokens[0] = proposal->anchor_token;
    out_plan->window_t = 1;
    out_plan->use_prob_q = 0;
    out_plan->q_rows_dev = NULL;
    out_plan->n_q_rows = 0;

    if (runner->state != STRATA_SPEC_STATE_ACTIVE) {
        return 1;
    }

    k = proposal->count;
    if (k < 0) {
        k = 0;
    }
    if (k > cap_t - 1) {
        k = cap_t - 1;
    }
    if (k > STRATA_SPEC_MAX_CANDIDATES) {
        k = STRATA_SPEC_MAX_CANDIDATES;
    }

    for (i = 0; i < k; ++i) {
        if (proposal->tokens[i] < 0) {
            k = i;
            break;
        }
        out_plan->tokens[i + 1] = proposal->tokens[i];
    }

    out_plan->window_t = 1 + k;

    if (allow_prob_q &&
        k > 0 &&
        proposal->tokenizer_compatible &&
        proposal->dist_kind == STRATA_SPEC_DIST_SPARSE_Q_EXACT &&
        proposal->q_rows_dev != NULL &&
        proposal->n_q_rows > 0) {
        out_plan->use_prob_q = 1;
        out_plan->q_rows_dev = proposal->q_rows_dev;
        out_plan->n_q_rows = (proposal->n_q_rows < k) ? proposal->n_q_rows : k;
    }

    return 1;
}

int strata_spec_evaluate_exact_match(
    const strata_spec_verify_plan_t* plan,
    const int32_t* target_tokens,
    int n_target,
    strata_spec_outcome_t* out_outcome) {
    int i;
    int accepted = 0;
    int t_len;
    if (plan == NULL || target_tokens == NULL || out_outcome == NULL) {
        return 0;
    }
    t_len = plan->window_t;
    if (t_len < 1 || t_len > STRATA_SPEC_MAX_WINDOW || n_target < t_len) {
        return 0;
    }

    for (i = 0; i < t_len - 1; ++i) {
        if (target_tokens[i] != plan->tokens[i + 1]) {
            break;
        }
        accepted = i + 1;
    }

    out_outcome->window_t = t_len;
    out_outcome->accepted = accepted;
    out_outcome->emitted = accepted + 1;
    out_outcome->used_prob_acceptance = 0;
    out_outcome->status = STRATA_SPEC_STATUS_OK;

    for (i = 0; i < out_outcome->emitted; ++i) {
        out_outcome->verified_tokens[i] = target_tokens[i];
    }
    return 1;
}

strata_spec_state_t strata_spec_handle_propose_status(
    strata_spec_runner_t* runner,
    strata_spec_status_t status) {
    if (runner == NULL) {
        return STRATA_SPEC_STATE_FATAL;
    }
    if (runner->state == STRATA_SPEC_STATE_FATAL) {
        return STRATA_SPEC_STATE_FATAL;
    }

    if (status == STRATA_SPEC_STATUS_OK) {
        return runner->state;
    }
    if (status == STRATA_SPEC_STATUS_FATAL_ABORT) {
        runner->state = STRATA_SPEC_STATE_FATAL;
        return runner->state;
    }
    if (status == STRATA_SPEC_STATUS_REBUILD_REQUIRED) {
        runner->state = STRATA_SPEC_STATE_REBUILDING;
        return runner->state;
    }

    /* STRATA_SPEC_STATUS_SAFE_FALLBACK */
    runner->consecutive_fallbacks += 1;
    runner->telemetry.fallback_rounds += 1;
    if (runner->consecutive_fallbacks >= runner->max_consecutive_fallbacks) {
        runner->state = STRATA_SPEC_STATE_PLAIN_ONLY_DEGRADED;
    } else {
        runner->state = STRATA_SPEC_STATE_PLAIN_FALLBACK_ONE_STEP;
    }
    return runner->state;
}

strata_spec_state_t strata_spec_record_round(
    strata_spec_runner_t* runner,
    const strata_spec_verify_plan_t* plan,
    const strata_spec_outcome_t* outcome) {
    int i;
    int offered;
    int accepted;
    if (runner == NULL || plan == NULL || outcome == NULL) {
        return STRATA_SPEC_STATE_FATAL;
    }

    runner->telemetry.rounds += 1;

    if (outcome->status == STRATA_SPEC_STATUS_FATAL_ABORT) {
        runner->state = STRATA_SPEC_STATE_FATAL;
        return runner->state;
    }
    if (outcome->status == STRATA_SPEC_STATUS_REBUILD_REQUIRED) {
        runner->state = STRATA_SPEC_STATE_REBUILDING;
        return runner->state;
    }
    if (outcome->status == STRATA_SPEC_STATUS_SAFE_FALLBACK) {
        return strata_spec_handle_propose_status(runner, STRATA_SPEC_STATUS_SAFE_FALLBACK);
    }

    offered = (plan->window_t > 1) ? (plan->window_t - 1) : 0;
    if (offered > STRATA_SPEC_MAX_CANDIDATES) {
        offered = STRATA_SPEC_MAX_CANDIDATES;
    }
    accepted = outcome->accepted;
    if (accepted < 0) {
        accepted = 0;
    }
    if (accepted > offered) {
        accepted = offered;
    }

    if (offered > 0) {
        runner->telemetry.spec_rounds += 1;
        runner->telemetry.total_offered += (uint64_t)offered;
        runner->telemetry.total_accepted += (uint64_t)accepted;
        for (i = 0; i < offered; ++i) {
            runner->telemetry.offered_by_depth[i] += 1;
            if (i < accepted) {
                runner->telemetry.accepted_by_depth[i] += 1;
            }
        }
        runner->consecutive_fallbacks = 0;
    }

    if (outcome->emitted > 0) {
        runner->telemetry.total_emitted += (uint64_t)outcome->emitted;
    }

    if (runner->state == STRATA_SPEC_STATE_PLAIN_FALLBACK_ONE_STEP) {
        runner->state = STRATA_SPEC_STATE_ACTIVE;
    }
    return runner->state;
}

strata_spec_state_t strata_spec_record_rebuild_result(
    strata_spec_runner_t* runner,
    int rebuild_ok) {
    if (runner == NULL) {
        return STRATA_SPEC_STATE_FATAL;
    }
    runner->telemetry.rebuild_attempts += 1;
    if (rebuild_ok) {
        runner->telemetry.rebuild_successes += 1;
        runner->consecutive_fallbacks = 0;
        runner->state = STRATA_SPEC_STATE_ACTIVE;
    } else {
        runner->state = STRATA_SPEC_STATE_PLAIN_ONLY_DEGRADED;
    }
    return runner->state;
}
