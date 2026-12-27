// The game's triangle rasteriser, 97c000(v0, v1, v2, mode), written by hand for the modes that missions use:
// 2 = texture alone, 5 = texture and Gouraud shade, 6 = the same with texel 0 transparent. A vertex is {x, y, u, v, shade}, the last
// three 16.16. Pixel for pixel the original (tools/tritest.sh); the odd roundings below are the original's.
// The interpolated value is one long number, from the top: v (8 bits), d = v fraction : u, c = u fraction : shade (8.8),
// lo = the last 8 bits of the shade. x86 adds it with add/adc/adc/adc, and so does ARM.
#include "rt.h"
#include "tri.h"

typedef Tri3Val Val;
static inline Val add(Val a, Val s) {
    uint32_t t = a.lo + s.lo; uint64_t c = (uint64_t)a.c + s.c + (t >> 8), d = (uint64_t)a.d + s.d + (c >> 32);
    return (Val){t & 255, (uint32_t)c, (uint32_t)d, (a.v + s.v + (uint32_t)(d >> 32)) & 255};
}
static inline Val neg(Val a) { Val z = add((Val){~a.lo & 255, ~a.c, ~a.d, ~a.v & 255}, (Val){1, 0, 0, 0}); return z; }

void tri_span_c(uint8_t *p, int n, Val a, const Val *s, const uint8_t *tex, const uint8_t *shade, int trans) {
    do {
        uint32_t t = tex[a.v << 8 | (a.d & 255)];
        if (t || trans != 1) *p = shade[(a.c & 0xff00) | t];
        p++;
        uint64_t c = (uint64_t)a.c + s->c, d = (uint64_t)a.d + s->d + (c >> 32);
        a.c = (uint32_t)c; a.d = (uint32_t)d; a.v = (a.v + s->v + (uint32_t)(d >> 32)) & 255;
    } while (--n);
}
#ifdef __arm__
#define STEP1 "uxtab %[t], %[tex], %[d]\n and %[q], %[c], #0xff00\n adds %[c], %[c], %[sc]\n ldrb %[t], [%[t], %[v], lsl #8]\n" \
              "adcs %[d], %[d], %[sd]\n adc %[v], %[v], %[sv]\n orr %[q], %[q], %[t]\n uxtb %[v], %[v]\n"
#define OPAQUE STEP1 "ldrb %[t], [%[sh], %[q]]\n strb %[t], [%[p]], #1\n"
#define HOLES  STEP1 "cmp %[t], #0\n ldrneb %[t], [%[sh], %[q]]\n strneb %[t], [%[p]]\n add %[p], %[p], #1\n"
#define PLAIN "uxtab %[t], %[tex], %[d]\n adds %[c], %[c], %[sc]\n ldrb %[t], [%[t], %[v], lsl #8]\n" \
              "adcs %[d], %[d], %[sd]\n adc %[v], %[v], %[sv]\n strb %[t], [%[p]], #1\n uxtb %[v], %[v]\n"
#define RUN(px) __asm__ volatile("tst %[n], #1\n beq 1f\n" px "subs %[n], %[n], #1\n beq 2f\n 1:\n" px px "subs %[n], %[n], #2\n bne 1b\n 2:\n" \
    : [p] "+r"(p), [n] "+r"(n), [c] "+r"(c), [d] "+r"(d), [v] "+r"(v), [t] "=&r"(t), [q] "=&r"(q) \
    : [sc] "r"(sc), [sd] "r"(sd), [sv] "r"(sv), [tex] "r"(tex), [sh] "r"(shade) : "cc", "memory")
__attribute__((noinline, optimize("omit-frame-pointer")))
void tri_span(uint8_t *p, int n, Val a, const Val *s, const uint8_t *tex, const uint8_t *shade, int trans) {
    uint32_t c = a.c, d = a.d, v = a.v, sc = s->c, sd = s->d, sv = s->v, t, q;
    if (trans == 2) RUN(PLAIN); else if (trans) RUN(HOLES); else RUN(OPAQUE);
}
#else
#define tri_span tri_span_c
#endif

// 32 bits from the middle of the product, rounded by the bit below; the two versions differ in when they double
static inline int32_t mul_a(int32_t a, int32_t b) { uint64_t p = (uint64_t)((int64_t)a * b) << 1; return (int32_t)((uint32_t)(p >> 16) + ((uint32_t)p >> 31)); }
static inline int32_t mul_b(int32_t a, int32_t b) { uint64_t p = (uint64_t)((int64_t)(int32_t)((uint32_t)a << 1) * b); return (int32_t)((uint32_t)(p >> 16) + ((uint32_t)p >> 31)); }
static Val pack(int32_t g, int32_t u, int32_t v, uint32_t fix) {
    uint32_t c = (uint32_t)u << 16 | ((uint32_t)g >> 8 & 0xffff), dl = (uint32_t)(u >> 16) & 255;
    if (c & 0x8000) { dl = (dl - (c < fix)) & 255; c -= fix; }
    uint32_t d = (uint32_t)v << 16 | dl, dv = (uint32_t)(v >> 16) & 255;
    if (dl & 0x80) { dv = (dv - (d < 0x100)) & 255; d -= 0x100; }
    return (Val){(uint32_t)g & 255, c, d, dv};
}
typedef struct { int32_t x, y; uint32_t u, v, g; } Vert;
static inline Val at(const Vert *a) { return (Val){0, (a->g >> 16 & 255) << 8, a->u >> 16 & 255, a->v >> 16 & 255}; }
static int32_t slope(int32_t dx, int32_t dy) {
    if ((uint32_t)dy < 32 && dx >= -32 && dx < 32) return (int32_t)rd32(GA(0x987060u) + (uint32_t)(dy * 256 + dx * 4));
    return (int32_t)((uint32_t)dx << 16) / dy;
}
static inline int32_t recip(int32_t n) { return n <= 255 ? (int32_t)rd32(GA(0x986bd0u) + (uint32_t)n * 4) : 0x7fffffff / n; }
#define D(f, p, q) ((int32_t)((q)->f >> 16) - (int32_t)((p)->f >> 16))
static Val along(const Vert *a, const Vert *b, int32_t r) { return pack(mul_b(D(g, a, b), r), mul_b(D(u, a, b), r), mul_b(D(v, a, b), r), 0x10000); }

int g_cover_on; uint32_t g_cover[240][13];
static inline void cover(int y, int l, int r) {   // l < r
    uint32_t *c = &g_cover[y][l >> 5], a = ~0u << (l & 31); int n = ((r - 1) >> 5) - (l >> 5); uint32_t b = ~0u >> (31 - ((r - 1) & 31));
    if (!n) { *c |= a & b; return; }
    *c++ |= a; while (--n) *c++ = ~0u; *c |= b;
}
int tri_shaded(const uint32_t vp[3], int trans) {
    Vert vv[3], *a = &vv[0], *b = &vv[1], *c = &vv[2], *t;
    static uint8_t plain[256]; if (trans == 2 && !plain[1]) for (int i = 0; i < 256; i++) plain[i] = (uint8_t)i;   // no shade: every colour stays
    memcpy(a, PTR(vp[0]), 20); memcpy(b, PTR(vp[1]), 20); memcpy(c, PTR(vp[2]), 20);
    if (trans == 2) a->g = b->g = c->g = 0;
    int32_t W = (int32_t)rd32(GA(0x98a00du)), H = (int32_t)rd32(GA(0x98a011u)), pitch = (int32_t)rd32(GA(0x98a015u));
    int mark = g_cover_on && trans != 1 && W <= 400 && H <= 240;
    int clip = (a->x | b->x | c->x) < 0 || a->x > W || b->x > W || c->x > W;
    if (a->y > b->y) { t = a; a = b; b = t; }
    if (a->y > c->y) { t = a; a = c; c = t; }
    if (b->y > c->y) { t = b; b = c; c = t; }
    if (a->y == c->y || a->y > H) return 1;
    const uint8_t *tex = PTR(rd32(GA(0x98a004u))), *shade = trans == 2 ? plain : PTR(GA(0x957078u));
    uint8_t *dst = PTR(rd32(GA(0x98a019u)) + (uint32_t)(pitch * a->y));
    int32_t dy1 = b->y - a->y, dy2 = c->y - a->y, dx1 = b->x - a->x, dx2 = c->x - a->x;
    int32_t s02 = slope(dx2, dy2), s01 = dy1 ? slope(dx1, dy1) : 0, s12 = c->y != b->y ? slope(c->x - b->x, c->y - b->y) : 0;
    int32_t side = (int32_t)((uint32_t)a->x << 16) + s02 * dy1 - (int32_t)((uint32_t)b->x << 16);   // >= 0: b is on the left
    int32_t area = dy1 * dx2 - (dy2 * dx1 + (side >= 0 ? -dy2 : dy2));
    int32_t gg = 0, gu = 0, gv = 0;
    if (area) {
        int32_t r = 0x7fffffff / area;
        gg = mul_a(D(g, a, c) * dy1 - D(g, a, b) * dy2, r); gu = mul_a(D(u, a, c) * dy1 - D(u, a, b) * dy2, r); gv = mul_a(D(v, a, c) * dy1 - D(v, a, b) * dy2, r);
    }
    Val px = pack(gg, gu, gv, 0xffff), move = {0}, back = {0};   // the step between pixels, and to the clipped start of a row
    if (clip) { move = pack(gg, gu, gv, 0x10000); back = neg(move); }
    Val step = side >= 0 ? along(a, b, recip(dy1)) : along(a, c, recip(dy2)), cur = at(a);
    int32_t left = (int32_t)((uint32_t)a->x << 16), right = left, ls = side >= 0 ? s01 : s02, rs = side >= 0 ? s02 : s01;
    int32_t x = a->x, y = a->y, n = (b->y < H ? b->y : H) - a->y;
    for (int part = 0; ; part++) {
        for (; n > 0; n--, y++) {
            if (y >= 0) {
                int32_t l = left >> 16, r = right >> 16;
                if (clip) {
                    int32_t to = l < 0 ? 0 : l;
                    for (; x < to; x++) cur = add(cur, move);
                    for (; x > to; x--) cur = add(cur, back);
                    l = to; if (r > W) r = W;
                }
                if (r > l) { tri_span(dst + l, r - l, cur, &px, tex, shade, trans); if (mark) cover(y, l, r); }
            }
            x -= left >> 16; left += ls; right += rs; x += left >> 16;
            cur = add(cur, step); dst += pitch;
        }
        if (part) return 1;
        y = b->y; n = (c->y < H ? c->y : H) - y;
        if (n <= 0) return 1;
        if (side >= 0) { left = (int32_t)((uint32_t)b->x << 16); ls = s12; x = b->x; cur = at(b); step = along(b, c, recip(c->y - b->y)); }
        else { right = (int32_t)((uint32_t)b->x << 16); rs = s12; }
    }
}
