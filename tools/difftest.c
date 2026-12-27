// Runs every recompiled function in two builds of the generated code (plain and POPTB_LOCALS) on the same random
// state and compares registers, memory, the x87 stack and all outgoing calls. Windows host. See tools/difftest.sh
#include "cpu.h"
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <setjmp.h>
uint8_t *MEM;
typedef struct { uint32_t addr; gfn fn; } FnEntry;
extern const FnEntry old_table[], new_table[]; extern const int old_len, new_len;
volatile int gil_contended = 1;
static void *jb[5]; static int yields, ncalls, why; static uint64_t callhash, deadline; static uint32_t seed;
static uint32_t h32(uint32_t x) { x ^= x >> 16; x *= 0x7feb352d; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16; return x; }
static uint8_t *img; static uint32_t img_size;
#define MAXP 4096
static uint32_t pages[MAXP]; static int npages;
static uint32_t word_at(uint32_t a) {
    uint32_t h = h32(a + seed * 0x9E3779B9u), k = h >> 24;
    if (k < 90) return h & 0xff;
    if (k < 170) return 0x01000000 + (h & 0x3fffc);
    if (k < 190) return 0;
    if (k < 215) { float f = (float)((int)(h & 0xffff) - 32768) / 64.f; uint32_t u; memcpy(&u, &f, 4); return u; }
    if (k < 235) return (uint32_t)((int)(h & 0xffff) - 32768);
    return h * 2654435761u;
}
static void fill(uint32_t p) {
    if (p >= 0x400000 && p < 0x400000 + img_size) {
        memcpy(MEM + p, img + (p - 0x400000), 4096);
        if (p < 0x880000 || p >= 0x986000) return;   // code, constants and the jump tables of the assembly parts as they are; data half random
        for (int i = 0; i < 4096; i += 4) if (h32(p + i + seed * 77) & 1) *(uint32_t *)(MEM + p + i) = word_at(p + i);
        return;
    }
    for (int i = 0; i < 4096; i += 4) *(uint32_t *)(MEM + p + i) = word_at(p + i);
}
static void stop(int w) { why = w; __builtin_longjmp(jb, 1); }
static void many_pages(void) { stop(4); }
static LONG CALLBACK veh(EXCEPTION_POINTERS *e) {
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION) return EXCEPTION_CONTINUE_SEARCH;
    uint64_t a = e->ExceptionRecord->ExceptionInformation[1] - (uint64_t)MEM;
    if (npages >= MAXP) { e->ContextRecord->Rsp = (e->ContextRecord->Rsp & ~15ull) - 8 - 256; e->ContextRecord->Rip = (DWORD64)many_pages; return EXCEPTION_CONTINUE_EXECUTION; }
    if (a >= 0x100010000ull) { fprintf(stderr, "wild %llx pages %d\n", (unsigned long long)a, npages); return EXCEPTION_CONTINUE_SEARCH; }
    uint32_t p = (uint32_t)(a & ~0xfffull);
    if (!VirtualAlloc(MEM + (a & ~0xfffull), 4096, MEM_COMMIT, PAGE_READWRITE)) return EXCEPTION_CONTINUE_SEARCH;
    if (a < 0x100000000ull) { fill(p); pages[npages++] = p; }
    return EXCEPTION_CONTINUE_EXECUTION;
}
void gil_yield(void) { if (++yields > 3000) stop(1); }
void div_trap(CPU *R, uint32_t e) { stop(2); }
void rt_trap(CPU *R, uint32_t e, const char *w) { stop(3); }
void rt_cpuid(CPU *R) { R->eax = R->ebx = R->ecx = R->edx = 0; }
uint64_t rt_rdtsc(void) { return 12345; }
void hook_enter(CPU *R, uint32_t f) {} void hook_leave(CPU *R, uint32_t f) {} int trace_on; void trace_rec(CPU *R, uint32_t a) {}
static struct { uint32_t a; int n; } net[4096]; static int nnet;   // x87 stack effect of the functions
#define LOGN 3000
static struct { uint32_t v[9], top; double d; } clog[2][LOGN]; static int which;
static int netof(uint32_t t) { for (int i = 0; i < nnet; i++) if (net[i].a == t) return net[i].n; return 0; }
void xcall(CPU *R, uint32_t t) {
    if (++ncalls > 3000) stop(1);
    int n = netof(t); double x = n > 0 ? ST(0) : 0;   // only x87 arguments count, the rest of the stack is empty in the real program
    uint64_t h = callhash; uint32_t v[9] = {t, R->eax, R->ecx, R->edx, R->ebx, R->esp, R->ebp, R->esi, R->edi};
    for (int i = 0; i < 9; i++) h = (h ^ v[i]) * 0x100000001b3ull;
    if (ncalls <= LOGN) memcpy(clog[which][ncalls - 1].v, v, sizeof v), clog[which][ncalls - 1].d = x, clog[which][ncalls - 1].top = R->ftop;
    uint64_t d; memcpy(&d, &x, 8); if (x == x) h = (h ^ d) * 0x100000001b3ull;
    callhash = h;
    uint32_t r = h32((uint32_t)h);
    R->eax = r & 1 ? 0 : r & 2 ? (r >> 8 & 0xff) : 0x01000000 + (r >> 8 & 0x3fffc); R->ecx = r; R->edx = r * 7;
    R->esp += 4;
    R->ftop = (R->ftop + n) & 7;
    if (n < 0) ST(0) = (double)(r >> 8) / 3;
}
void dispatch(CPU *R, uint32_t t) { xcall(R, t); }
static uint32_t rdn(uint32_t a, int s) { return s == 1 ? rd8(a) : s == 2 ? rd16(a) : rd32(a); }
static void wrn(uint32_t a, int s, uint32_t v) { if (s == 1) wr8(a, v); else if (s == 2) wr16(a, v); else wr32(a, v); }
static void subf(CPU *R, int sz, uint32_t a, uint32_t b) { R->cc_op = CCOP(CC_SUB, sz); R->cc_a = a; R->cc_b = b; R->cc_res = a - b; }
#define LIM if (rep) R->ecx &= 0xfff
void rep_movs(CPU *R, int sz, int rep) { int d = R->df ? -sz : sz; LIM; for (uint32_t n = rep ? R->ecx : 1; n; n--) { wrn(R->edi, sz, rdn(R->esi, sz)); R->esi += d; R->edi += d; } if (rep) R->ecx = 0; }
void rep_stos(CPU *R, int sz, int rep) { int d = R->df ? -sz : sz; LIM; for (uint32_t n = rep ? R->ecx : 1; n; n--) { wrn(R->edi, sz, R->eax); R->edi += d; } if (rep) R->ecx = 0; }
void do_lods(CPU *R, int sz) { int d = R->df ? -sz : sz; uint32_t v = rdn(R->esi, sz); R->eax = sz == 1 ? (R->eax & ~0xffu) | v : sz == 2 ? (R->eax & ~0xffffu) | v : v; R->esi += d; }
void rep_scas(CPU *R, int sz, int rep) { int d = R->df ? -sz : sz; uint32_t v = sz == 1 ? R->eax & 0xff : sz == 2 ? R->eax & 0xffff : R->eax; LIM;
    for (uint32_t n = rep ? R->ecx : 1; n; n--) { uint32_t x = rdn(R->edi, sz); R->edi += d; if (rep) R->ecx--; subf(R, sz, v, x); if (rep && (rep == 1) == (v != x)) break; } }
void rep_cmps(CPU *R, int sz, int rep) { int d = R->df ? -sz : sz; LIM;
    for (uint32_t n = rep ? R->ecx : 1; n; n--) { uint32_t x = rdn(R->esi, sz), y = rdn(R->edi, sz); R->esi += d; R->edi += d; if (rep) R->ecx--; subf(R, sz, x, y); if (rep && (rep == 1) == (x != y)) break; } }

typedef struct { CPU c; int why, np; uint64_t calls, mem; double st[3]; } Res;
static void run(gfn fn, uint32_t s, Res *o) {
    static CPU cpu; CPU *R = &cpu;
    memset(R, 0, sizeof *R); seed = s;
    for (int i = 0; i < npages; i++) fill(pages[i]);
    VirtualFree(MEM + 0x100000000ull, 0x10000, MEM_DECOMMIT);   // accesses that run over the end
    yields = ncalls = 0; callhash = 1; why = 0;
    uint32_t *r = &R->eax;
    for (int i = 0; i < 8; i++) { uint32_t h = h32(s * 31 + i); r[i] = h & 1 ? 0x01000000 + (h >> 8 & 0x3fffc) : h & 2 ? h >> 16 & 0xff : h; }
    R->esp = 0x00300000; R->fcw = 0x27f; R->ftop = s & 7; R->fs_base = 0x00200000;
    for (int i = 0; i < 8; i++) R->st[i] = (double)(int)h32(s * 97 + i) / 65536;
    if (!__builtin_setjmp(jb)) fn(R);
    o->c = *R; o->why = why; o->calls = callhash; o->np = npages;
    for (int i = 0; i < 3; i++) o->st[i] = ST(i);
}
static uint64_t memhash(void) {
    uint64_t t = 0;
    for (int i = 0; i < npages; i++) { uint64_t h = pages[i]; uint64_t *q = (uint64_t *)(MEM + pages[i]); for (int k = 0; k < 512; k++) h = (h ^ q[k]) * 0x100000001b3ull ^ (h >> 29); t += h; }
    return t;
}
int main(int argc, char **argv) {
    int part = atoi(argv[2]), parts = atoi(argv[3]), states = atoi(argv[4]);
    FILE *f = fopen(argv[1], "rb"); static uint8_t b[8 << 20]; fread(b, 1, sizeof b, f); fclose(f);
    uint32_t pe = *(uint32_t *)(b + 0x3c); uint8_t *opt = b + pe + 24, *sec = opt + *(uint16_t *)(b + pe + 20);
    img_size = (*(uint32_t *)(opt + 56) + 4095) & ~4095u; img = calloc(1, img_size);
    for (int i = 0; i < *(uint16_t *)(b + pe + 6); i++, sec += 40) { uint32_t v = *(uint32_t *)(sec + 8), z = *(uint32_t *)(sec + 16); memcpy(img + *(uint32_t *)(sec + 12), b + *(uint32_t *)(sec + 20), v && v < z ? v : z); }
    MEM = VirtualAlloc(NULL, 0x100010000ull, MEM_RESERVE, PAGE_READWRITE);
    AddVectoredExceptionHandler(1, veh);
    if ((f = fopen(argv[5], "r"))) { while (fscanf(f, "%x %d", &net[nnet].a, &net[nnet].n) == 2) nnet++; fclose(f); }
    int bad = 0, badf = 0, total = 0, full = 0, nf = 0;
    uint32_t only = getenv("DT_ONLY") ? strtoul(getenv("DT_ONLY"), 0, 16) : 0;
    for (int i = part; i < old_len; i += parts) {
        if (only && old_table[i].addr != only) continue;
        int fb = 0, anyfull = 0; nf++; if (getenv("DT_VERBOSE")) { printf("run f_%x\n", old_table[i].addr); fflush(stdout); }
        for (int s = 0; s < states; s++) {
            uint32_t sd = h32(old_table[i].addr * 13 + s) & 0xffffff; Res a, c;
            // the pages of the previous state go away
            for (int k = 0; k < npages; k++) VirtualFree(MEM + pages[k], 4096, MEM_DECOMMIT);
            npages = 0;
            which = 0; run(old_table[i].fn, sd, &a); a.mem = memhash(); int np = npages;
            int nc = ncalls; which = 1; run(new_table[i].fn, sd, &c); c.mem = memhash();
            if (getenv("DT_SELF")) { Res z; run(old_table[i].fn, sd, &z); z.mem = memhash(); if (z.mem != a.mem || z.calls != a.calls) printf("SELF f_%x state %d: the old build differs from itself\n", old_table[i].addr, s); }
            total++; if (!a.why) { full++; anyfull = 1; }
            const char *w = NULL;
            if (a.why != c.why) w = "exit"; else if (np != npages) w = "pages"; else if (a.mem != c.mem) w = "memory"; else if (a.calls != c.calls) w = "calls";
            else if (!a.why) {
                if (memcmp(&a.c.eax, &c.c.eax, 32)) w = "registers"; else if (a.c.ftop != c.c.ftop) w = "ftop"; else if (a.c.fcw != c.c.fcw || a.c.df != c.c.df) w = "fcw/df";
                else for (int k = 0; k < 3 && k < -netof(old_table[i].addr); k++) if (memcmp(&a.st[k], &c.st[k], 8) && !(a.st[k] != a.st[k] && c.st[k] != c.st[k])) w = "x87";
            }
            if (w && getenv("DT_VERBOSE")) { static uint8_t sv[MAXP][4096]; int n2 = npages; uint32_t pg[MAXP]; memcpy(pg, pages, sizeof pg); for (int k = 0; k < n2; k++) memcpy(sv[k], MEM + pg[k], 4096); run(old_table[i].fn, sd, &a);
                for (int k = 0, z = 0; k < n2 && z < 12; k++) for (int j = 0; j < 4096 && z < 12; j += 4) if (*(uint32_t *)(sv[k] + j) != *(uint32_t *)(MEM + pg[k] + j)) printf("  mem %x: old %x new %x\n", pg[k] + j, *(uint32_t *)(MEM + pg[k] + j), *(uint32_t *)(sv[k] + j)), z++; }
            if (w) { bad++; if (!fb++) printf("FAIL f_%x state %d: %s (exit %d/%d)\n", old_table[i].addr, s, w, a.why, c.why);
                if (w && fb == 1) for (int k = 0; k < nc && k < LOGN; k++) if (memcmp(&clog[0][k], &clog[1][k], sizeof clog[0][k])) {
                    for (int q = 0; q < 2; q++) { printf("  call %d:", k); for (int j = 0; j < 9; j++) printf(" %x", clog[q][k].v[j]); printf(" top %u st0 %.17g\n", clog[q][k].top, clog[q][k].d); }
                    break; } }
        }
        badf += !!fb; if (!anyfull) printf("never finishes: f_%x\n", old_table[i].addr);
        fflush(stdout);
    }
    printf("SUM functions %d failing %d runs %d finished %d different %d\n", nf, badf, total, full, bad);
    return bad != 0;
}
