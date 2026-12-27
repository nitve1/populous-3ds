// Checks the FPU based divisions of runtime/rt_locals.h against 64-bit integer ones.
#include "cpu.h"
#include <stdio.h>
uint8_t *MEM; volatile int gil_contended; void gil_yield(void) {} void div_trap(CPU *R, uint32_t e) {} int64_t fist(CPU *R, double v, int b) { return 0; }
#include "rt_locals.h"
static uint64_t s = 88172645463325252ull; static uint64_t rnd(void) { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s; }
static uint32_t val(void) { uint64_t r = rnd(); static const uint32_t e[] = {0, 1, 2, 0xffffffff, 0x80000000, 0x7fffffff, 0x80000001, 0xffff, 0x10000}; int k = r >> 60; r &= 0xffffffff; return k < 3 ? e[r % 9] : k < 7 ? (uint32_t)((int32_t)r >> (rnd() & 31)) : k < 10 ? r >> (rnd() & 31) : r; }
int main(void) {
    CPU cpu, *R = &cpu; long bad = 0, n = 60000000, wide = 0;
    for (long i = 0; i < n; i++) {
        uint32_t lo = val(), hi = val(), d = val(), k = rnd() & 3; if (!d) continue;
        if (k == 0) hi = (uint32_t)((int32_t)lo >> 31); else if (k == 1) hi = 0; else if (k == 2) { int64_t p = (int64_t)(int32_t)val() * (int32_t)d + (int32_t)(lo % (d >> 1 | 1)); lo = (uint32_t)p; hi = (uint32_t)(p >> 32); }
        uint32_t eax = lo, edx = hi; IDIV32(d, 0);
        int64_t N = (int64_t)((uint64_t)hi << 32 | lo); int32_t D = (int32_t)d; uint32_t q, r;
        if (D == -1) q = (uint32_t)(-(uint64_t)N), r = 0; else q = (uint32_t)(N / D), r = (uint32_t)(N % D);
        if (eax != q || edx != r) { if (bad++ < 8) printf("idiv %lld / %d: %x %x, should be %x %x\n", (long long)N, D, eax, edx, q, r); }
        eax = lo; edx = hi; DIV32(d, 0); uint64_t U = (uint64_t)hi << 32 | lo;
        if (eax != (uint32_t)(U / d) || edx != (uint32_t)(U % d)) { if (bad++ < 8) printf("div %llu / %u\n", (unsigned long long)U, d); }
        wide += hi != (uint32_t)((int32_t)lo >> 31);
    }
    printf("%ld divisions (%ld of more than 32 bits), wrong %ld\n", n, wide, bad); return bad != 0;
}
