// Host test of runtime/mp2.c: the game's own (recompiled) music decoder against the native one on the same file.
// args: popTB.exe file.SDT entry frames half(0/1) [out.raw: native, half rate without folding]. Build: tools/mp2test.sh
#include "cpu.h"
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
uint8_t *MEM; volatile int gil_contended; void gil_yield(void) {}
typedef struct { uint32_t addr; gfn fn; } FnEntry; extern const FnEntry old_table[]; extern const int old_len;
void div_trap(CPU *R, uint32_t e) { printf("div %x\n", e); exit(2); } void rt_trap(CPU *R, uint32_t e, const char *w) { printf("trap %x %s\n", e, w); exit(2); }
void rt_cpuid(CPU *R) {} uint64_t rt_rdtsc(void) { return 0; } void hook_enter(CPU *R, uint32_t f) {} void hook_leave(CPU *R, uint32_t f) {} int trace_on; void trace_rec(CPU *R, uint32_t a) {}
void rep_movs(CPU *R, int z, int rep) { uint32_t n = (rep ? R->ecx : 1) * z; memmove(MEM + R->edi, MEM + R->esi, n); R->esi += n; R->edi += n; if (rep) R->ecx = 0; }
void rep_stos(CPU *R, int z, int rep) { uint32_t n = rep ? R->ecx : 1; for (; n; n--, R->edi += z) memcpy(MEM + R->edi, &R->eax, z); if (rep) R->ecx = 0; }
void do_lods(CPU *R, int z) { exit(3); } void rep_scas(CPU *R, int z, int r) { exit(3); } void rep_cmps(CPU *R, int z, int r) { exit(3); }
static uint8_t *snd; static uint32_t len, at[2];
void dispatch(CPU *R, uint32_t t) {
    if (t == 0xf0000 || t == 0xf0010) {   // the source object: read(buf, n), seek(offset)
        int k = R->ecx != 0x2200000; uint32_t a = rd32(R->esp + 4), n = rd32(R->esp + 8);
        if (t == 0xf0010) { at[k] = a; R->eax = 0; R->esp += 8; return; }
        if (n > len - at[k]) n = len - at[k];
        memcpy(MEM + a, snd + at[k], n); at[k] += n; R->eax = n; R->esp += 12; return;
    }
    int l = 0, h = old_len - 1; while (l < h) { int m = (l + h) / 2; if (old_table[m].addr < t) l = m + 1; else h = m; }
    if (old_table[l].addr != t) { printf("no function %x\n", t); exit(2); }
    old_table[l].fn(R);
}
void xcall(CPU *R, uint32_t t) { dispatch(R, t); }
void mp2_frame(CPU *R, void (*orig)(CPU *)); extern int mp2_exact;
static void orig(CPU *R) { dispatch(R, 0x53f700); }
static CPU cpu;
static uint32_t call(uint32_t t, uint32_t ecx, int n, uint32_t a, uint32_t b) {
    CPU *R = &cpu; R->esp = 0x3000000; R->ecx = ecx; if (n > 1) PUSH(b); if (n) PUSH(a); PUSH(0);
    if (t) dispatch(R, t); else mp2_frame(R, orig);
    return R->eax;
}
int main(int c, char **v) {
    MEM = VirtualAlloc(NULL, 0x100000000ull, MEM_RESERVE, PAGE_READWRITE); VirtualAlloc(MEM, 0x3100000, MEM_COMMIT, PAGE_READWRITE);
    static uint8_t b[8 << 20]; FILE *f = fopen(v[1], "rb"); fread(b, 1, sizeof b, f); fclose(f);
    uint8_t *opt = b + *(uint32_t *)(b + 0x3c) + 24, *sec = opt + *(uint16_t *)(opt - 4);
    for (int i = 0; i < *(uint16_t *)(opt - 18); i++, sec += 40) { uint32_t a = *(uint32_t *)(sec + 8), z = *(uint32_t *)(sec + 16); memcpy(MEM + 0x400000 + *(uint32_t *)(sec + 12), b + *(uint32_t *)(sec + 20), a && a < z ? a : z); }
    f = fopen(v[2], "rb"); uint32_t off; fseek(f, 4 + 4 * atoi(v[3]), SEEK_SET); fread(&off, 4, 1, f); fseek(f, off, SEEK_SET);
    uint32_t hd[2]; fread(hd, 4, 2, f); fseek(f, off + hd[0], SEEK_SET); len = hd[1]; snd = malloc(len + 16); len = fread(snd, 1, len, f); fclose(f);
    cpu.fcw = 0x27f; call(0x53fe20, 0, 0, 0, 0); wr32(0x5b1b08, atoi(v[5]));
    uint32_t o[2] = {0x2000000, 0x2100000}, src[2] = {0x2200000, 0x2200100};
    wr32(0x2200200, 0xf0000); wr32(0x2200204, 0xf0010);
    for (int k = 0; k < 2; k++) { wr32(src[k], 0x2200200); call(0x53ea70, o[k], 0, 0, 0); wr32(o[k], 0x5712a0); if (call(0x53fb90, o[k], 2, src[k], len)) { printf("open failed\n"); return 2; } }
    int fr = atoi(v[4]), n = rd32(o[0] + 0x1200) / (atoi(v[5]) ? 4 : 2), maxd = 0, states = 0; double e = 0, p = 0; clock_t tg = 0, tn = 0;
    printf("channels %u, %u Hz, layer %u, frame %d samples\n", rd32(o[0] + 0x1c), rd32(o[0] + 0xc), rd32(o[0] + 4), n);
    mp2_exact = 1; int i;
    for (i = 0; i < fr; i++) {
        uint32_t ob[2] = {0x2300000, 0x2310000}, r[2];
        clock_t t0 = clock(); r[0] = call(0x53f700, o[0], 1, ob[0], 0); clock_t t1 = clock(); r[1] = call(0, o[1], 1, ob[1], 0); tg += t1 - t0; tn += clock() - t1;
        wr32(o[0] + 0x11f4, i + 1); wr32(o[1] + 0x11f4, i + 1);
        if (r[0] != r[1]) { printf("frame %d: returns %x and %x\n", i, r[0], r[1]); return 1; }
        static const int fld[] = {4, 8, 0x1c, 0xb0, 0xb4, 0x11c8, 0x11cc, 0x11d0, 0x11d4, 0x11d8, 0x11dc, 0x2404, 0x2406};
        for (int k = 0; k < 13; k++) if (fld[k] < 0x2404 ? rd32(o[0] + fld[k]) != rd32(o[1] + fld[k]) : rd16(o[0] + fld[k]) != rd16(o[1] + fld[k])) if (states++ < 5) printf("frame %d: field %x differs\n", i, fld[k]);
        if (r[0] == 0xffffffff) break;
        int16_t *a = (int16_t *)PTR(ob[0]), *q = (int16_t *)PTR(ob[1]);
        for (int k = 0; k < n; k++) { int d = abs(a[k] - q[k]); if (d > maxd) maxd = d; e += (double)d * d; p += (double)a[k] * a[k]; }
    }
    printf("%d frames, largest difference %d, rms signal %.1f error %.4f, fields different %d; game %.2f s, native %.2f s\n", i, maxd, sqrt(p / i / n), sqrt(e / i / n), states, (double)tg / CLOCKS_PER_SEC, (double)tn / CLOCKS_PER_SEC);
    if (c > 6) {
        at[1] = 0; if (call(0x53fb90, o[1], 2, src[1], len)) return 2; mp2_exact = 0; f = fopen(v[6], "wb"); clock_t t = clock();
        for (int j = 0; j < i; j++) { call(0, o[1], 1, 0x2310000, 0); wr32(o[1] + 0x11f4, j + 1); fwrite(PTR(0x2310000), 2, n, f); }
        printf("16 bands: %.2f s\n", (double)(clock() - t) / CLOCKS_PER_SEC); fclose(f);
    }
    return maxd > 1 || states;
}
