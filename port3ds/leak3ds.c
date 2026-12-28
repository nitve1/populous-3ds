// -DLEAK, for tests: what is in the heap at the start of each run of the test version that was not there at the start of the one before
#ifdef LEAK
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
extern char *fake_heap_start;
void leak_look(void) {
    enum { N = 4096 }; static uint16_t a[N], b[N]; static int k; memcpy(b, a, sizeof a); memset(a, 0, sizeof a);
    uint8_t *p = (uint8_t *)(((uintptr_t)fake_heap_start + 7) & ~7u), *e = sbrk(0); uint32_t n = 0, big = 0;
    while (p + 16 < e) { uint32_t s = *(uint32_t *)(p + 4) & ~7u; if (s < 16 || p + s > e) { fprintf(stderr, "[leak] lost at %p size %lx\n", p, (unsigned long)s); break; }
        if (p + s + 8 <= e && *(uint32_t *)(p + s + 4) & 1) { n++; if (s / 8 < N) a[s / 8]++; else big++; } p += s; }
    fprintf(stderr, "[leak] %lu blocks, %lu big\n", (unsigned long)n, (unsigned long)big);
    if (k++) for (int i = 0; i < N; i++) { int d = a[i] - b[i]; if (d * i * 8 > 1500 || d * i * 8 < -1500) fprintf(stderr, "[leak] %d of %d bytes\n", d, i * 8); }
    if (k == 3) { int c24 = 0, c40 = 0; for (p = (uint8_t *)(((uintptr_t)fake_heap_start + 7) & ~7u); p + 16 < e; ) { uint32_t s = *(uint32_t *)(p + 4) & ~7u; if (s < 16) break; int used = p + s + 8 <= e && *(uint32_t *)(p + s + 4) & 1;
        if (used && ((s == 24 && ++c24 % 60 == 0) || (s == 40 && ++c40 % 60 == 0))) { uint32_t *w = (uint32_t *)(p + 8); fprintf(stderr, "[leak] %lu at %p:", (unsigned long)s, w); for (uint32_t i = 0; i < s / 4 - 2; i++) fprintf(stderr, " %08lx", (unsigned long)w[i]); fprintf(stderr, "\n"); } p += s; } }
}
#endif
