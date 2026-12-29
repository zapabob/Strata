// Private C11/CUDA codec for stored scalar values. These primitives do not
// implement the activation rotations of folded expert or projection matrices.
#pragma once
#include "universal_cpu_isa.h"
#include <math.h>

// CMake builds require the validated table. Legacy direct compiles can still
// use all other formats when the generated include is absent.
#ifndef STRATA_UQ_TRELLIS
#if defined(__has_include)
#if __has_include("uq_trellis_f16.inc")
#define STRATA_UQ_TRELLIS 1
#endif
#endif
#ifndef STRATA_UQ_TRELLIS
#define STRATA_UQ_TRELLIS 0
#endif
#endif

// One geometry for C row checks and host-side kernel admission. Standalone
// CUDA codec builds need no additional link-time dependency on the CPU runner.
static inline int strata_uq_layout(int qtype, int* block_elems, int* block_bytes) {
    int e = 0, b = 0;
    switch (qtype) {
    case STRATA_QTYPE_F32:     e = 1;   b = 4;   break;
    case STRATA_QTYPE_F16:     e = 1;   b = 2;   break;
    case STRATA_QTYPE_BF16:    e = 1;   b = 2;   break;
    case STRATA_QTYPE_Q4_0:    e = 32;  b = 18;  break;
    case STRATA_QTYPE_Q4_1:    e = 32;  b = 20;  break;
    case STRATA_QTYPE_Q5_0:    e = 32;  b = 22;  break;
    case STRATA_QTYPE_Q5_1:    e = 32;  b = 24;  break;
    case STRATA_QTYPE_Q8_0:    e = 32;  b = 34;  break;
    case STRATA_QTYPE_Q2_K:    e = 256; b = 84;  break;
    case STRATA_QTYPE_Q3_K:    e = 256; b = 110; break;
    case STRATA_QTYPE_Q4_K:    e = 256; b = 144; break;
    case STRATA_QTYPE_Q5_K:    e = 256; b = 176; break;
    case STRATA_QTYPE_Q6_K:    e = 256; b = 210; break;
    case STRATA_QTYPE_IQ2_XXS: e = 256; b = 66;  break;
    case STRATA_QTYPE_IQ2_XS:  e = 256; b = 74;  break;
    case STRATA_QTYPE_IQ3_XXS: e = 256; b = 98;  break;
    case STRATA_QTYPE_IQ1_S:   e = 256; b = 50;  break;
    case STRATA_QTYPE_IQ4_NL:  e = 32;  b = 18;  break;
    case STRATA_QTYPE_IQ3_S:   e = 256; b = 110; break;
    case STRATA_QTYPE_IQ2_S:   e = 256; b = 82;  break;
    case STRATA_QTYPE_IQ4_XS:  e = 256; b = 136; break;
    case STRATA_QTYPE_IQ1_M:   e = 256; b = 56;  break;
    case STRATA_QTYPE_TQ1_0:   e = 256; b = 54;  break;
    case STRATA_QTYPE_TQ2_0:   e = 256; b = 66;  break;
    case STRATA_QTYPE_MXFP4:   e = 32;  b = 17;  break;
    case STRATA_QTYPE_NVFP4:   e = 64;  b = 36;  break;
    case STRATA_QTYPE_Q2_0:    e = 64;  b = 18;  break;
    case STRATA_QTYPE_F8_E4M3: e = 1;   b = 1;   break;
    case STRATA_QTYPE_Q1_0:    e = 128; b = 18;  break;
    case STRATA_QTYPE_PQ2_0:   e = 128; b = 34;  break;
    case STRATA_QTYPE_PTQ1_0:  e = 128; b = 28;  break;
#if STRATA_UQ_TRELLIS
    case STRATA_QTYPE_TQ2_T:   e = 128; b = 34;  break;
    case STRATA_QTYPE_TQK6:    e = 128; b = 26;  break;
    case STRATA_QTYPE_TQK7:    e = 128; b = 30;  break;
    case STRATA_QTYPE_TQP5:    e = 128; b = 42;  break;
    case STRATA_QTYPE_TQP6:    e = 128; b = 50;  break;
    case STRATA_QTYPE_TQP7:    e = 128; b = 58;  break;
#endif
    default: return 0;
    }
    if (block_elems) *block_elems = e;
    if (block_bytes) *block_bytes = b;
    return 1;
}

#ifdef __CUDACC__
#include <cuda_fp16.h>
#define STRATA_UQ_LOCAL static __device__ __forceinline__
STRATA_UQ_LOCAL float strata_uq_half(uint16_t bits) {
    return __half2float(__ushort_as_half(bits));
}
#else
#define STRATA_UQ_LOCAL static inline
STRATA_UQ_LOCAL float strata_uq_half(uint16_t bits) { return strata_fp16_to_f32_c(bits); }
#endif

// Signed E4M3FN: both 0x7f and 0xff encode NaN, not a large finite value.
// Every other magnitude is an integer multiple of 2^-9, including subnormals.
STRATA_UQ_LOCAL float strata_uq_e4m3(uint8_t code) {
    if ((code & 127u) == 127u) return NAN;
    const unsigned e = (code >> 3) & 15u, m = code & 7u;
    const unsigned fixed = e ? ((8u + m) << (e - 1u)) : m;
    return (float)fixed * ((code & 128u) ? -1.0f / 512.0f : 1.0f / 512.0f);
}

// PTQ1 has 16 and 8 columns of five trits, then two columns of four.
// The byte is a binary fraction. Taking the integer part before reducing
// modulo three would pick a different trit if the plane were off by one.
STRATA_UQ_LOCAL int strata_uq_ptq1(const uint8_t* block, int i) {
    const int first = i < 80 ? 0 : (i < 120 ? 80 : 120);
    const int span = first == 0 ? 16 : (first == 80 ? 8 : 2);
    const int column = first / 5 + (i - first) % span;
    const int plane = (i - first) / span;
    const int factor = plane == 0 ? 1 : plane == 1 ? 3 : plane == 2 ? 9 : plane == 3 ? 27 : 81;
    const uint8_t fraction = (uint8_t)(block[column] * factor);
    return ((3 * (int)fraction) >> 8) - 1;
}

#if STRATA_UQ_TRELLIS
#ifdef __CUDACC__
static __device__ const uint16_t strata_uq_points[] = {
#else
static const uint16_t strata_uq_points[] = {
#endif
#include "uq_trellis_f16.inc"
};
#ifdef __cplusplus
static_assert(sizeof(strata_uq_points) == 8192, "expected 2048 binary16 pairs");
#else
_Static_assert(sizeof(strata_uq_points) == 8192, "expected 2048 binary16 pairs");
#endif

// A step selects points using a 15-bit state. K=8 packs adjacent bytes in
// reverse order. The other formats wrap a little-endian window within the
// current block, including at the last physical byte of the final block.
STRATA_UQ_LOCAL uint32_t strata_uq_state(const uint8_t* stream, int bytes, int steps, int t) {
    if (bytes == 32) {
        return (((uint32_t)stream[(t + 31) & 31] << 8) | stream[t]) & 0x7fffu;
    }
    const int off = (steps - 1 - t) * (bytes * 8 / steps);
    const int first = off >> 3;
    const int second = first + 1 == bytes ? 0 : first + 1;
    const int third = second + 1 == bytes ? 0 : second + 1;
    const uint32_t word = stream[first] | ((uint32_t)stream[second] << 8) | ((uint32_t)stream[third] << 16);
    return (word >> (off & 7)) & 0x7fffu;
}

STRATA_UQ_LOCAL void strata_uq_pair(uint32_t index, float d, float* out) {
    out[0] = d * strata_uq_half(strata_uq_points[2 * index]);
    out[1] = d * strata_uq_half(strata_uq_points[2 * index + 1]);
}

STRATA_UQ_LOCAL void strata_uq_trellis(const uint8_t* stream, int bytes, float d, int lane, float* out) {
    // Gyro-L encodes two weights per step. Gyro-S/M pack two pairs in one step.
    const int steps = bytes > 32 ? 64 : 32;
    const int first = steps == 64 ? 2 * lane : lane;
    const uint32_t mix = 0x9e3779b1u;
    const uint32_t hash = strata_uq_state(stream, bytes, steps, first) * mix;
    const uint32_t next = steps == 64 ? strata_uq_state(stream, bytes, steps, first + 1) * mix : hash;
    strata_uq_pair(hash >> 21, d, out);
    strata_uq_pair((next >> (steps == 64 ? 21 : 10)) & 2047u, d, out + 2);
}
#endif

// Call only for a validated 128-element block. Each lane owns four adjacent
// values and all byte addresses are relative to that one block.
STRATA_UQ_LOCAL void strata_uq_four(int type, const uint8_t* block, int bytes, int lane, float* out) {
    const uint8_t* s = type == STRATA_QTYPE_PTQ1_0 ? block + 26 : block;
    const float d = strata_uq_half((uint16_t)(s[0] | ((uint16_t)s[1] << 8)));
#if STRATA_UQ_TRELLIS
    if (type >= STRATA_QTYPE_TQ2_T) {
        strata_uq_trellis(block + 2, bytes - 2, d, lane, out);
        return;
    }
#else
    (void)bytes;
#endif
    if (type == STRATA_QTYPE_Q1_0) {
        const int signs = block[2 + lane / 2] >> (4 * (lane & 1));
        for (int j = 0; j < 4; ++j) out[j] = (signs & (1 << j)) ? d : -d;
    } else if (type == STRATA_QTYPE_PQ2_0) {
        const int packed = block[2 + lane];
        for (int j = 0; j < 4; ++j) out[j] = d * (float)(((packed >> (2 * j)) & 3) - 1);
    } else {
        for (int j = 0; j < 4; ++j) out[j] = d * (float)strata_uq_ptq1(block, 4 * lane + j);
    }
}

#undef STRATA_UQ_LOCAL
