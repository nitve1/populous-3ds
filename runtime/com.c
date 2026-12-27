// Fake COM objects: vtable in guest memory pointing at native thunks.
#include "rt.h"

static void *natives[65536];
static int nnat = 1;
static uint16_t free_[8192]; static int nfree;

uint32_t com_vtbl(const char *iface, const char **methods, int n, native_fn *impls) {
    uint32_t vt = gmalloc(4 * n);
    for (int i = 0; i < n; i++) {
        char *nm = malloc(strlen(iface) + strlen(methods[i]) + 3);
        sprintf(nm, "%s::%s", iface, methods[i]);
        wr32(vt + 4 * i, thunk_new(impls[i], nm));
    }
    return vt;
}

uint32_t com_new(const char *iface, uint32_t vtbl, uint32_t extra, void *native) {
    (void)iface;
    uint32_t o = gmalloc(16 + extra);
    wr32(o, vtbl);
    wr32(o + 4, 1);
    int i = nfree ? free_[--nfree] : nnat++;
    if (i >= 65536) rt_fatal("out of COM objects");
    natives[i] = native;
    wr32(o + 8, (uint32_t)i);
    return o;
}

// The end of an object. The high terrain alone makes a thousand surfaces at every change, so they cannot stay for good. The last
// 512 wait here: somebody may still ask a dead one, and is then told that it is empty.
void com_bury(uint32_t o) {
    static uint32_t dead[512]; static int at; uint32_t x = dead[at];
    dead[at] = o; at = (at + 1) & 511; if (!x) return;
    uint32_t i = rd32(x + 8); if (i >= 65536 || !natives[i]) return;
    free(natives[i]); natives[i] = NULL; if (nfree < 8192) free_[nfree++] = (uint16_t)i;
    gfree(x);
}

void *com_native(uint32_t o) {
    if (!o) return NULL;
    uint32_t i = rd32(o + 8);
    return i < 65536 ? natives[i] : NULL;
}
