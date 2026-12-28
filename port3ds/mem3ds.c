// Guest memory on the 3DS: guest addresses are real addresses (POPTB_FLAT). The exe, moved with its own relocation
// table, sits at the very start of the heap area; the guest heap is the normal C heap behind it.
#include "../runtime/rt.h"
#include <malloc.h>
#include <stdio.h>
#include <unistd.h>
#include <stddef.h>

bool g_image_ready;
uint32_t g_heap_now, g_heap_peak;
uint32_t reserved_lo[8], reserved_hi[8];
int nreserved;

#include <3ds.h>
#ifdef POPTB_D3D
#define IMAGE_ROOM 0x950000u
#else
#define IMAGE_ROOM 0x5c0000u
#endif
extern u32 __ctru_heap; extern char *fake_heap_start;
void __real___system_allocateHeaps(void);
void __wrap___system_allocateHeaps(void) { __real___system_allocateHeaps(); fake_heap_start += IMAGE_ROOM; }

#define HDR 16u
#define MAGIC_USED 0xA110C8EDu
#define MAGIC_FREE 0xF4EEB10Cu
#define G(p) ((uint32_t)((uint8_t *)(p) - MEM))

// GSPGPU_FlushDataCache and DSP_FlushDataCache are requests to system processes, which live on the second core and get only what we leave of it: 12 ms a
// picture for 300 KB on the ordinary 3DS (2026-12-29), and the sound's process waited in the same queue. The kernel does it for us as well; it needs the
// permission in cia/populous.rsf. noflush.txt: as it was
Result __real_GSPGPU_FlushDataCache(const void *p, u32 n); Result __real_DSP_FlushDataCache(const void *p, u32 n);
static int own_flush = -1; uint32_t flush_n[2];
static int flush_own(const void *p, u32 n) {
    static const char *const mark = "/3ds/populous/flush.try";      // left behind if a system stops the program for the first call: then never again
    int first = own_flush < 0; if (first) { own_flush = access("/3ds/populous/noflush.txt", F_OK) != 0 && access(mark, F_OK) != 0; if (own_flush) { FILE *f = fopen(mark, "w"); if (f) fclose(f); } }
    if (!own_flush) return 0;
    Result r = svcFlushProcessDataCache(CUR_PROCESS_HANDLE, (u32)p, n); if (first) remove(mark); if (r != 0) { own_flush = 0; fprintf(stderr, "[flush] not allowed: %08lx\n", (unsigned long)r); return 0; }
    flush_n[0]++; return 1;
}
Result __wrap_GSPGPU_FlushDataCache(const void *p, u32 n) { return flush_own(p, n) ? 0 : __real_GSPGPU_FlushDataCache(p, n); }
Result __wrap_DSP_FlushDataCache(const void *p, u32 n) { return flush_own(p, n) ? 0 : __real_DSP_FlushDataCache(p, n); }
static unsigned hog_mb; uint32_t mem_region_mb(void) { return (osGetMemRegionSize(MEMREGION_APPLICATION) >> 20) - hog_mb; }
void mem_init_image(uint32_t size) {
    if (__ctru_heap != GUEST_IMAGE_BASE || size > IMAGE_ROOM) rt_fatal("the game image needs %lx, heap at %lx", (long)size, (long)__ctru_heap);
    memset((void *)GUEST_IMAGE_BASE, 0, size);
    // for tests in an emulator, whose program gets 96 MB: hog.txt takes away what an old 3DS does not have: 32 MB, or the number in it (24: as with 72 MB)
    FILE *f = fopen("/3ds/populous/hog.txt", "r"); if (f) { if (fscanf(f, "%u", &hog_mb) != 1) hog_mb = 32; fclose(f); char *volatile h = malloc(hog_mb << 20); fprintf(stderr, "[mem] test: %u MB taken %s\n", hog_mb, h ? "away" : "NOT"); }
}
void mem_init(void) {}

extern char *fake_heap_end; void *sbrk(ptrdiff_t);
uint32_t heap_left(void) { return (uint32_t)mallinfo().fordblks + (uint32_t)(fake_heap_end - (char *)sbrk(0)); }      // bytes, in pieces perhaps
static void account(int32_t d) {
    g_heap_now += d;
    if (g_heap_now > g_heap_peak) g_heap_peak = g_heap_now;
}
// The biggest blocks come and go with every level. On an old 3DS the heap is nearly full by then and in pieces: no 2.3 MB in a row
// were left for the map of the planets. So they are kept for the next of their size, and the linear heap helps out.
// When something else needs the room they go one by one, the smallest first: given away all at once, the 2.3 MB had no place after
// the next level (test on a console, 2026-12-28: 10.6 MB free, none of it large enough).
#define BIG (256u * 1024)
#define MAGIC_LINEAR 0x11AEA12Eu
#define NKEPT 12
#define KEEP (768u * 1024)
static uint32_t *kept[NKEPT]; static LightLock kept_lk = 1; static uint32_t kept_n;
void *__real_malloc(size_t); void *__real_calloc(size_t, size_t); void *__real_memalign(size_t, size_t); void *__real_realloc(void *, size_t);
static int kept_free(void) {
    LightLock_Lock(&kept_lk); int b = -1; for (int i = 0; i < NKEPT; i++) if (kept[i] && (b < 0 || kept[i][0] < kept[b][0])) b = i;
    uint32_t *p = b < 0 ? NULL : kept[b]; if (p) kept[b] = NULL; LightLock_Unlock(&kept_lk); if (p) { kept_n++; free(p); } return p != NULL;
}
// The rest of the program, on whatever core, may ask for what is kept too: while a level was read 55 KB were free beside megabytes of
// kept blocks, and textures came to nothing for lack of 60 bytes (2026-12-28)
void *__wrap_malloc(size_t n) { void *p; while (!(p = __real_malloc(n)) && n && kept_free()) {} return p; }
void *__wrap_calloc(size_t n, size_t k) { void *p; while (!(p = __real_calloc(n, k)) && n && k && kept_free()) {} return p; }
void *__wrap_memalign(size_t a, size_t n) { void *p; while (!(p = __real_memalign(a, n)) && n && kept_free()) {} return p; }
void *__wrap_realloc(void *o, size_t n) { void *p; while (!(p = __real_realloc(o, n)) && n && kept_free()) {} return p; }
// A map is being played, what it needs it has: only the biggest stays kept, the rest is free for whoever asks (the automatic saving looks at what is left)
void mem_settle(void) { for (int i = 0; i < NKEPT; i++) { LightLock_Lock(&kept_lk); uint32_t *p = kept[i]; if (p && p[0] < 2048 * 1024) kept[i] = NULL; else p = NULL; LightLock_Unlock(&kept_lk); if (p) free(p); } }
static uint32_t *block(uint32_t cap, int *lin, uint32_t *is) {      // is: what it holds in truth
    if (cap >= BIG) { LightLock_Lock(&kept_lk); int b = -1; for (int i = 0; i < NKEPT; i++) if (kept[i] && kept[i][0] >= cap && kept[i][0] <= cap + cap / 8 && (b < 0 || kept[i][0] < kept[b][0])) b = i; uint32_t *h = b >= 0 ? kept[b] : NULL; if (h) kept[b] = NULL; LightLock_Unlock(&kept_lk); if (h) { *is = h[0]; return h; } }
    uint32_t *h = __real_memalign(16, cap + HDR); if (h) return h;
    if (cap >= BIG && linearSpaceFree() > cap + 512 * 1024 && (h = linearMemAlign(cap + HDR, 16))) { *lin = 1; fprintf(stderr, "[mem] %lu KB from the linear heap\n", (unsigned long)cap >> 10); return h; }
    while (kept_free()) if ((h = __real_memalign(16, cap + HDR))) return h;
    if (linearSpaceFree() > cap + 256 * 1024 && (h = linearMemAlign(cap + HDR, 16))) *lin = 1;
    return h;
}
uint32_t gmalloc(uint32_t size) {
    uint32_t cap = (size + 15) & ~15u;
    if (!cap) cap = 16;
    int lin = 0; uint32_t *h = block(cap, &lin, &cap);
    if (!h) rt_fatal("out of memory: %u bytes (guest heap %u KB, %u KB left in pieces)", (unsigned)size, (unsigned)g_heap_now >> 10, (unsigned)heap_left() >> 10);
    h[0] = cap; h[1] = lin ? MAGIC_LINEAR : MAGIC_USED; h[2] = 0; h[3] = size;
    memset(h + 4, 0, cap);
    account((int32_t)(cap + HDR));
    if (size >= 256 * 1024) fprintf(stderr, "gmalloc %u KB (total %u KB)\n", (unsigned)size >> 10, (unsigned)g_heap_now >> 10);
    return G(h + 4);
}
void gfree(uint32_t p) {
    if (!p) return;
    uint32_t *h = (uint32_t *)PTR(p - HDR);
    int lin = h[1] == MAGIC_LINEAR;
    if (h[1] != MAGIC_USED && !lin) { WARN("invalid free 0x%x", (unsigned)p); return; }
    account(-(int32_t)(h[0] + HDR));
    h[1] = MAGIC_FREE;
    if (lin) { linearFree(h); return; }
    if (h[0] >= KEEP) { LightLock_Lock(&kept_lk); for (int i = 0; i < NKEPT; i++) if (!kept[i]) { kept[i] = h; LightLock_Unlock(&kept_lk); return; } LightLock_Unlock(&kept_lk); }
    free(h);
}
uint32_t gsize(uint32_t p) { return p ? rd32(p - HDR + 12) : 0; }
uint32_t grealloc(uint32_t p, uint32_t size) {
    if (!p) return gmalloc(size);
    if (size <= rd32(p - HDR)) { wr32(p - HDR + 12, size); return p; }
    uint32_t n = gmalloc(size);
    memcpy(PTR(n), PTR(p), rd32(p - HDR + 12));
    gfree(p);
    return n;
}

// VirtualAlloc: a reservation takes real memory at once; commits inside it return the same address
static struct { uint32_t base, size; void *host; } regs[64];
uint32_t vmalloc(uint32_t addr, uint32_t size) {
    if (addr) {
        for (int i = 0; i < 64; i++)
            if (regs[i].host && addr >= regs[i].base && addr - regs[i].base < regs[i].size) return addr;
        return 0;
    }
    size = (size + 0xfff) & ~0xfffu;
    for (int i = 0; i < 64; i++) if (!regs[i].host) {
        // 64 KB alignment is kept in guest terms, as VirtualAlloc promises
        uint8_t *raw = malloc(size + 0x10000);
        if (!raw) { WARN("VirtualAlloc %u KB failed", (unsigned)size >> 10); return 0; }
        uint32_t g = (G(raw) + 0xffff) & ~0xffffu;
        memset(PTR(g), 0, size);
        regs[i].base = g; regs[i].size = size; regs[i].host = raw;
        account((int32_t)size + 0x10000);
        fprintf(stderr, "VirtualAlloc %u KB\n", (unsigned)size >> 10);
        return g;
    }
    return 0;
}
void vfree(uint32_t addr, uint32_t type) {
    if (!(type & 0x8000)) return;   // MEM_DECOMMIT keeps the reservation
    for (int i = 0; i < 64; i++) if (regs[i].host && regs[i].base == addr) {
        account(-(int32_t)(regs[i].size + 0x10000));
        free(regs[i].host); regs[i].host = NULL;
        return;
    }
}
uint32_t gstrdup(const char *s) {
    uint32_t n = (uint32_t)strlen(s) + 1, p = gmalloc(n);
    memcpy(PTR(p), s, n);
    return p;
}
