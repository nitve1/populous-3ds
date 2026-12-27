// 4b9a80(x0, y0, z0, x1, y1, z1): the lines of the map of planets, drawn with a soft brush of 5x5 pixels that is
// weaker the farther away the line is.
#include "rt.h"
#include <unistd.h>
#define V(a) rd32(GA(a))
static int32_t div64(int32_t v, int32_t d) { return (int32_t)(((int64_t)v << 16) / d); }   // as the game does it: v << 16 in 64 bits

void orbit_line(int x0, int y0, int z0, int x1, int y1, int z1) {
    int w = (int)V(0x6701a0u) - 4, h = (int)V(0x6701a4u) - 4, pitch = (int)V(0x6701b8u); uint8_t *base = PTR(V(0x67019cu)); const uint8_t *tab = PTR(V(0x808398u));
    int at[25], n = 0, lim_now = -1 << 30; const uint8_t *shade[25];
#define STAMP(x, y, lim_) do { int lim = (lim_); \
        if (lim != lim_now) { lim_now = lim; n = 0; for (int k = 0; k < 25; k++) { int v = (int)V(0x59abd0u + 4u * (uint32_t)k) - lim; if (v > 0) { at[n] = (k / 5 - 2) * pitch + k % 5 - 2; shade[n++] = tab + (v > 31 ? 31 : v) * 256; } } } \
        uint8_t *p = base + (y) * pitch + (x); for (int k = 0; k < n; k++) p[at[k]] = shade[k][p[at[k]]]; } while (0)
    if (x0 == x1 && y0 == y1) { if (x0 >= 4 && x0 < w && y0 >= 4 && y0 < h) STAMP(x0, y0, (z0 + z1) >> 7); return; }
    int dx = x1 - x0, dy = y1 - y0; int32_t dz = (int32_t)((uint32_t)(z1 - z0) << 16), z = (int32_t)((uint32_t)z0 << 16);
    if (dx && (double)dy / dx > -1.0 && (double)dy / dx <= 1.0) {
        int32_t d = (int32_t)((uint32_t)dx << 16); if (d < 0) d = -d;
        int32_t s = div64((int32_t)((uint32_t)dy << 16), d), sz = div64(dz, d), y = (int32_t)((uint32_t)y0 << 16);
        int step = x1 > x0 ? 1 : -1;
        for (int x = x0;; x += step, y = (int32_t)((uint32_t)y + (uint32_t)s), z = (int32_t)((uint32_t)z + (uint32_t)sz)) {
            if (step > 0 ? x > x1 : x < x1) break;
            if (x >= 4 && x < w && y >= 0x40000 && y >> 16 < h) STAMP(x, y >> 16, z >> 22);
        }
    } else {
        int32_t d = (int32_t)((uint32_t)dy << 16); if (d < 0) d = -d;
        int32_t s = div64((int32_t)((uint32_t)dx << 16), d), sz = div64(dz, d), x = (int32_t)((uint32_t)x0 << 16);
        int step = y1 > y0 ? 1 : -1;
        for (int y = y0;; y += step, x = (int32_t)((uint32_t)x + (uint32_t)s), z = (int32_t)((uint32_t)z + (uint32_t)sz)) {
            if (step > 0 ? y > y1 : y < y1) break;
            if (x >= 0x40000 && x >> 16 < w && y >= 4 && y < h) STAMP(x >> 16, y, z >> 22);
        }
    }
}
void orbit(CPU *R, void (*orig)(CPU *)) {
    int a[6]; for (int i = 0; i < 6; i++) a[i] = (int)rd32(R->esp + 4 + 4 * (uint32_t)i);
    static int test = -1; static uint32_t n, bad, done; if (test < 0) test = !access("/3ds/populous/orbittest.txt", F_OK);
    if (test && ++n % 37 == 0) {                 // every now and then against the original
        uint32_t len = V(0x6701b8u) * V(0x6701a4u); uint8_t *p = PTR(V(0x67019cu)), *was = malloc(len), *mine = malloc(len);
        if (was && mine) {
            memcpy(was, p, len); orbit_line(a[0], a[1], a[2], a[3], a[4], a[5]); memcpy(mine, p, len); memcpy(p, was, len);
            orig(R); int d = memcmp(mine, p, len) != 0; bad += (uint32_t)d;
            if (d && bad < 8) fprintf(stderr, "[orbit] differs: %d %d %d, %d %d %d\n", a[0], a[1], a[2], a[3], a[4], a[5]);
            if (++done % 100 == 0) fprintf(stderr, "[orbit] %lu lines compared, different: %lu\n", (unsigned long)done, (unsigned long)bad);
            free(was); free(mine); return;
        }
        free(was); free(mine);
    }
    orbit_line(a[0], a[1], a[2], a[3], a[4], a[5]); R->esp += 4;
}
