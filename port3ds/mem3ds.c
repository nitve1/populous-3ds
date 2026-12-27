// Guest memory on the 3DS: guest addresses are real addresses (POPTB_FLAT). The exe, moved with its own relocation
// table, sits at the very start of the heap area; the guest heap is the normal C heap behind it.
#include "../runtime/rt.h"
#include <malloc.h>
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

void mem_init_image(uint32_t size) {
    if (__ctru_heap != GUEST_IMAGE_BASE || size > IMAGE_ROOM) rt_fatal("the game image needs %lx, heap at %lx", (long)size, (long)__ctru_heap);
    memset((void *)GUEST_IMAGE_BASE, 0, size);
    // for tests in an emulator, whose program gets 96 MB: hog.txt takes away what an old 3DS does not have
    if (access("/3ds/populous/hog.txt", F_OK) == 0) { char *volatile h = malloc(32u << 20); fprintf(stderr, "[mem] test: 32 MB taken %s\n", h ? "away" : "NOT"); }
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
#define BIG (256u * 1024)
#define MAGIC_LINEAR 0x11AEA12Eu
static uint32_t *kept[6];
static void kept_free(void) { for (int i = 0; i < 6; i++) if (kept[i]) { free(kept[i]); kept[i] = NULL; } }
static uint32_t *block(uint32_t cap, int *lin, uint32_t *is) {      // is: what it holds in truth
    if (cap >= BIG) { int b = -1; for (int i = 0; i < 6; i++) if (kept[i] && kept[i][0] >= cap && kept[i][0] <= cap + cap / 8 && (b < 0 || kept[i][0] < kept[b][0])) b = i; if (b >= 0) { uint32_t *h = kept[b]; kept[b] = NULL; *is = h[0]; return h; } }
    uint32_t *h = memalign(16, cap + HDR); if (h) return h;
    if (cap >= BIG && linearSpaceFree() > cap + 512 * 1024 && (h = linearMemAlign(cap + HDR, 16))) { *lin = 1; fprintf(stderr, "[mem] %lu KB from the linear heap\n", (unsigned long)cap >> 10); return h; }
    kept_free(); h = memalign(16, cap + HDR); if (h) return h;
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
    if (h[0] >= 2048 * 1024) for (int i = 0; i < 6; i++) if (!kept[i]) { kept[i] = h; return; }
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
