// Helpers for code generated with POPTB_LOCALS=1 (recomp/locals.py): guest registers are C locals named eax..edi, M is
// a local copy of MEM, C a CPU structure of which only the flags are used. Included by the generated code only.
#pragma once
#include "cpu.h"
#include "rt_ops.h"

typedef uint8_t __attribute__((may_alias)) volt8;
#ifdef POPTB_FLAT
#define G_(a) ((uint8_t *)(uint32_t)(a))
#else
#define G_(a) (M + (uint32_t)(a))
#endif
#define rd8(a) ((uint32_t)*(volt8 *)G_(a))
#define rd16(a) ((uint32_t)*(u16u *)(G_(a)))
#define rd32(a) ((uint32_t)*(u32u *)(G_(a)))
#define rd64(a) ((uint64_t)*(u64u *)(G_(a)))
#define wr8(a, v) (*(volt8 *)(G_(a)) = (uint8_t)(v))
#define wr16(a, v) (*(u16u *)(G_(a)) = (uint16_t)(v))
#define wr32(a, v) (*(u32u *)(G_(a)) = (uint32_t)(v))
#define wr64(a, v) (*(u64u *)(G_(a)) = (uint64_t)(v))
#ifdef __arm__   // vldr/vstr need aligned addresses (and rdf64 may be only 4-aligned): go through integer registers
static inline double rdf64_(const uint8_t *p) { union { uint32_t u[2]; double d; } v; v.u[0] = *(u32u *)p; v.u[1] = *(u32u *)(p + 4); return v.d; }
static inline void wrf64_(uint8_t *p, double d) { union { uint32_t u[2]; double d; } v; v.d = d; *(u32u *)p = v.u[0]; *(u32u *)(p + 4) = v.u[1]; }
#define rdf64(a) rdf64_(G_(a))
#define wrf64(a, v) wrf64_(G_(a), (v))
#else
#define rdf64(a) ((double)*(f64u *)(G_(a)))
#define wrf64(a, v) (*(f64u *)(G_(a)) = (double)(v))
#endif
#ifdef __arm__   // a float of unknown alignment is read byte by byte otherwise
static inline float rdf32_(const uint8_t *p) { union { uint32_t u; float f; } v; v.u = *(u32u *)p; return v.f; }
static inline void wrf32_(uint8_t *p, float f) { union { uint32_t u; float f; } v; v.f = f; *(u32u *)p = v.u; }
#define rdf32(a) rdf32_(G_(a))
#define wrf32(a, v) wrf32_(G_(a), (float)(v))
#else
#define rdf32(a) ((float)*(f32u *)(G_(a)))
#define wrf32(a, v) (*(f32u *)(G_(a)) = (float)(v))
#endif

#undef PUSH
#undef POP
#define PUSH(v) do { uint32_t v_ = (v); esp -= 4; wr32(esp, v_); } while (0)
#define POP() (esp += 4, rd32(esp - 4))

#define MOVS_(sz) do { if (sz == 1) wr8(edi, rd8(esi)); else if (sz == 2) wr16(edi, rd16(esi)); else wr32(edi, rd32(esi)); \
    uint32_t d_ = R->df ? -(uint32_t)sz : (uint32_t)sz; esi += d_; edi += d_; } while (0)
#define STOS_(sz) do { if (sz == 1) wr8(edi, eax); else if (sz == 2) wr16(edi, eax); else wr32(edi, eax); \
    edi += R->df ? -(uint32_t)sz : (uint32_t)sz; } while (0)
#define LODS_(sz) do { if (sz == 1) eax = (eax & ~0xffu) | rd8(esi); else if (sz == 2) eax = (eax & ~0xffffu) | rd16(esi); else eax = rd32(esi); \
    esi += R->df ? -(uint32_t)sz : (uint32_t)sz; } while (0)

// comparisons are kept as the two values; a following "test ah" becomes one comparison (locals.py)
#define fcom_v(p, q, x, y) do { fpt x_ = (fpt)(x), y_ = (fpt)(y); p = x_; q = y_; } while (0)
static inline uint32_t fsw_of(fpt x, fpt y) { return x < y ? 0x0100 : x == y ? 0x4000 : x > y ? 0 : 0x4500; }
#define FT41(x, y) ((x) > (y))        // C0 and C3 clear
#define FT01(x, y) ((x) >= (y))
#define FT40(x, y) (__builtin_islessgreater(x, y))
#define fcom_l(sw, x, y) do { fpt x_ = (fpt)(x), y_ = (fpt)(y); \
    sw = x_ < y_ ? 0x0100 : x_ == y_ ? 0x4000 : x_ > y_ ? 0 : 0x4500; } while (0)

// The game asks for 24-bit x87 precision in missions. Always computing in double is faster than rounding after every
// operation and only more exact; a networked game against the PC version would need the rounding (lockstep).
#undef FPR
#define FPR(x) ((fpt)(x))
#ifdef POPTB_F32
#define sqrt sqrtf
#define fabs fabsf
#define sin sinf
#define cos cosf
#define tan tanf
#define atan2 atan2f
#endif
#define fldcw_(v) (v)

static inline int64_t ftol_(fpt v) {
#ifdef POPTB_F32
    if (__builtin_expect(v > -2147483648.0f && v < 2147483648.0f, 1)) return (int32_t)v;
#endif
    if (__builtin_expect(v > -2147483648.0 && v < 2147483648.0, 1)) return (int32_t)v;
    if (!(v >= -9.2233720368547758e18 && v < 9.2233720368547758e18)) return INT64_MIN;
    return (int64_t)v;
}
static inline int64_t fist_(CPU *R, fpt v, int bits) {
#if defined __arm__ && defined POPTB_F32
    if (bits == 32 && __builtin_expect((R->fcw & 0xc00) == 0 && v > -2147483648.0f && v < 2147483648.0f, 1)) {
        float s; int32_t r;
        __asm__("vcvtr.s32.f32 %0, %1" : "=t"(s) : "t"(v));
        __asm__("vmov %0, %1" : "=r"(r) : "t"(s));
        return r;
    }
#elif defined __arm__
    if (bits == 32 && __builtin_expect((R->fcw & 0xc00) == 0 && v > -2147483648.0 && v < 2147483647.0, 1)) {
        float s; int32_t r;   // rounds to nearest, like the default control word
        __asm__("vcvtr.s32.f64 %0, %P1" : "=t"(s) : "w"(v));
        __asm__("vmov %0, %1" : "=r"(r) : "t"(s));
        return r;
    }
#endif
    return fist(R, v, bits);
}

// 64/32 division: no divide instruction on the ARM11, but the FPU has one. The quotient of doubles is off by one at most
static inline int idiv_(uint32_t lo, uint32_t hi, int32_t d, uint32_t *q, uint32_t *r) {
    double n = (double)(int32_t)hi * 4294967296.0 + (double)lo, x = n / (double)d;
    if (!(x > -2147483647.0 && x < 2147483647.0)) return 0;
    int32_t t = (int32_t)x;
    if ((int32_t)hi != ((int32_t)lo >> 31)) {   // more than 32 bits: n was rounded
        int64_t N = (int64_t)((uint64_t)hi << 32 | lo), m = N - (int64_t)t * d;
        int64_t ad = d < 0 ? -(int64_t)d : d;
        if (N >= 0) { if (m < 0) { t += d < 0 ? 1 : -1; m += ad; } else if (m >= ad) { t += d < 0 ? -1 : 1; m -= ad; } }
        else { if (m > 0) { t += d < 0 ? -1 : 1; m -= ad; } else if (m <= -ad) { t += d < 0 ? 1 : -1; m += ad; } }
        *q = (uint32_t)t; *r = (uint32_t)m;
        return 1;
    }
    *q = (uint32_t)t; *r = lo - (uint32_t)t * (uint32_t)d;
    return 1;
}
#define IDIV32(D, EIP) do { int32_t d_ = (int32_t)(D); if (__builtin_expect(!d_, 0)) div_trap(R, EIP); \
    if (__builtin_expect(!idiv_(eax, edx, d_, &eax, &edx), 0)) { int64_t n_ = (int64_t)((uint64_t)edx << 32 | eax); \
        if (d_ == -1) { eax = (uint32_t)(-(uint64_t)n_); edx = 0; } else { eax = (uint32_t)(n_ / d_); edx = (uint32_t)(n_ % d_); } } } while (0)
static inline uint32_t udiv_(uint32_t n, uint32_t d, uint32_t *r) {
    uint32_t q = (uint32_t)((double)n / (double)d); *r = n - q * d; return q;
}
#define DIV32(D, EIP) do { uint32_t d_ = (D); if (__builtin_expect(!d_, 0)) div_trap(R, EIP); \
    if (__builtin_expect(!edx, 1)) eax = udiv_(eax, d_, &edx); \
    else { uint64_t n_ = (uint64_t)edx << 32 | eax; eax = (uint32_t)(n_ / d_); edx = (uint32_t)(n_ % d_); } } while (0)
