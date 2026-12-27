// 97c000(v0, v1, v2, mode), the game's triangle rasteriser: modes 2, 5 and 6 are drawn by runtime/tri.c, the rest by the game.
// With `tristat.txt` next to the game the log says every 5 s what is drawn (port3ds/PLAN.md, step 1).
#include <3ds.h>
#include <unistd.h>
#include "../runtime/rt.h"
#include "../runtime/tri.h"
#ifdef POPTB_D3D      // the GPU does all of this
uint32_t part_us[2]; void tri_frame(void) {} void tri_report(uint32_t ms) { (void)ms; }
#else
#define TEX  GA(0x98a004u)   // texture, 256 bytes per row
#define COL  GA(0x98a008u)   // colour of the plain modes

typedef struct { uint32_t n, clip, tiny, back; uint64_t area, ticks; } Mode;
static Mode mode[96];
static struct { uint32_t p, n; } from[24], tex[1024];
static int on = -1;
static uint32_t frame_n, tex_frames, tex_used, switches, last_tex, stamp[1024], stamp_key[1024], umax, vmax;

static void tick(void *t, int size, uint32_t p, uint32_t h) {
    struct { uint32_t p, n; } *a = t;
    for (int i = 0; i < size; i++, h++) { int k = h % size; if (!a[k].n || a[k].p == p) { a[k].p = p; a[k].n++; return; } }
}

void tri_frame(void) { if (on > 0) frame_n++; }

void tri_report(uint32_t ms) {
    if (on <= 0 || !frame_n) return;
    uint32_t f = frame_n; uint64_t n = 0, a = 0, t = 0;
    for (int i = 0; i < 96; i++) { n += mode[i].n; a += mode[i].area; t += mode[i].ticks; }
    fprintf(stderr, "[tri] per frame: %lu triangles, %lu pixels, %lu us of %lu; textures %lu, switches %lu, u<%lu v<%lu\n", (unsigned long)(n / f), (unsigned long)(a / f),
            (unsigned long)(t / 268 / f), (unsigned long)(ms * 1000 / f), (unsigned long)(tex_used / f), (unsigned long)(switches / f), (unsigned long)umax + 1, (unsigned long)vmax + 1);
    for (int i = 0; i < 96; i++) if (mode[i].n) {
        Mode *m = &mode[i];
        fprintf(stderr, "[tri]   mode %d: %lu.%lu triangles, %lu pixels, %lu us, at the edge %lu%%, under 8 px %lu%%\n", i, (unsigned long)(m->n / f), (unsigned long)(m->n * 10 / f % 10),
                (unsigned long)(m->area / f), (unsigned long)(m->ticks / 268 / f), (unsigned long)(m->clip * 100 / m->n), (unsigned long)(m->tiny * 100 / m->n));
    }
    for (int i = 0; i < 24; i++) if (from[i].n) fprintf(stderr, "[tri]   from %lx: %lu\n", (unsigned long)(from[i].p - GA(0)), (unsigned long)(from[i].n / f));
    for (int k = 0; k < 6; k++) {
        int b = 0; for (int i = 1; i < 1024; i++) if (tex[i].n > tex[b].n) b = i;
        if (tex[b].n) fprintf(stderr, "[tri]   texture %lx: %lu\n", (unsigned long)(tex[b].p), (unsigned long)(tex[b].n / f));
        tex[b].n = 0;
    }
    if (!tex_frames++) for (uint32_t g = 0x98a004; g < 0x98a024; g++) fprintf(stderr, "%02x%s", rd8(GA(g)), g == 0x98a023 ? "\n" : " ");
    memset(mode, 0, sizeof mode); memset(from, 0, sizeof from); memset(tex, 0, sizeof tex); frame_n = tex_used = switches = umax = vmax = 0;
}

uint32_t part_us[2];                        // times for the log: sky, triangles (of every 16th frame)
#ifdef PROF   // our own parts in the profile: 1 triangles, 2 the picture and the bottom screen, 3 the sky
#define PART(k) extern volatile uint32_t prof_cur; uint32_t part_ = prof_cur; prof_cur = GA(0) + k
#define PART_END prof_cur = part_
#else
#define PART(k)
#define PART_END
#endif
static void draw(CPU *R, void (*orig)(CPU *), const uint32_t v[3], uint32_t md) {
    static int old = -1; if (old < 0) old = access("/3ds/populous/oldtri.txt", F_OK) == 0;   // to compare speeds
    if (!old && (md == 5 || md == 6 || md == 2) && !rd32(GA(0x98a01du))) {
        extern uint32_t g_frames; int timed = !(g_frames & 15); uint64_t t0 = timed ? svcGetSystemTick() : 0;
        PART(1); tri_shaded(v, md == 2 ? 2 : md == 6); PART_END; R->esp += 4;
        if (timed) { static uint32_t rest; rest += (uint32_t)(svcGetSystemTick() - t0); part_us[1] += rest / 268; rest %= 268; }
    }
    else orig(R);
}
// `tritest.txt`: the assembly loop against the C one (which tools/tritest.sh has compared with the game)
static void span_test(void) {
    static uint8_t a[300], b[300], id[65536]; for (int i = 0; i < 65536; i++) id[i] = (uint8_t)i; uint32_t r = 1, bad = 0; const uint8_t *tex = PTR(GA(0x550000u)), *sh = PTR(GA(0x957078u));
#define RND (r = r * 1664525u + 1013904223u, r >> 8 ^ r << 13)
    for (int i = 0; i < 20000; i++) {
        Tri3Val v = {0, RND, RND, RND & 255}, s = {0, RND, RND, RND & 255}; int n = 1 + (int)(RND % 290), o = (int)(RND % 4);
        for (int k = 0; k < 300; k++) a[k] = b[k] = (uint8_t)(k * 7 + i);
        tri_span(a + o, n, v, &s, tex, sh, i % 3); tri_span_c(b + o, n, v, &s, tex, i % 3 == 2 ? id : sh, i % 3); bad += memcmp(a, b, 300) != 0;
    }
    fprintf(stderr, "[tri] assembly loop: 20000 rows, %lu differ\n", (unsigned long)bad);
}

// 4dcc30, the sky: runtime/sky.c. The flag at 599ecc asks for another way to draw it, left to the game.
void sky_draw(uint32_t o, uint32_t p, uint32_t rows);
// Rows of tiles that opaque triangles covered from edge to edge, and their neighbours too, in both of the last two
// frames: the sky behind them is left out. After a jump of the camera everything is drawn.
static uint32_t sky_rows(void) {
    static uint32_t last; static uint16_t cx, cz; static uint8_t zoom; uint32_t full = 0;
    for (int k = 0; k < 15; k++) {
        uint32_t a = ~0u; for (int y = k * 16; y < k * 16 + 16; y++) { const uint32_t *c = g_cover[y]; for (int i = 0; i < 12; i++) a &= c[i]; a &= c[12] | 0xffff0000u; }
        full |= (uint32_t)(a == ~0u) << k;
    }
    memset(g_cover, 0, sizeof g_cover);
    full |= full >> 14 << 15;               // below the last row there is nothing
    uint32_t pl = GA(0x885760u) + rd8(GA(0x884c88u)) * 0xC65u; uint16_t x = (uint16_t)rd16(pl + 0x24), z = (uint16_t)rd16(pl + 0x26); uint8_t q = (uint8_t)rd8(GA(0x8775c6u));
    int jump = abs((int16_t)(x - cx)) > 1500 || abs((int16_t)(z - cz)) > 1500 || q != zoom; cx = x; cz = z; zoom = q;
    uint32_t both = full & last; last = full;
    return jump ? ~0u : ~(both & both >> 1 & both << 1);
}
void sky(CPU *R, void (*orig)(CPU *)) {
    static int test = -1; if (test < 0) test = access("/3ds/populous/skytest.txt", F_OK) == 0;
    uint32_t o = R->ecx, p = rd32(R->esp + 4);
    if (rd8(GA(0x599eccu))) { g_cover_on = 0; orig(R); return; }
    static int all = -1; if (all < 0) all = access("/3ds/populous/allsky.txt", F_OK) == 0;
    uint32_t rows = ~0u;
    if (!all && !test && rd32(o + 8) == 400 && rd32(o + 12) == 240) { rows = g_cover_on ? sky_rows() : ~0u; g_cover_on = 1; } else g_cover_on = 0;
    uint64_t ts = svcGetSystemTick();
    if (test) {
        static uint8_t *b; static uint32_t frames, bad; static uint64_t ta, tb;
        uint32_t n = rd32(o + 16) * rd32(o + 12); uint8_t *s = PTR(rd32(o + 4)), *k;
        if (!b) b = malloc(400 * 240 * 2);
        k = b + 96000;
        if (n <= 96000) {
            memcpy(k, s, n); uint32_t ob = rd32(o + 4); (void)ob;
            uint64_t t0 = svcGetSystemTick(); sky_draw(o, p, rows); uint64_t t1 = svcGetSystemTick(); memcpy(b, s, n); memcpy(s, k, n);
            uint64_t t2 = svcGetSystemTick(); orig(R); ta += t1 - t0; tb += svcGetSystemTick() - t2;
            for (uint32_t i = 0; i < n; i++) bad += b[i] != s[i];
            if (++frames % 100 == 0) fprintf(stderr, "[sky] %lu frames, %lu pixels differ, %lu us, the game %lu us\n", (unsigned long)frames, (unsigned long)bad, (unsigned long)(ta / 268 / 100), (unsigned long)(tb / 268 / 100)), ta = tb = 0;
            return;
        }
    }
    PART(3); sky_draw(o, p, rows); PART_END; R->esp += 8;
    part_us[0] += (uint32_t)((svcGetSystemTick() - ts) / 268);
}

void triangle(CPU *R, void (*orig)(CPU *)) {
    if (on < 0) on = access("/3ds/populous/tristat.txt", F_OK) == 0, access("/3ds/populous/tritest.txt", F_OK) == 0 ? span_test() : (void)0;
    uint32_t v[3] = {rd32(R->esp + 4), rd32(R->esp + 8), rd32(R->esp + 12)}, md = rd32(R->esp + 16) % 96;
    if (!on) { draw(R, orig, v, md); return; }
    uint32_t t = rd32(TEX);
    int x[3], y[3], clip = 0, w = (int)rd32(GA(0x98a00du)), h = (int)rd32(GA(0x98a019u));
    for (int i = 0; i < 3; i++) {
        x[i] = (int)rd32(v[i]); y[i] = (int)rd32(v[i] + 4); clip |= x[i] < 0 || x[i] > w || y[i] < 0 || y[i] > h;
        uint32_t u = rd32(v[i] + 8) >> 16, q = rd32(v[i] + 12) >> 16; if (u > umax) umax = u; if (q > vmax) vmax = q;
    }
    int64_t c = (int64_t)(x[1] - x[0]) * (y[2] - y[0]) - (int64_t)(x[2] - x[0]) * (y[1] - y[0]);
    Mode *m = &mode[md]; m->n++; m->clip += clip; uint32_t a = (uint32_t)((c < 0 ? -c : c) / 2);
    if (!clip) m->area += a;      // triangles at the edge are left out of the pixel count
    m->tiny += a < 8;
    tick(from, 24, rd32(R->esp), rd32(R->esp) >> 3);
    uint32_t k = (t >> 5) % 1024; tick(tex, 1024, t, k);
    if (stamp[k] != frame_n + 1 || stamp_key[k] != t) { stamp[k] = frame_n + 1; stamp_key[k] = t; tex_used++; }
    if (t != last_tex) { switches++; last_tex = t; }
    uint64_t t0 = svcGetSystemTick(); draw(R, orig, v, md); m->ticks += svcGetSystemTick() - t0;
}
#endif

// 41cfd0(text), the width of a text. The game asks the font object for every letter through three calls, and does so
// for the same texts again and again in every frame. The widths of the letters are kept, for a second at most.
static int foreign(void) { uint32_t lang = rd32(GA(0x884202u)); return lang >= 9; }      // Chinese, Korean, Japanese: other rules
static int16_t lw[256];
static void letters(void) {
    static uint32_t font, obj, t0; uint32_t f = rd32(GA(0x5ac694u)), o = rd32(GA(0x5ac690u)), now = now_ms();
    if (f != font || o != obj || now - t0 > 1000) { font = f; obj = o; t0 = now; memset(lw, 0xff, sizeof lw); }
}
static inline uint32_t letter(CPU *R, uint32_t c) {
    if (c < 256 && lw[c] >= 0) return (uint32_t)lw[c];
    uint32_t k = guest_call(R, GA(0x50fc90u), 1, c); if (c < 256 && k <= 0x7fff) lw[c] = (int16_t)k;
    return k;
}
void text_width(CPU *R, void (*orig)(CPU *)) {
    if (foreign()) { orig(R); return; }
    uint32_t a = rd32(R->esp + 4), sum = 0, c; letters();
    for (; (c = rd16(a)) != 0; a += 2) sum += letter(R, c);
    R->eax = sum; R->esp += 4;
}
// 45ec10 of D3DPopTB.exe (x, text, width, line, room): the next line of a text; returns the rest, or 0. It measured the whole line again
// for every letter, and the tip at the cursor is broken in 13 widths in every frame to choose the best: a seventh of all the time.
void text_line(CPU *R, void (*orig)(CPU *)) {
    uint32_t s = rd32(R->esp + 8), brk = s, brk0 = s, line = rd32(R->esp + 16), n = 0, c; int32_t wide = (int32_t)rd32(R->esp + 12), room = (int32_t)rd32(R->esp + 20), w = 0, cut = -1, cut0 = -1;
    if (foreign() || rd16(0x819d870u)) { orig(R); return; }
    letters(); wr16(line, 0);
    if (rd32(R->esp + 4) == 0x828b6a1u && wide > 40) wide -= 6;      // the tip at the cursor: its box is as wide as this and had no margin at all
    while (w < wide && (c = rd16(s)) != 0 && room - 1 > (int32_t)n) {
        if (c == ' ' || c == '-' || c == ',' || c == '.' || c == ':' || c == ';') { cut0 = cut; brk0 = brk; cut = (int32_t)n + 1; brk = s + 2; }
        wr16(line + 2 * n++, (uint16_t)c); wr16(line + 2 * n, 0); s += 2; w += (int32_t)letter(R, c);
    }
    R->esp += 4;
    if (!rd16(s)) {      // the end; but its last letter may stand out of the box (the original lets it): then the last word goes to a line of its own
        if (cut == (int32_t)n) { cut = cut0; brk = brk0; }
        if (w <= wide || cut <= 0) { R->eax = 0; return; }
    }
    if (cut >= 0) { if (rd16(line + 2 * (uint32_t)cut - 2) == ' ') cut--; wr16(line + 2 * (uint32_t)cut, 0); s = brk; }
    while (rd16(s) == ' ') s += 2;
    R->eax = s;
}

