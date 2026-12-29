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
// Separate, immutable codebooks for the reference. Only the numerical data
// is shared with the engine and every dictionary is digest-checked at build time.
#ifdef __CUDA_ARCH__
#define AUDIT_BOOK __device__ __constant__
#else
#define AUDIT_BOOK inline constexpr
#endif
AUDIT_BOOK u64 book2xxs[256] = {
#include "fp64_iq2xxs_grid.inc"
};
AUDIT_BOOK u64 book2xs[512] = {
#include "fp64_iq2xs_grid.inc"
};
AUDIT_BOOK u64 book2s[1024] = {
#include "fp64_iq2s_grid.inc"
};
AUDIT_BOOK u32 book3xxs[256] = {
#include "fp64_iq3xxs_grid.inc"
};
AUDIT_BOOK u64 book1[2048] = {
#include "fp64_iq1s_grid.inc"
};
AUDIT_BOOK std::uint16_t trellis_half[4096] = {
#include "fp64_tq_grid.inc"
};
#undef AUDIT_BOOK

AUDIT_HD double power2(int exponent) {
    return binary64(u64(exponent+1023) << 52);
}
AUDIT_HD int four(int x,int index) { return (x >> (4*(index&1))) & 15; }
AUDIT_HD int two(int x,int index) { return (x >> (2*(index&3))) & 3; }
AUDIT_HD double e4m3(int x) {
    if ((x&127)==127) return binary64(0x7ff8000000000000ull);
    const int e=(x>>3)&15;
    const double a=e ? (8+(x&7))*power2(e-10) : (x&7)*0x1p-9;
    return (x&128) ? -a : a;
}
AUDIT_HD double e2m1(int x) {
    const int e=(x>>1)&3;
    const double a=e ? (2+(x&1))*power2(e-2) : (x&1)*0.5;
    return (x&8) ? -a : a;
}
AUDIT_HD int sign7(int bits,int lane) {
    // Each seven-bit word defines an even-parity eight-bit sign mask.
    if (lane<7) return (bits&(1<<lane)) ? -1 : 1;
    bits ^= bits>>4; bits ^= bits>>2; bits ^= bits>>1;
    return (bits&1) ? -1 : 1;
}
AUDIT_HD int code8(u64 entry, int i) { return int((entry>>(8*(i&7)))&255); }
AUDIT_HD double iq_low(u32 id,const byte* b,int i) {
    const int g=i/32, v=i/8, lane=i%8;
    if (id==16 || id==18) {
        const byte* meta=b+(id==16 ? 6+8*g : 66+4*g);
        const auto bits=word(meta) | (word(meta+2)<<16);
        const int sg=sign7((bits>>(7*(v%4)))&127,lane);
        const int d=1+2*int(bits>>28);
        if (id==16)
            return half_scale(b)*(sg*d*code8(book2xxs[b[2+8*g+v%4]],i))*0.125;
        return half_scale(b)*(sg*d*code8(book3xxs[b[2+i/4]],i%4))*0.25;
    }
    if (id==17) {
        const int pair=word(b+2+2*v);
        const int d=1+2*four(b[66+g],i/16);
        return half_scale(b)*(d*sign7(pair>>9,lane)*code8(book2xs[pair&511],i))*0.125;
    }
    const int index=b[2+v]+256*two(b[66+g],v);
    const int d=1+2*four(b[74+g],i/16);
    const int sg=b[34+v]&(1<<lane) ? -1 : 1;
    return half_scale(b)*(sg*d*code8(book2s[index],i))*0.125;
}
AUDIT_HD double iq1(u32 id,const byte* b,int i) {
    const int v=i/8;
    int high,scale,signed_eighth,low;
    double base;
    if (id==19) {
        const int desc=word(b+34+2*(i/32));
        high=(desc>>(3*(v%4)))&7;
        low=b[2+v];
        scale=(desc>>12)&7;
        signed_eighth=(desc&32768) ? -1 : 1;
        base=half_scale(b);
    } else {
        // IQ1_M embeds the four nibbles of its global half scale in
        // the high bits of four independent groups of scale fields.
        const byte sc[] = {byte((b[49]>>4)|(b[51]&240)),byte((b[53]>>4)|(b[55]&240))};
        base=half_scale(sc);
        const int desc=four(b[32+v/2],v);
        high=desc&7;
        low=b[v];
        scale=(word(b+48+2*(i/64))>>(3*((i/16)%4)))&7;
        signed_eighth=(desc&8) ? -1 : 1;
    }
    const int q=(code8(book1[low+256*high],i)^128)-128;
    return base*((2*scale+1)*(8*q+signed_eighth))*0.125;
}
AUDIT_HD double trellis(u32 id,const byte* b,int i) {
    // Reconstruct one state from individual bits. Only the dictionary is
    // common data. No host rounding to int16 or activation transform here.
    const int lanes=id<147 ? 4 : 2;
    const int steps=128/lanes;
    const int k=id==144 ? 8 : id<147 ? int(id)-139 : int(id)-142;
    const int t=i/lanes;
    const byte* payload=b+2;
    unsigned state=0;
    for (int bit=0;bit<15;++bit) {
        const int q=id==144 ? (bit<8 ? t*8+bit : ((t+31)%32)*8+bit-8)
                            : ((steps-1-t)*k+bit)%(steps*k);
        state|=unsigned((payload[q/8]>>(q%8))&1)<<bit;
    }
    const u32 key=state*2654435761u;
    const auto pt=(key>>(21-11*((i%lanes)/2)))&2047;
    const unsigned raw=trellis_half[2*pt+i%2];
    const byte pair[]={byte(raw),byte(raw>>8)};
    return half_scale(b)*half_scale(pair);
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
    case 1: return half_scale(b);
    case 2: return half_scale(b)*(four(b[2+j%16],j/16)-8);
    case 3: return half_scale(b)*four(b[4+j%16],j/16)+half_scale(b+2);
    case 7: {
        const int code=four(b[8+j%16],j/16)+16*((b[4+j/8]>>(j%8))&1);
        return half_scale(b)*code+half_scale(b+2);
    }
    case 10: {
        const int x=two(b[16+32*(i/128)+j],g);
        const int desc=b[i/16];
        return half_scale(b+80)*((desc&15)*x)-half_scale(b+82)*(desc>>4);
    }
    case 11: {
        const int s=i/16;
        const int m=four(b[96+s%8],s/8)+16*two(b[104+s%4],s/4)-32;
        const int low=two(b[32+32*(i/128)+j],g);
        return half_scale(b+108)*(m*(low-((b[j]&(1<<g)) ? 0 : 4)));
    }
    case 16: case 17: case 18: case 22: return iq_low(id,b,i);
    case 19: case 29: return iq1(id,b,i);
    case 20: {
        const int code=four(b[2+j%16],j/16);
#ifdef __CUDA_ARCH__
        return half_scale(b)*gpu_iq4[code];
#else
        return half_scale(b)*iq4[code];
#endif
    }
    case 34: {
        // Trit k is the kth ternary fractional digit of the encoded byte / 256.
        const int base=i<160 ? 0 : i<240 ? 32 : 48;
        const int lanes=i<160 ? 32 : i<240 ? 16 : 4;
        const int local=i<160 ? i : i<240 ? i-160 : i-240;
        int digit=b[base+local%lanes];
        for (int k=0;k<=local/lanes;++k) digit*=3;
        return half_scale(b+52)*((digit/256)%3-1);
    }
    case 35: return half_scale(b+64)*(two(b[32*(i/128)+j],g)-1);
    case 39:
        if (b[0]==255) return binary64(0x7ff8000000000000ull);
        return power2(int(b[0])-127)*e2m1(four(b[1+j%16],j/16));
    case 40: {
        const int s=i/16;
        // NVFP4 carries a non-negative UE4M3 scale. A signed E4M3
        // payload is meaningful only for standalone FP8 coordinates.
        if (b[s]>=127) return binary64(0x7ff8000000000000ull);
        return e4m3(b[s])*e2m1(four(b[4+8*s+i%8],i/8));
    }
    case 42: return half_scale(b)*(two(b[2+i/4],i)-1);
    case 41: return half_scale(b)*((b[2+i/8]&(1<<(i%8))) ? 1 : -1);
    case 43: return e4m3(b[0]);
    case 142: return half_scale(b)*(two(b[2+i/4],i)-1);
    case 143: {
        const int base=i<80 ? 0 : i<120 ? 16 : 24;
        const int lanes=i<80 ? 16 : i<120 ? 8 : 2;
        const int local=i<80 ? i : i<120 ? i-80 : i-120;
        int digit=b[base+local%lanes];
        for (int k=0;k<=local/lanes;++k) digit*=3;
        return half_scale(b+26)*((digit/256)%3-1);
    }
    case 144: case 145: case 146: case 147: case 148: case 149: return trellis(id,b,i);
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
