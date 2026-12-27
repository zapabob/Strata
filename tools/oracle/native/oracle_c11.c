/* Hakua / Strata Cleanroom C11 Golden Scalar Oracle Reference Implementation. */
#include "oracle_c11.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

const double STRATA_ORACLE_GSQ4_GRID[16] = {
    -1.0000, -0.7850, -0.6100, -0.4600, -0.3300, -0.2150, -0.1150, -0.0350,
    +0.0350, +0.1150, +0.2150, +0.3300, +0.4600, +0.6100, +0.7850, +1.0000
};

static bool is_pow2(size_t n) {
    return n > 0 && (n & (n - 1)) == 0;
}

int strata_oracle_rco_hadamard_f64(const double* in, double* out, size_t n, size_t block_size) {
    if (!in || !out || !is_pow2(block_size) || (n % block_size) != 0) return -1;
    if (out != in) memcpy(out, in, n * sizeof(double));
    const double inv_sqrt = 1.0 / sqrt((double)block_size);
    for (size_t base = 0; base < n; base += block_size) {
        double* blk = out + base;
        for (size_t step = 1; step < block_size; step <<= 1) {
            for (size_t i = 0; i < block_size; i += (step << 1)) {
                for (size_t j = 0; j < step; ++j) {
                    const double a = blk[i + j];
                    const double b = blk[i + j + step];
                    blk[i + j] = a + b;
                    blk[i + j + step] = a - b;
                }
            }
        }
        for (size_t i = 0; i < block_size; ++i) blk[i] *= inv_sqrt;
    }
    return 0;
}

int strata_oracle_gsq4_quantize_f64(
    const double* w, size_t n, size_t group_size, size_t rco_block,
    float* out_scales, uint8_t* out_codes) {
    if (!w || !out_scales || !out_codes || group_size == 0 || (n % group_size) != 0) return -1;
    double* work = (double*)malloc(n * sizeof(double));
    if (!work) return -2;
    if (rco_block > 0) {
        if (strata_oracle_rco_hadamard_f64(w, work, n, rco_block) != 0) { free(work); return -1; }
    } else {
        memcpy(work, w, n * sizeof(double));
    }
    const size_t n_groups = n / group_size;
    for (size_t g = 0; g < n_groups; ++g) {
        const double* grp = work + g * group_size;
        double amax = 0.0;
        for (size_t i = 0; i < group_size; ++i) {
            double a = fabs(grp[i]);
            if (a > amax) amax = a;
        }
        const float sc = (float)(amax > 0.0 ? amax : 1.0);
        out_scales[g] = sc;
        const double inv = 1.0 / (double)sc;
        for (size_t i = 0; i < group_size; ++i) {
            const double norm = grp[i] * inv;
            uint8_t best = 0;
            double best_err = fabs(norm - STRATA_ORACLE_GSQ4_GRID[0]);
            for (uint8_t q = 1; q < 16; ++q) {
                const double err = fabs(norm - STRATA_ORACLE_GSQ4_GRID[q]);
                if (err < best_err) { best_err = err; best = q; }
            }
            out_codes[g * group_size + i] = best;
        }
    }
    free(work);
    return 0;
}

int strata_oracle_gsq4_dequantize_f64(
    const float* scales, const uint8_t* codes, size_t n, size_t group_size, size_t rco_block,
    double* out_w) {
    if (!scales || !codes || !out_w || group_size == 0 || (n % group_size) != 0) return -1;
    const size_t n_groups = n / group_size;
    for (size_t g = 0; g < n_groups; ++g) {
        const double sc = (double)scales[g];
        for (size_t i = 0; i < group_size; ++i) {
            out_w[g * group_size + i] = STRATA_ORACLE_GSQ4_GRID[codes[g * group_size + i] & 15u] * sc;
        }
    }
    if (rco_block > 0) {
        return strata_oracle_rco_hadamard_f64(out_w, out_w, n, rco_block);
    }
    return 0;
}

double strata_oracle_gsq4_vec_dot_fused_f64(
    const float* scales, const uint8_t* codes, const double* x,
    size_t n, size_t group_size, size_t rco_block) {
    double* x_rot = (double*)malloc(n * sizeof(double));
    if (!x_rot) return NAN;
    if (rco_block > 0) {
        if (strata_oracle_rco_hadamard_f64(x, x_rot, n, rco_block) != 0) { free(x_rot); return NAN; }
    } else {
        memcpy(x_rot, x, n * sizeof(double));
    }
    double acc = 0.0;
    const size_t n_groups = n / group_size;
    for (size_t g = 0; g < n_groups; ++g) {
        const double sc = (double)scales[g];
        double gsum = 0.0;
        for (size_t i = 0; i < group_size; ++i) {
            gsum += STRATA_ORACLE_GSQ4_GRID[codes[g * group_size + i] & 15u] * x_rot[g * group_size + i];
        }
        acc += sc * gsum;
    }
    free(x_rot);
    return acc;
}

void strata_oracle_rmsnorm_f64(const double* x, const double* w, double* out, size_t n, double eps) {
    double ssq = 0.0;
    for (size_t i = 0; i < n; ++i) ssq += x[i] * x[i];
    const double inv = 1.0 / sqrt(ssq / (double)n + eps);
    for (size_t i = 0; i < n; ++i) out[i] = x[i] * inv * w[i];
}

typedef struct { int32_t idx; double score; } QsaPair;

static int cmp_qsa_pair(const void* a, const void* b) {
    const QsaPair* pa = (const QsaPair*)a;
    const QsaPair* pb = (const QsaPair*)b;
    if (pa->score > pb->score) return -1;
    if (pa->score < pb->score) return 1;
    return (pa->idx < pb->idx) ? -1 : (pa->idx > pb->idx ? 1 : 0);
}

static int cmp_i32_asc(const void* a, const void* b) {
    const int32_t x = *(const int32_t*)a, y = *(const int32_t*)b;
    return (x < y) ? -1 : (x > y ? 1 : 0);
}

size_t strata_oracle_qsa_topk_i32(
    const double* scores, size_t count, size_t budget, bool guard, int32_t* out_indices) {
    const size_t k = count < budget ? count : budget;
    if (k == 0 || !out_indices) return 0;
    if (k == count) {
        for (size_t i = 0; i < count; ++i) out_indices[i] = (int32_t)i;
        return count;
    }
    QsaPair* pairs = (QsaPair*)malloc(count * sizeof(QsaPair));
    if (!pairs) return 0;
    for (size_t i = 0; i < count; ++i) {
        const double v = scores[i];
        const bool ok = guard ? isfinite(v) : !isnan(v);
        pairs[i].idx = (int32_t)i;
        pairs[i].score = ok ? v : -INFINITY;
    }
    qsort(pairs, count, sizeof(QsaPair), cmp_qsa_pair);
    for (size_t i = 0; i < k; ++i) out_indices[i] = pairs[i].idx;
    free(pairs);
    qsort(out_indices, k, sizeof(int32_t), cmp_i32_asc);
    return k;
}

void strata_oracle_dsa_lightning_f64(
    const double* q_idx, const double* k_idx, const double* w_idx,
    size_t h_idx, size_t t_len, size_t d_idx, double* out_scores) {
    for (size_t s = 0; s < t_len; ++s) {
        const double* ks = k_idx + s * d_idx;
        double sum = 0.0;
        for (size_t h = 0; h < h_idx; ++h) {
            const double* qh = q_idx + h * d_idx;
            double dot = 0.0;
            for (size_t d = 0; d < d_idx; ++d) dot += qh[d] * ks[d];
            if (dot > 0.0) sum += w_idx[h] * dot;
        }
        out_scores[s] = sum;
    }
}

void strata_oracle_attn_exact_f64(
    const double* q, const double* k, const double* v, double* out,
    size_t tq, size_t tk, size_t d, size_t dv,
    bool causal, size_t sliding_window, double softcap) {
    const double scale = 1.0 / sqrt((double)d);
    double* s_row = (double*)malloc(tk * sizeof(double));
    if (!s_row) return;
    for (size_t i = 0; i < tq; ++i) {
        double m = -INFINITY;
        for (size_t j = 0; j < tk; ++j) {
            bool masked = (causal && j > i) || (sliding_window > 0 && i >= j && (i - j) >= sliding_window);
            if (masked) { s_row[j] = -INFINITY; continue; }
            double dot = 0.0;
            for (size_t c = 0; c < d; ++c) dot += q[i * d + c] * k[j * d + c];
            double sc = dot * scale;
            if (softcap > 0.0) sc = softcap * tanh(sc / softcap);
            s_row[j] = sc;
            if (sc > m) m = sc;
        }
        double denom = 0.0;
        for (size_t j = 0; j < tk; ++j) {
            s_row[j] = isfinite(s_row[j]) ? exp(s_row[j] - m) : 0.0;
            denom += s_row[j];
        }
        const double inv = denom > 0.0 ? (1.0 / denom) : 0.0;
        for (size_t c = 0; c < dv; ++c) {
            double acc = 0.0;
            for (size_t j = 0; j < tk; ++j) acc += (s_row[j] * inv) * v[j * dv + c];
            out[i * dv + c] = acc;
        }
    }
    free(s_row);
}

void strata_oracle_fa4_tiled_f64(
    const double* q, const double* k, const double* v, double* out,
    size_t tq, size_t tk, size_t d, size_t dv,
    size_t block_q, size_t block_kv,
    bool causal, size_t sliding_window, double softcap) {
    const double scale = 1.0 / sqrt((double)d);
    double* m_i = (double*)malloc(block_q * sizeof(double));
    double* l_i = (double*)malloc(block_q * sizeof(double));
    double* acc = (double*)malloc(block_q * dv * sizeof(double));
    double* s_blk = (double*)malloc(block_kv * sizeof(double));
    if (!m_i || !l_i || !acc || !s_blk) { free(m_i); free(l_i); free(acc); free(s_blk); return; }

    for (size_t q0 = 0; q0 < tq; q0 += block_q) {
        const size_t bq = (q0 + block_q < tq) ? block_q : (tq - q0);
        for (size_t bi = 0; bi < bq; ++bi) {
            m_i[bi] = -INFINITY;
            l_i[bi] = 0.0;
            memset(acc + bi * dv, 0, dv * sizeof(double));
        }
        for (size_t k0 = 0; k0 < tk; k0 += block_kv) {
            const size_t bk = (k0 + block_kv < tk) ? block_kv : (tk - k0);
            if (causal && k0 > (q0 + bq - 1)) break;
            for (size_t bi = 0; bi < bq; ++bi) {
                const size_t i = q0 + bi;
                double m_ij = -INFINITY;
                for (size_t bj = 0; bj < bk; ++bj) {
                    const size_t j = k0 + bj;
                    bool masked = (causal && j > i) || (sliding_window > 0 && i >= j && (i - j) >= sliding_window);
                    if (masked) { s_blk[bj] = -INFINITY; continue; }
                    double dot = 0.0;
                    for (size_t c = 0; c < d; ++c) dot += q[i * d + c] * k[j * d + c];
                    double sc = dot * scale;
                    if (softcap > 0.0) sc = softcap * tanh(sc / softcap);
                    s_blk[bj] = sc;
                    if (sc > m_ij) m_ij = sc;
                }
                const double m_new = (m_i[bi] > m_ij) ? m_i[bi] : m_ij;
                const double alpha = isfinite(m_i[bi]) ? exp(m_i[bi] - m_new) : 0.0;
                double l_new = alpha * l_i[bi];
                for (size_t c = 0; c < dv; ++c) acc[bi * dv + c] *= alpha;
                for (size_t bj = 0; bj < bk; ++bj) {
                    if (!isfinite(s_blk[bj])) continue;
                    const double p = exp(s_blk[bj] - m_new);
                    l_new += p;
                    const size_t j = k0 + bj;
                    for (size_t c = 0; c < dv; ++c) acc[bi * dv + c] += p * v[j * dv + c];
                }
                m_i[bi] = m_new;
                l_i[bi] = l_new;
            }
        }
        for (size_t bi = 0; bi < bq; ++bi) {
            const double inv = l_i[bi] > 0.0 ? (1.0 / l_i[bi]) : 0.0;
            for (size_t c = 0; c < dv; ++c) out[(q0 + bi) * dv + c] = acc[bi * dv + c] * inv;
        }
    }
    free(m_i); free(l_i); free(acc); free(s_blk);
}

int strata_oracle_chips_orth_f64(
    const double* w, const double* r, double* out_w, size_t rows, size_t cols) {
    if (!w || !r || !out_w || rows == 0 || cols == 0) return -1;
    double norm_sq = 0.0;
    for (size_t c = 0; c < cols; ++c) norm_sq += r[c] * r[c];
    if (norm_sq <= 0.0) return -1;
    const double inv_norm = 1.0 / sqrt(norm_sq);
    for (size_t i = 0; i < rows; ++i) {
        double proj = 0.0;
        for (size_t c = 0; c < cols; ++c) proj += w[i * cols + c] * (r[c] * inv_norm);
        for (size_t c = 0; c < cols; ++c) {
            out_w[i * cols + c] = w[i * cols + c] - proj * (r[c] * inv_norm);
        }
    }
    return 0;
}

void strata_oracle_cody_waite_rope_f64(
    const double* in_v, double* out_v, size_t d, int64_t pos, double theta, int sign) {
    const double two_pi_hi = 6.28318530717958623200;
    const double two_pi_lo = 2.44929359829470641357e-16;
    const size_t half = d / 2;
    for (size_t i = 0; i < half; ++i) {
        const double inv_f = pow(theta, -2.0 * (double)i / (double)d);
        const double ang = (double)pos * inv_f;
        const double k = rint(ang / two_pi_hi);
        const double rem = (ang - k * two_pi_hi) - k * two_pi_lo;
        double s = sin(rem);
        const double c = cos(rem);
        if (sign < 0) s = -s;
        const double x0 = in_v[2 * i];
        const double x1 = in_v[2 * i + 1];
        out_v[2 * i]     = x0 * c - x1 * s;
        out_v[2 * i + 1] = x0 * s + x1 * c;
    }
}

void strata_oracle_mass_corrected_attn_f64(
    const double* q0, const double* k0, const double* v, const double* masses,
    double* out, size_t n_slots, size_t d) {
    for (size_t j = 0; j < d; ++j) out[j] = 0.0;
    if (n_slots == 0 || d == 0) return;
    double* logits = (double*)malloc(n_slots * sizeof(double));
    if (!logits) return;
    const double inv_sd = 1.0 / sqrt((double)d);
    double max_l = -1e300;
    for (size_t i = 0; i < n_slots; ++i) {
        if (masses[i] <= 0.0) { logits[i] = -1e300; continue; }
        double dot = 0.0;
        for (size_t j = 0; j < d; ++j) dot += q0[j] * k0[i * d + j];
        const double l = dot * inv_sd + log(masses[i]);
        logits[i] = l;
        if (l > max_l) max_l = l;
    }
    double denom = 0.0;
    for (size_t i = 0; i < n_slots; ++i) {
        if (masses[i] <= 0.0) { logits[i] = 0.0; continue; }
        const double df = logits[i] - max_l;
        const double w = exp(df > -40.0 ? df : -40.0);
        logits[i] = w;
        denom += w;
    }
    if (denom > 0.0) {
        const double inv_d = 1.0 / denom;
        for (size_t i = 0; i < n_slots; ++i) {
            const double p = logits[i] * inv_d;
            if (p == 0.0) continue;
            for (size_t j = 0; j < d; ++j) out[j] += p * v[i * d + j];
        }
    }
    free(logits);
}

void strata_oracle_cayley_rotate_f64(double* x0, double* x1, double t) {
    const double denom = 1.0 + t * t;
    const double c = (1.0 - t * t) / denom;
    const double s = (2.0 * t) / denom;
    const double a = *x0, b = *x1;
    *x0 = a * c - b * s;
    *x1 = a * s + b * c;
}
