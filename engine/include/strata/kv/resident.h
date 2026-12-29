#ifndef STRATA_KV_RESIDENT_H
#define STRATA_KV_RESIDENT_H
/* Independent, fixed-profile sparse KV reference. C17. Functions borrow all
 * arrays for the duration of the call. Lengths are element counts, not bytes.
 * No allocation, hidden state or GPU dependency. Inputs and outputs must not alias. */
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    SR_BLOCK = 16, SR_SINK = 4, SR_SPARSE = 112, SR_LOCAL = 12,
    SR_PAGES = SR_SINK + SR_SPARSE + SR_LOCAL, SR_HOT = SR_PAGES * SR_BLOCK,
    SR_CAP = 8, SR_DIM = 256, SR_MAX_CONTEXT = 262144, SR_MAX_HEADS = 64,
    SR_MAX_GROUP = 16, SR_PROBES = 256
};
enum sr_result { SR_OK = 0, SR_SHAPE = 1, SR_RANGE = 2, SR_NONFINITE = 3, SR_STATE = 4 };

typedef struct sr_geometry {
    uint32_t context, kv_heads, query_heads, dim;
} sr_geometry;

typedef struct sr_memory {
    uint64_t hot_bytes, index_bytes, pinned_bytes;
    uint32_t blocks;
} sr_memory;

/* One call covers one KV head. Slots [0,4) are sinks, [4,116) replaceable,
 * [116,127) recent closed pages, and slot 127 the current page after sinks.
 * A logical page identifier of -1 means empty. */
typedef struct sr_head {
    int32_t page[SR_PAGES];
    uint32_t last[SR_PAGES];
} sr_head;

typedef struct sr_selection {
    int32_t ranked[SR_SPARSE], incoming[SR_CAP], destinations[SR_CAP];
    uint32_t ranked_count, admitted;
} sr_selection;

/* Validates the fixed 2K..256K profile and computes bytes for one layer.
 * Index includes both bounds and their scales. Metadata and scratch are separate. */
int sr_plan(sr_geometry shape, sr_memory *out);
/* Quantize a single row, or bound a contiguous block of 16 rows x 256 floats.
 * The two endpoint scales are independent. */
int sr_encode(const float *src, size_t n, int8_t *dst, size_t capacity, float *scale);
int sr_bounds(const float *src, size_t n, int8_t *lo, int8_t *hi,
              size_t capacity, float scales[2]);
/* FP64 score for a query group sharing a KV head. The alpha=1/4 score
 * estimates relevance. It is not a guaranteed upper bound on attention. */
int sr_score(const float *query, size_t n, const int8_t *lo, const int8_t *hi,
             size_t count, const float scales[2], double *out);
/* Materialize the initial mapping and roll the open page at a decode boundary.
 * cold_start != 0 leaves retrieval slots empty after streamed prefill. */
int sr_seed(sr_head *head, uint32_t length, int cold_start);
int sr_advance(sr_head *head, uint32_t position, uint32_t step);
/* Apply the post-attention policy for the NEXT token. The score array is indexed
 * by absolute page number. Only pages outside sink and local regions are read.
 * 'step' is the positive decode ordinal, 'successor' controls adjacent cofetch. */
int sr_select(sr_head *head, const float *score, size_t score_count, uint32_t length,
              uint32_t step, int successor, sr_selection *out);
/* Rotating 256-page probe budget. Only this interval is examined. This
 * approximation is a separate policy and is not an oracle reproduction. */
int sr_window(uint32_t length, uint32_t step, uint32_t *first, uint32_t *count);
int sr_select_window(sr_head *head, const float *score, size_t score_count, uint32_t length,
                     uint32_t step, int successor, sr_selection *out);
/* Stable FP64 softmax over a single head, for independent error measurement.
 * K/V are FP32 rows, queries use 1/sqrt(dim); callers filter invalid rows first. */
int sr_attention(const float *query, size_t dim, const float *keys, const float *values,
                 size_t elements, double *out, size_t capacity);
#ifdef __cplusplus
}
#endif
#endif
