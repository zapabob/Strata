#include "strata/kv/resident.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "resident C line %d failed: %s\n", __LINE__, #x); return 1; } } while (0)

int main(void) {
    sr_geometry shape = {2048, 2, 16, SR_DIM};
    sr_memory p;
    CHECK(sr_plan(shape, &p) == SR_OK && p.hot_bytes == 4194304 && p.blocks == 128);
    shape.context = 131072;
    CHECK(sr_plan(shape, &p) == SR_OK && p.hot_bytes == 4194304 && p.pinned_bytes == 136314880);
    shape.context = SR_MAX_CONTEXT;
    CHECK(sr_plan(shape, &p) == SR_OK && p.hot_bytes == 4194304 && p.pinned_bytes == 272629760);
    CHECK(p.blocks == 16384 && p.index_bytes == 17039360);
    sr_geometry widest = {SR_MAX_CONTEXT, SR_MAX_HEADS, SR_MAX_HEADS, SR_DIM};
    CHECK(sr_plan(widest, &p) == SR_OK && p.pinned_bytes == UINT64_C(8724152320));
    shape.context++;
    CHECK(sr_plan(shape, &p) == SR_RANGE);
    shape.context = 2047;
    CHECK(sr_plan(shape, &p) == SR_RANGE);
    shape.context = 2049;
    CHECK(sr_plan(shape, &p) == SR_OK && p.blocks == 129);
    shape.query_heads = 17;
    CHECK(sr_plan(shape, &p) == SR_SHAPE);
    shape.kv_heads = 0;
    CHECK(sr_plan(shape, &p) == SR_SHAPE);

    float x[SR_DIM * SR_BLOCK] = {127.0f, -127.0f, 0.5f, 1.5f, -2.5f, -1.5f};
    int8_t code[SR_DIM], lo[SR_DIM], hi[SR_DIM];
    float scale = 0, gains[2];
    CHECK(sr_encode(x, SR_DIM, code, SR_DIM-1, &scale) == SR_SHAPE);
    CHECK(sr_encode(x, SR_DIM, code, SR_DIM, &scale) == SR_OK);
    CHECK(scale == 1.0f && code[0] == 127 && code[1] == -127 && code[2] == 0 &&
          code[3] == 2 && code[4] == -2 && code[5] == -2);
    CHECK(sr_bounds(x, SR_DIM * SR_BLOCK, lo, hi, SR_DIM, gains) == SR_OK);
    for (int i=0; i<SR_BLOCK * SR_DIM; ++i) {
        CHECK(lo[i%SR_DIM] * gains[0] <= x[i]);
        CHECK(hi[i%SR_DIM] * gains[1] >= x[i]);
    }
    double score = 0;
    CHECK(sr_score(x, SR_DIM, lo, hi, SR_DIM, gains, &score) == SR_OK && isfinite(score));
    float q[SR_DIM] = {0};
    double y[SR_DIM];
    CHECK(sr_attention(q, SR_DIM, x, x, 2*SR_DIM, y, SR_DIM) == SR_OK);
    CHECK(y[0] == 63.5 && y[1] == -63.5);
    x[1] = NAN;
    CHECK(sr_encode(x, SR_DIM, code, SR_DIM, &scale) == SR_NONFINITE);
    CHECK(sr_bounds(x, SR_DIM * SR_BLOCK, lo, hi, SR_DIM, gains) == SR_NONFINITE);
    CHECK(sr_attention(q, SR_DIM, x, x, 2*SR_DIM, y, SR_DIM) == SR_NONFINITE);

    sr_head h;
    sr_selection sel;
    float scores[SR_MAX_CONTEXT/SR_BLOCK] = {0};
    CHECK(sr_seed(&h, 64, 0) == SR_OK && h.page[3] == 3);
    CHECK(sr_advance(&h, 65, 1) == SR_RANGE);
    CHECK(sr_advance(&h, 80, 1) == SR_STATE);
    CHECK(sr_advance(&h, 64, 1) == SR_OK && h.page[SR_PAGES-1] == 4);
    CHECK(sr_advance(&h, 80, 2) == SR_OK && h.page[SR_PAGES-1] == 5);
    CHECK(sr_seed(&h, 8192, 1) == SR_OK && h.page[4] == -1);
    CHECK(sr_select(&h, scores, 499, 8192, 1, 1, &sel) == SR_SHAPE);
    CHECK(sr_select(&h, scores, 512, 8192, 1, 1, &sel) == SR_OK);
    CHECK(sel.admitted == SR_CAP && sel.ranked_count == SR_SPARSE && sel.ranked[0] == SR_SINK);
    for (int j=0; j<SR_CAP; ++j) CHECK(sel.incoming[j] == SR_SINK+j && sel.destinations[j] == SR_SINK+j);
    scores[410] = 1.0f;
    CHECK(sr_select(&h, scores, 512, 8192, 2, 1, &sel) == SR_OK);
    CHECK(sel.ranked[0] == 410 && sel.ranked[1] == 411 && h.page[4] == 4);
    const sr_head held = h;
    scores[499] = NAN;
    CHECK(sr_select(&h, scores, 512, 8192, 3, 1, &sel) == SR_NONFINITE);
    CHECK(memcmp(&held, &h, sizeof h) == 0);
    CHECK(sr_select_window(&h, scores, 512, 8192, 3, 1, &sel) == SR_OK && sel.ranked[0] == SR_SINK);
    CHECK(sr_select_window(&h, scores, 512, 8192, 4, 1, &sel) == SR_NONFINITE);

    /* Every eligible page is inspected over a whole rotation for fixed n. */
    for (uint32_t n=1; n<=SR_MAX_CONTEXT; n+=17) {
        const uint32_t tail=(n-1)/SR_BLOCK, end=tail >= SR_LOCAL ? tail-SR_LOCAL+1 : 0;
        uint32_t covered=SR_SINK, first=0, count=0;
        for (uint32_t step=1; step<=SR_MAX_CONTEXT/SR_BLOCK/SR_PROBES; ++step) {
            CHECK(sr_window(n, step, &first, &count) == SR_OK);
            CHECK(count<=SR_PROBES && first>=SR_SINK && first<=covered);
            if (count) CHECK(first+count<=end);
            covered=first+count;
            if (covered>=end) break;
        }
        CHECK(covered >= end);
    }
    puts("resident C17 reference, admission and boundaries passed");
    return 0;
}
