// The sky, 4dcc30(this, view), written by hand: a 512x512 picture on a dome, exact at the corners of 16x16 tiles and
// straight between them. Pixel for pixel the original (`skytest.txt` next to the game compares every frame).
// this: +0 picture, +4 screen, +0x10 bytes per row, +0x24.. first and last tile (x0, y0, x1, y1)
#include "rt.h"
typedef struct { uint32_t u, v; } UV;
static inline int32_t fix(int32_t a, int32_t b) { return (int32_t)((int64_t)a * b >> 16); }
static UV corner(uint32_t p, int32_t x, int32_t y) {
    int32_t a = fix(x - (int32_t)rd32(p + 0x1c), (int32_t)rd32(p + 0x24)), b = fix(y - (int32_t)rd32(p + 0x20), (int32_t)rd32(p + 0x28));
    int32_t cs = (int32_t)rd32(p + 12), sn = (int32_t)rd32(p + 16), d = (int32_t)rd32(p + 0x2c), k = 0x10000, c;
    c = (int32_t)((uint32_t)b - (uint32_t)((int32_t)((uint32_t)a * (uint32_t)a) >> 12));
    if (c != d) k = (int32_t)((uint32_t)d << 16) / (int32_t)((uint32_t)d - (uint32_t)c);
    a = (int32_t)((uint32_t)a * (uint32_t)k) >> 1; k = (int32_t)((uint32_t)k << 8);
    return (UV){rd32(p) + (uint32_t)fix(a, cs) + (uint32_t)fix(k, sn), rd32(p + 4) - (uint32_t)fix(a, sn) + (uint32_t)fix(k, cs)};
}
#define SAR4(x) ((uint32_t)((int32_t)(x) >> 4))
static void row(uint32_t p, UV *o, int x, int y, int n) {
    UV a = o[0] = corner(p, x, y);
    for (int i = 1; i <= n; i++) { UV b = corner(p, x + 16 * i, y); o[i].u = SAR4(b.u - a.u); o[i].v = SAR4(b.v - a.v); a = b; }
}
// 16 pixels. The original draws the first one twice and leaves the last one out
#define IDX tex[(v >> 23) << 9 | u >> 23]
static inline __attribute__((always_inline)) void sky_tile(uint32_t **pq, uint32_t *pu, uint32_t *pv, uint32_t su, uint32_t sv, const uint8_t *tex) {
    uint32_t u = *pu, v = *pv, *q = *pq;
#ifdef __arm__
    uint32_t t, w, c, n = 4;
#define PX(r) "lsr %[t], %[v], #23\n add %[t], %[tex], %[t], lsl #9\n ldrb " r ", [%[t], %[u], lsr #23]\n"
#define ST "add %[u], %[u], %[su]\n add %[v], %[v], %[sv]\n"
    __asm__ volatile(
        PX("%[w]") "orr %[w], %[w], %[w], lsl #8\n" ST "b 2f\n"
        "1:\n" PX("%[w]") ST PX("%[c]") "orr %[w], %[w], %[c], lsl #8\n" ST
        "2:\n" PX("%[c]") "orr %[w], %[w], %[c], lsl #16\n" ST PX("%[c]") "orr %[w], %[w], %[c], lsl #24\n" ST
        "subs %[n], %[n], #1\n str %[w], [%[q]], #4\n bne 1b\n" ST
        : [u] "+r"(u), [v] "+r"(v), [q] "+r"(q), [n] "+r"(n), [t] "=&r"(t), [w] "=&r"(w), [c] "=&r"(c)
        : [su] "r"(su), [sv] "r"(sv), [tex] "r"(tex) : "cc", "memory");
#else
    for (int w = 0; w < 4; w++) {
        uint32_t c = IDX; if (w) { u += su; v += sv; }
        c |= IDX << 8; u += su; v += sv; c |= IDX << 16; u += su; v += sv; c |= (uint32_t)IDX << 24; u += su; v += sv; *q++ = c;
    }
    u += su; v += sv;
#endif
    *pu = u; *pv = v; *pq = q;
}
void sky_draw(uint32_t o, uint32_t p, uint32_t rows) {   // rows: bit k = row k of tiles is wanted
    const uint8_t *tex = PTR(rd32(o)); uint8_t *scr = PTR(rd32(o + 4)); int32_t pitch = (int32_t)rd32(o + 16);
    int x0 = (int)rd32(o + 0x24), y0 = (int)rd32(o + 0x28), x1 = (int)rd32(o + 0x2c), y1 = (int)rd32(o + 0x30);
    for (int y = y0; y < y1; y += 14) for (int x = x0; x <= x1; x += 14) {
        int n = x1 < x + 14 ? x1 - x : 14, m = y + 14 >= y1 ? y1 - y - 1 : 14;
        UV top[15], bot[15], st[15];
        row(p, top, x * 16, y * 16, n);
        for (int j = 0; j < m; j++, memcpy(top, bot, sizeof top)) {
            row(p, bot, x * 16, (y + j + 1) * 16, n);
            if (!(rows >> ((y + j) & 31) & 1)) continue;
            for (int i = 0; i <= n; i++) { st[i].u = SAR4(bot[i].u - top[i].u); st[i].v = SAR4(bot[i].v - top[i].v); }
            uint8_t *d = scr + (y + j) * 16 * pitch + x * 16;
            for (int l = 0; l < 16; l++, d += pitch) {
                uint32_t u = top[0].u >> 7 << 14, v = top[0].v >> 7 << 14, *q = (uint32_t *)(void *)d;
                for (int i = 1; i <= n; i++) {
                    uint32_t su = top[i].u >> 7 << 14, sv = top[i].v >> 7 << 14;
                    sky_tile(&q, &u, &v, su, sv, tex);
                }
                for (int i = 0; i <= n; i++) { top[i].u += st[i].u; top[i].v += st[i].v; }
            }
        }
    }
}
