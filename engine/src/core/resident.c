#include "strata/kv/resident.h"

#include <float.h>
#include <math.h>
#include <string.h>

int sr_plan(sr_geometry g, sr_memory *out) {
    if (!out || !g.kv_heads || g.kv_heads > SR_MAX_HEADS || g.dim != SR_DIM ||
        !g.query_heads || g.query_heads % g.kv_heads || g.query_heads / g.kv_heads > SR_MAX_GROUP)
        return SR_SHAPE;
    if (g.context < SR_HOT || g.context > SR_MAX_CONTEXT) return SR_RANGE;
    /* All products fit uint64_t by the checked context, head and width limits. */
    const uint32_t pages = (g.context + SR_BLOCK - 1) / SR_BLOCK;
    const uint64_t rows = (uint64_t)pages * g.kv_heads;
    const uint64_t bytes = 2 * rows * (SR_DIM + sizeof(float));
    out->blocks = pages;
    out->hot_bytes = (uint64_t)4 * g.kv_heads * SR_DIM * SR_HOT;
    out->index_bytes = bytes;
    out->pinned_bytes = bytes * SR_BLOCK;
    return SR_OK;
}

static int finite_row(const float *src, size_t n) {
    for (size_t i = 0; i < n; ++i)
        if (!isfinite(src[i]) || fabsf(src[i]) > 65504.0f) return 0;
    return 1;
}

/* Explicit ties-to-even, independent of the caller's integer conversion mode. */
static int8_t nearest(float x) {
    const float floor_x = floorf(x);
    int m = (int)floor_x;
    if (x - floor_x > 0.5f || (x - floor_x == 0.5f && m % 2 != 0)) ++m;
    return (int8_t)(m < -127 ? -127 : m > 127 ? 127 : m);
}

int sr_encode(const float *src, size_t n, int8_t *dst, size_t cap, float *scale) {
    if (!src || !dst || !scale || n != SR_DIM || cap < n) return SR_SHAPE;
    if (!finite_row(src, n)) return SR_NONFINITE;
    float maxabs = 0;
    for (size_t i = 0; i < n; ++i) maxabs = fmaxf(maxabs, fabsf(src[i]));
    *scale = fmaxf(1e-7f, maxabs / 127.0f);
    const float inv = 1.0f / *scale;
    for (size_t i = 0; i < n; ++i) dst[i] = nearest(src[i] * inv);
    return SR_OK;
}

int sr_bounds(const float *src, size_t n, int8_t *lo, int8_t *hi, size_t cap, float scales[2]) {
    if (!src || !lo || !hi || !scales || n != SR_DIM * SR_BLOCK || cap < SR_DIM) return SR_SHAPE;
    if (!finite_row(src, n)) return SR_NONFINITE;
    float low[SR_DIM], high[SR_DIM], a = 0, b = 0;
    for (size_t i = 0; i < SR_DIM; ++i) {
        low[i] = high[i] = src[i];
        for (size_t row = 1; row < SR_BLOCK; ++row) {
            const float x = src[row * SR_DIM + i];
            low[i] = fminf(low[i], x);
            high[i] = fmaxf(high[i], x);
        }
        a = fmaxf(a, fabsf(low[i]));
        b = fmaxf(b, fabsf(high[i]));
    }
    /* A little outward slack keeps the extreme coordinate inside the signed range. */
    const float gain = (float)(1.000001 / 127.0);
    scales[0] = fmaxf(1e-30f, a * gain);
    scales[1] = fmaxf(1e-30f, b * gain);
    for (size_t i = 0; i < SR_DIM; ++i) {
        lo[i] = (int8_t)floorf(low[i] / scales[0]);
        hi[i] = (int8_t)ceilf(high[i] / scales[1]);
    }
    return SR_OK;
}

int sr_score(const float *q, size_t n, const int8_t *lo, const int8_t *hi, size_t count,
             const float scales[2], double *out) {
    if (!q || !lo || !hi || !scales || !out || count != SR_DIM || !n ||
        n > SR_MAX_GROUP * SR_DIM || n % SR_DIM) return SR_SHAPE;
    if (!finite_row(q, n) || !(scales[0] > 0.0f && scales[1] > 0.0f) ||
        !isfinite(scales[0]) || !isfinite(scales[1])) return SR_NONFINITE;
    double best = -DBL_MAX;
    for (size_t head = 0; head < n / SR_DIM; ++head) {
        double total = 0;
        for (size_t d = 0; d < SR_DIM; ++d) {
            const double x = q[head * SR_DIM + d];
            const double u = (double)scales[1] * hi[d];
            const double l = (double)scales[0] * lo[d];
            total += (0.5 * x) * (l + u) + (0.125 * fabs(x)) * (u - l);
        }
        best = fmax(best, total);
    }
    *out = best;
    return SR_OK;
}

static int recent(int b) {
    return SR_SINK + SR_SPARSE + (b - SR_SINK) % (SR_LOCAL - 1);
}

int sr_seed(sr_head *head, uint32_t length, int cold_start) {
    if (!head) return SR_SHAPE;
    if (length > SR_MAX_CONTEXT) return SR_RANGE;
    for (int j = 0; j < SR_PAGES; ++j) {
        head->last[j] = 0;
        head->page[j] = -1;
    }
    if (!length) return SR_OK;
    const int tail = (int)(length - 1) / SR_BLOCK;
    for (int page = 0; page <= tail; ++page) {
        int slot;
        if (page < SR_SINK) slot = page;
        else if (page == tail) slot = SR_PAGES - 1;
        else if (page > tail - SR_LOCAL) slot = recent(page);
        else if (!cold_start) slot = SR_SINK + (page - SR_SINK) % SR_SPARSE;
        else continue;
        head->page[slot] = page;
    }
    return SR_OK;
}

int sr_advance(sr_head *head, uint32_t pos, uint32_t step) {
    if (!head) return SR_SHAPE;
    if (pos >= SR_MAX_CONTEXT || pos % SR_BLOCK || step > SR_MAX_CONTEXT) return SR_RANGE;
    const int page = (int)pos / SR_BLOCK;
    if (page > SR_SINK) {
        if (head->page[SR_PAGES - 1] != page - 1) return SR_STATE;
        const int slot = recent(page - 1);
        head->page[slot] = page - 1;
        head->last[slot] = step;
    }
    const int current = page < SR_SINK ? page : SR_PAGES - 1;
    head->page[current] = page;
    head->last[current] = step;
    return SR_OK;
}

int sr_window(uint32_t length, uint32_t step, uint32_t *first, uint32_t *count) {
    if (!first || !count) return SR_SHAPE;
    if (!length || length > SR_MAX_CONTEXT || !step || step > SR_MAX_CONTEXT) return SR_RANGE;
    const uint32_t pages = (length - 1) / SR_BLOCK;
    const uint32_t eligible = pages < SR_LOCAL + SR_SINK ? 0 : pages - SR_LOCAL - SR_SINK + 1;
    *first = SR_SINK;
    *count = eligible;
    if (eligible > SR_PROBES) {
        /* Overlap the final window rather than omit its last partial page. */
        const uint32_t turn = (step - 1) % ((eligible + SR_PROBES - 1) / SR_PROBES);
        const uint32_t offset = turn * SR_PROBES;
        *first += offset < eligible - SR_PROBES ? offset : eligible - SR_PROBES;
        *count = SR_PROBES;
    }
    return SR_OK;
}

static int select_interval(sr_head *head, const float *score, size_t count, uint32_t length,
                           uint32_t step, int successor, int bounded, sr_selection *out) {
    if (!head || !score || !out) return SR_SHAPE;
    if (!length || length > SR_MAX_CONTEXT || !step || step > SR_MAX_CONTEXT) return SR_RANGE;
    int first = SR_SINK;
    int end = (int)(length - 1) / SR_BLOCK - SR_LOCAL + 1;
    if (bounded) {
        uint32_t base = 0, span = 0;
        const int rc = sr_window(length, step, &base, &span);
        if (rc != SR_OK) return rc;
        first = (int)base;
        end = first + (int)span;
    }
    if (end > first && count < (size_t)end) return SR_SHAPE;
    float best[SR_SPARSE];
    sr_selection r;
    r.admitted = r.ranked_count = 0;
    for (int slot = 0; slot < SR_SPARSE; ++slot) r.ranked[slot] = -1;
    for (int j = 0; j < SR_CAP; ++j) r.incoming[j] = r.destinations[j] = -1;
    /* Insertion order resolves score ties by the earliest absolute block. */
    for (int b = first; b < end; ++b) {
        if (!isfinite(score[b])) return SR_NONFINITE;
        float x = score[b];
        if (successor && b > first) x = fmaxf(x, nextafterf(score[b - 1], -INFINITY));
        int i = (int)r.ranked_count;
        if (i == SR_SPARSE) {
            if (x <= best[i - 1]) continue;
            --i;
        } else ++r.ranked_count;
        while (i > 0 && best[i - 1] < x) {
            best[i] = best[i - 1];
            r.ranked[i] = r.ranked[i - 1];
            --i;
        }
        best[i] = x;
        r.ranked[i] = b;
    }
    int keep[SR_PAGES] = {0};
    for (unsigned i = 0; i < r.ranked_count; ++i) {
        int found = 0;
        for (int j = SR_SINK; j < SR_SINK + SR_SPARSE; ++j)
            if (head->page[j] == r.ranked[i]) {
                keep[j] = found = 1;
                head->last[j] = step;
                break;
            }
        if (!found && r.admitted < SR_CAP) r.incoming[r.admitted++] = r.ranked[i];
    }
    for (unsigned i = 0; i < r.admitted; ++i) {
        int victim = -1;
        for (int j = SR_SINK; j < SR_SINK + SR_SPARSE; ++j)
            if (!keep[j] && (victim < 0 || head->last[j] < head->last[victim])) victim = j;
        if (victim < 0) return SR_STATE;
        keep[victim] = 1;
        r.destinations[i] = victim;
        head->last[victim] = step;
        head->page[victim] = r.incoming[i];
    }
    *out = r;
    return SR_OK;
}

int sr_select(sr_head *head, const float *score, size_t count, uint32_t length, uint32_t step,
              int successor, sr_selection *out) {
    return select_interval(head, score, count, length, step, successor, 0, out);
}

int sr_select_window(sr_head *head, const float *score, size_t count, uint32_t length, uint32_t step,
                     int successor, sr_selection *out) {
    return select_interval(head, score, count, length, step, successor, 1, out);
}

int sr_attention(const float *q, size_t dim, const float *k, const float *v, size_t n,
                 double *out, size_t capacity) {
    if (!q || !k || !v || !out || dim != SR_DIM || !n || n % dim ||
        n > SR_MAX_CONTEXT * SR_DIM || capacity < dim) return SR_SHAPE;
    if (!finite_row(q, dim) || !finite_row(k, n) || !finite_row(v, n)) return SR_NONFINITE;
    double m = -DBL_MAX, z = 0;
    for (size_t j = 0; j < dim; ++j) out[j] = 0;
    for (size_t row = 0; row < n; row += dim) {
        double dot = 0;
        for (size_t j = 0; j < dim; ++j) dot += (double)q[j] * k[row + j];
        const double x = dot / sqrt((double)dim), next = fmax(x, m);
        const double a = exp(m - next), b = exp(x - next);
        for (size_t j = 0; j < dim; ++j) out[j] = out[j] * a + b * v[row + j];
        z = a * z + b;
        m = next;
    }
    for (size_t j = 0; j < dim; ++j) out[j] /= z;
    return SR_OK;
}
