#pragma once
#include "fp64_gguf.hpp"

// Values are defined per scalar coordinate to avoid reusing the layout,
// vectorized loops, half conversions or reductions of the tested engines.
#if defined(__CUDACC__)
#define AUDIT_HD __host__ __device__ __forceinline__
#else
#define AUDIT_HD inline
#endif
namespace muse_audit {
constexpr u32 grid[512] = {
#include "fp64_iq3_grid.inc"
};
constexpr int iq4[16] = {
#include "fp64_iq4_levels.inc"
};
#ifdef __CUDACC__
__device__ __constant__ u32 gpu_grid[512];
__device__ __constant__ int gpu_iq4[16];
#endif

AUDIT_HD unsigned word(const byte* b) { return unsigned(b[0]) | (unsigned(b[1]) << 8); }
AUDIT_HD double binary64(u64 bits) {
#ifdef __CUDA_ARCH__
    return __longlong_as_double(static_cast<long long>(bits));
#else
    return std::bit_cast<double>(bits);
#endif
}
AUDIT_HD double half_scale(const byte* b) {
    const auto h = word(b);
    const auto e = (h >> 10) & 31;
    if (e == 31) return binary64(0x7ff8000000000000ull); // rejected by the finite check
    const double m = double((h & 1023) + (e ? 1024 : 0));
    const double fact = binary64(u64((e ? e : 1) + 998) << 52);
    return (h & 32768 ? -m : m) * fact;
}
AUDIT_HD int scale6(const byte* p, int g, int minimum) {
    const unsigned x = p[(g & 3) + minimum * 4];
    if (g < 4) return x & 63;
    return int(((p[g+4] >> (minimum * 4)) & 15) + ((x >> 6) << 4));
}
AUDIT_HD double scalar(u32 id, const byte* b, int i) {
    const int g = i >> 5, j = i & 31;
    switch (id) {
    case 0:
    case 30: {
        const unsigned raw = id == 30 ? word(b) << 16 : word(b) | (word(b + 2) << 16);
#ifdef __CUDA_ARCH__
        return double(__uint_as_float(raw));
#else
        return double(std::bit_cast<float>(raw));
#endif
    }
    case 6: {
        const int nibble = (b[6 + (j % 16)] >> (4 * (j / 16))) & 15;
        const int high = (b[2 + j/8] >> (j%8)) & 1;
        return half_scale(b) * (nibble + high*16 - 16);
    }
    case 8:
        return half_scale(b) * (int(b[2 + j] ^ 128) - 128);
    case 12:
    case 13: {
        const int at = (id == 13 ? 48 : 16) + 32 * (g >> 1) + j;
        int code = (b[at] >> (4 * (g & 1))) & 15;
        if (id == 13) code += ((b[16+j] >> g) & 1) << 4;
        const int m = scale6(b+4,g,1), s = scale6(b+4,g,0);
        return half_scale(b) * (s * code) - half_scale(b+2) * m;
    }
    case 14: {
        const int bank = i >> 7;
        const int lo = (b[bank*64 + (i & 63)] >> ((i & 64) ? 4 : 0)) & 15;
        const int hi = (b[128 + bank*32 + j] >> (2*(g & 3))) & 3;
        const int s = int(b[192 + (i >> 4)] ^ 128) - 128;
        return half_scale(b+208) * (s * (lo + 16*hi - 32));
    }
    case 21: {
        const auto q = (i >> 2);
        const auto index = b[2+q] + (((b[66+g] >> (q & 7)) & 1) << 8);
#ifdef __CUDA_ARCH__
        const auto pattern = gpu_grid[index];
#else
        const auto pattern = grid[index];
#endif
        const int a = int((pattern >> ((i & 3)*8)) & 255);
        const int signed_value = b[74+(i>>3)] & (1 << (i & 7)) ? -a : a;
        const int s = (b[106+(g>>1)] >> ((g & 1)*4)) & 15;
        return half_scale(b) * ((2*s + 1) * signed_value);
    }
    case 23: {
        const int hi = (word(b+2) >> (2*g)) & 3;
        const int lo = (b[4+(g>>1)] >> (4*(g & 1))) & 15;
        const int index = (b[8+16*g+(j&15)] >> (j >= 16 ? 4 : 0)) & 15;
#ifdef __CUDA_ARCH__
        const int a = gpu_iq4[index];
#else
        const int a = iq4[index];
#endif
        return half_scale(b) * ((hi * 16 + lo - 32) * a);
    }
    default: return binary64(0x7ff8000000000000ull);
    }
}
inline double at(const Format& t, const byte* row, size_t i) {
    const double v = scalar(t.id,row + i/t.width*t.bytes,int(i%t.width));
    check(std::isfinite(v), "non-finite stored value");
    return v;
}
} // namespace muse_audit
#undef AUDIT_HD
