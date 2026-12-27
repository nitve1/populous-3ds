// D3DPopTB.exe's own renderer, rewritten: the landscape's vertices and triangles, and the list of triangles it sorts and
// sends to the card. The game copied every triangle three times on the way (record, vertex buffer, driver); here the sorted
// records go straight into the memory the GPU reads. DA(x) is an address in the original D3DPopTB.exe.
#ifdef POPTB_D3D
#include <3ds.h>
#include <malloc.h>
#include <unistd.h>
#include "../runtime/rt.h"
#include "gpu3ds.h"
#ifdef PROF      // the measuring build (prof.sh): these functions under numbers of their own
extern volatile uint32_t prof_cur; static inline void prof_out(uint32_t *p) { prof_cur = *p; }
#define PROFILE(n) uint32_t p_ __attribute__((cleanup(prof_out))) = prof_cur; prof_cur = 0x7C00000u + n;
#else
#define PROFILE(n)
#endif
#define DA(a) (0x##a##u + 0x7C00000u)
#define W(p) (*(u32u *)PTR(p))          // the records are not aligned: single words only, never ldm or vldr
#define I(p) ((int32_t)W(p))
#define H(p) (*(u16u *)PTR(p))
#define SH(p) ((int32_t)(int16_t)H(p))
#define B(p) (*(uint8_t *)PTR(p))
#define RET(n) (R->esp += 4 + 4 * (n))
void d3d_batch(uint32_t flags, uint32_t tex, int translucent);
void d3d_list_begin(void);
void d3d_touch(uint32_t tex); int d3d_cell(uint32_t tex, float *uv); void d3d_batch_sheet(uint32_t f, int n);

static inline uint32_t bits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static inline float flt(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
static inline float F(uint32_t p) { return flt(W(p)); }
static uint32_t thiscall(CPU *R, uint32_t fn, uint32_t this_) { uint32_t c = R->ecx; R->ecx = this_; uint32_t r = guest_call(R, fn, 0); R->ecx = c; return r; }

// ---------------- the list: records of 128, 160... bytes from this + 0x2a ----------------
// Two halves by turns: the second core may still read the last picture's. Aligned, unlike the game's.
static inline uint32_t tile_of(uint32_t w) { return DA(8a03e4) + 4 * ((w & 0xfe) * 2 | (w & 0xfe00)); }
static int half, others, lands; static uint32_t tile_head[16], tile_f[2], draw_tiles[16], draw_tf[2];
static inline uint32_t arena(uint32_t t) { return ((t + 0x2a + 31) & ~31u) + (half ? 0x100000 : 0); }
void list_begin(CPU *R, void (*orig)(CPU *)) { PROFILE(0xae)
    uint32_t t = R->ecx, used = W(t + 0x20002a) - arena(t);
    if (used > 0xff000 && used < 0x200000) gpu_sync();                    // it ran into the other half
    orig(R); half ^= 1; gpu_arena(half, 0); W(t + 0x20002a) = arena(t);
}
#define KNOWN 1       // in the place of the next record until the list is sorted: the flag of the gloss is right, sorting need not fetch the whole record (the old 3DS has 16 KB of cache and nothing behind it)
enum { VT_TRI = 0x818f510, VT_QUAD = 0x818f518, VT_ATLASQUAD = 0x818f520, VT_SPRITE = 0x818f528, VT_ATLASTRI = 0x818f530, VT_LAND = 1, VT_FACE = 2, VT_TILE = 3 };     // the last two are ours: 32 bytes that point to the record the triangle was made from
// ---- 3D: how far away is it? ----
// The game keeps what it will draw in 3585 lists by distance (75d50c), and its walk over them (4673b0) makes the records of the sorted list. For
// whatever has nothing better the list it came from is noted: the number of the first record of each (segs). The points of the landscape and
// of the models have their own distances (deep, one line for each record of 70 bytes), or their triangles would come apart.
#define NDEEP 9000
#define EYE_ROOM 10      // in 3D each eye sees a little more on one side (gpu3ds.c: EYE_MOST / 2 and some)
#define NSEG 3600
#define DEEP_MARK 0x3d3d0000u
static uint16_t (*deep)[4]; static struct { uint16_t at, k; } *segs; static float *far_of[2]; static int nseg, near_z, list_stereo; static uint32_t last_rec;
static int deep_ready(void) {
    if (!deep) { deep = malloc(2 * NDEEP * sizeof *deep); segs = malloc(NSEG * sizeof *segs); far_of[0] = malloc(2 * 65536 / 8 * sizeof(float)); if (far_of[0]) far_of[1] = far_of[0] + 65536 / 8; }
    return deep && segs && far_of[0];
}
static inline float apart(int z) { float d = (float)(z - 0x7000 + near_z), w = d > 0 ? (float)near_z / d : 2; return w > 2 ? 2 : w; }      // z is 0x7000 more than the game's; what stands at the middle of the view is on the screen
static uint32_t pool_base(int which); static int pool_now(void); static inline uint16_t *deep_of(uint32_t rec, int which) { uint32_t i = (rec - pool_base(which)) / 0x46; return i < NDEEP ? deep[(uint32_t)which * NDEEP + i] : NULL; }
static inline uint16_t deep16(int32_t z) { z += 0x7000; return (uint16_t)(z < 1 ? 1 : z > 65535 ? 65535 : z); }
static inline uint32_t copy_moved(uint32_t d, uint32_t s, float ox, float oy) {
    uint32_t a = W(s), b = W(s + 4), c = W(s + 8), e = W(s + 16), f = W(s + 20), g = W(s + 24), h = W(s + 28);
    W(d) = bits(flt(a) + ox); W(d + 4) = bits(flt(b) + oy); W(d + 8) = c; W(d + 16) = e; W(d + 20) = f; W(d + 24) = g; W(d + 28) = h; return f;
}
void list_tri(CPU *R, void (*orig)(CPU *)) { PROFILE(0xaf)      // (v0, v1, v2, texture, flags, x)
    uint32_t t = R->ecx, r = W(t + 0x20002a);
    if (r && r <= t + 0x1ff82a) {
        float ox = F(DA(a68f64)), oy = F(DA(a68f60)); uint16_t *q = g_stereo && last_rec ? deep_of(last_rec, pool_now()) : NULL;
        for (int i = 0; i < 3; i++) {      // the game's own way with a triangle of the landscape: its points are those of the record
            uint32_t v = ARG(i), m = 0; if (q && q[0]) for (uint32_t k = 0; k < 3; k++) if (W(v) == W(last_rec + 6 + 20 * k) && W(v + 4) == W(last_rec + 10 + 20 * k)) m = DEEP_MARK | q[k];
            W(r + 0x2c + 0x20 * (uint32_t)i) = m;
        }
        W(r) = VT_TRI; W(r + 4) = KNOWN;
        uint32_t spec = copy_moved(r + 0x20, ARG(0), ox, oy); spec |= copy_moved(r + 0x40, ARG(1), ox, oy); spec |= copy_moved(r + 0x60, ARG(2), ox, oy);
        W(r + 0x18) = ARG(3); W(r + 0xc) = spec ? ARG(4) | 8 : ARG(4); W(r + 0x1c) = ARG(5);
        W(t + 0x20002a) = r + 0x80; H(t + 0x1c)++;
    }
    RET(6);
}
void list_quad(CPU *R, void (*orig)(CPU *)) { PROFILE(0xb0)     // (v0, v1, v2, v3, texture, flags)
    uint32_t t = R->ecx, r = W(t + 0x20002a);
    if (r && r <= t + 0x1ff82a) {
        float ox = F(DA(a68f64)), oy = F(DA(a68f60));
        W(r) = VT_QUAD; W(r + 4) = 0; W(r + 0x1c) = 0;
        for (int i = 0; i < 4; i++) copy_moved(r + 0x20 + 0x20 * (uint32_t)i, ARG(i), ox, oy);
        W(r + 0x18) = ARG(4); W(r + 0xc) = ARG(5);
        W(t + 0x20002a) = r + 0xa0; H(t + 0x1c)++;
    }
    RET(6);
}

// The game's walk over the distances (4673b0) made three vertices on its stack out of each record and handed them to
// list_tri. These two do both at once; recomp/gen.py calls them in the middle of that function (POPTB_AT).
static inline uint32_t new_tri(uint32_t *t, uint32_t vt, uint32_t size) {
    *t = W(DA(5ce0bc)); uint32_t r = W(*t + 0x20002a); if (!r || r > *t + 0x1ff82a) return 0;
    W(*t + 0x20002a) = r + size; H(*t + 0x1c)++; W(r) = vt; W(r + 4) = 0; W(r + 0x1c) = 0; return r;
}
static inline uint32_t lit(uint32_t d, uint32_t c, int glow) {     // brightness 0..31, more: turns to white and a yellow gloss
    uint32_t spec = 0;
    if (!(c & 0xff000000u)) {
        int32_t l = (int32_t)c;
        if (l >= 0x20) { l = 255; if (glow) { uint32_t i = (c - 32) * 5; if (i > 256) i = 256; spec = (((i * 0xfd) & 0xffffff00u) << 8) | ((i * 0xb9) & 0xff00u) | ((i * 0x35) >> 8); } }
        else l *= 8;
        c = 0xff000000u | (uint32_t)l * 0x10101u;
    }
    W(d + 16) = c; W(d + 20) = spec; return spec;
}
// What a tile of the landscape looks like, for both of its triangles: found out once, while its triangles are made, and read by the
// second core when it makes their vertices. For the old 3DS every line of memory touched counts: 16 KB of cache and nothing behind it.
typedef struct { float ua, va, ub, vb; uint32_t pad[4]; } Look;
typedef struct { uint32_t tex, flags; float u0, v0, su, sv; } Mat;      // the texture of an object's faces
#define NLOOK 4096
#define NMAT 1024
static Look *look; static Mat *mat; static int nlook, nmat, pool = -1, lean = -1; static uint32_t pool2, pool_bytes; uint32_t land_odd[4];
enum { L_HOT = 1, L_WATER = 2, L_HIGH = 4, L_SHEET = 8 };       // in the low bits of the address of a Look
// 46e030, at the start of the landscape, empties the pool of records. There are two of them now, by turns, as the second core reads the records of the last picture.
static uint32_t first_end; static int lean_now;
// The building that was won turns in the middle of the screen (80839f0). The game puts its foot there, so on a screen of 240 lines a tall one lost
// its roof: here the middle of the model goes there, and it is as much smaller as it takes to fit
static void won_fit(uint32_t o) {
    uint32_t ob = W(0x8495ec1u) + (uint32_t)SH(o + 0xe) * 54, v = W(ob + 0x18); int n = SH(ob + 4), lo = 32767, hi = -32768, far_ = 0;
    if (n <= 0 || n > 2000 || !v) return;
    for (int i = 0; i < n; i++, v += 6) { int x = SH(v), y = SH(v + 2), z = SH(v + 4); if (y < lo) lo = y; if (y > hi) hi = y; if (x < 0) x = -x; if (z < 0) z = -z; if (x > far_) far_ = x; if (z > far_) far_ = z; }
    float tall = ((float)(hi - lo) * .96f + (float)far_ * .56f) * 40 / 256, wide = (float)far_ * 2.6f * 40 / 256, f = .8f;      // at its full size, 40
    if (tall * f > 112) f = 112 / tall; if (wide * f > 220) f = 220 / wide;
    uint32_t s = (uint32_t)((float)W(o) * f + .5f); if (!s) s = 1;
    W(o) = s; H(o + 0xc) = (uint16_t)(SH(o + 0xc) + (int)((float)(lo + hi) * .48f * (float)s / 256));
}
static uint32_t pool_base(int which) { return pool2 + (which ? pool_bytes + 0x46 : 0); }
static int pool_now(void) { return pool == 1; }
void pool_home(CPU *R, void (*orig)(CPU *)) {      // 472da0, 473210: single objects, in the game's own pool
    if (lean_now) { gpu_sync(); lean_now = 0; W(DA(75d504)) = first_end; land_odd[2]++; }
    uint32_t o = ARG(0); if (o != 0x8586bd5u) { orig(R); return; }
    H(o + 0xe2a) = (uint16_t)(H(0x849c6cfu) / 2);      // it is on its way to the middle of what the old panel left free: here to the middle of the screen
    uint32_t size = W(o), y = H(o + 0xc); won_fit(o); orig(R); W(o) = size; H(o + 0xc) = (uint16_t)y;
}
void pool_reset(CPU *R, void (*orig)(CPU *)) { PROFILE(0xb2)
    orig(R); uint32_t a = W(DA(75d500)), e = W(DA(75d504));
    if (lean < 0) {
        lean = 0; if (!a || access("/3ds/populous/oldland.txt", F_OK) == 0) return;
        look = memalign(32, 2 * NLOOK * sizeof *look); mat = malloc(2 * NMAT * sizeof *mat); if (look && mat) lean = 1;
    }
    if (!lean || !a) return;
    // Both are ours. The game's own pool is its scratch paper as well: a menu writes its texts there once the landscape is drawn, and with the
    // drawing put off to the second core every other picture had letters for coordinates (a sky that flashed, numbers like 1e31 for the GPU).
    if (!pool2 || (e != pool2 + pool_bytes && e != pool2 + 2 * pool_bytes + 0x46)) first_end = e;
    uint32_t n = first_end - a; if (n > 0x96000) n = 0x96000;
    if (n != pool_bytes) { gpu_sync(); if (pool2) gfree(pool2); pool_bytes = n; pool2 = gmalloc(2 * (n + 0x46)); fprintf(stderr, "[land] two pools of %lu KB\n", (unsigned long)n >> 10); }
    if (!pool2) { lean = lean_now = 0; return; }
    if (lean_now) { uint32_t u = W(DA(75d508)) - (pool2 + (pool ? n + 0x46 : 0)); static uint32_t most; if (u <= n && u > most + 20000) { most = u; fprintf(stderr, "[land] %lu KB of a pool used\n", (unsigned long)u >> 10); } }
    lean_now = 1; pool = pool == 0; gpu_arena(2 + pool, 0); nlook = nmat = 0; gpu_cell_frame();
    g_stereo = gpu_stereo() && deep_ready(); nseg = 0; last_rec = 0; if (g_stereo) memset(deep + pool * NDEEP, 0, NDEEP * sizeof *deep);
    uint32_t p = pool2 + (pool ? n + 0x46 : 0); W(DA(75d508)) = p; W(DA(75d504)) = p + n;
}
static float list_ox, list_oy; static int list_pool, checking = -1; static void lean_check(uint32_t r, uint32_t old, uint32_t size);
static inline int spread(float a, float b, float c, float m) { return (a > m && b > m && c > m) || (a < -m && b < -m && c < -m); }
int land_record(CPU *R, uint32_t esp, uint32_t esi) { PROFILE(0xa3)
    uint32_t rec = W(esp + 0x14), mode = B(DA(895da8)), known = W(rec + 0xe); int level = I(esp + 0x30);
    last_rec = lean_now ? rec : 0;
    if ((mode & 12) || B(DA(87cae9)) || W(DA(749bec))) return 0;
    static uint32_t scratch[8]; uint32_t kept = 0; if (checking < 0) checking = access("/3ds/populous/landcheck.txt", F_OK) == 0;
    if (known && checking) { kept = known; scratch[0] = VT_LAND; scratch[3] = known & L_HOT ? 8 : 0; scratch[6] = W(rec + 0x12); scratch[7] = rec; }
    else if (known) {
        uint32_t t, r;
        if ((((W(DA(87cbc4)) - W(DA(87cbb8))) >> 1) + W(DA(87cbb8))) > (uint32_t)level) { H(DA(87cb74))++; if (known & L_WATER) H(DA(87cbc0))++; else if (known & L_HIGH) H(DA(87cb48))++; else H(DA(74a2f4))++; }
        B(DA(d1c008)) = 0x43;
        if ((r = new_tri(&t, known & L_SHEET ? VT_TILE : VT_LAND, 0x20))) { W(r + 0xc) = known & L_HOT ? 8 : 0; W(r + 0x18) = W(rec + 0x12); W(r + 0x1c) = rec; }
        return 1;
    }
    float x[3], y[3]; for (int i = 0; i < 3; i++) { x[i] = F(rec + 6 + 20 * (uint32_t)i); y[i] = F(rec + 10 + 20 * (uint32_t)i); }
    float mx = (float)SH(DA(87caa0)), my = (float)SH(DA(87caa2));
    if (!spread(x[0] - mx, x[1] - mx, x[2] - mx, 2) && !spread(y[0] - my, y[1] - my, y[2] - my, 2)) return 0;   // may be the one under the cursor
    uint32_t q = DA(76108c) + H(rec + 0x42) * 8u, cx = B(q), cy = B(q + 1), tile = tile_of(cy << 8 | cx); cx >>= 1; cy >>= 1;
    int water = B(DA(5aa328) + (B(tile + 12) & 15u) * 14) & 2; uint32_t node = 0, tex = 0, r, t, step = 8;
    if (!water) {
        if (B(tile + 2) & 4) return 0;                                    // fire and the like over it
        uint32_t how = B(DA(895da7)), ready = 0;
        if (!(how & 0x40)) {
            int s = SH(W(DA(9bcfc8)) + (cy * 128 + cx) * 2);
            if (s != -1 && (B(W(DA(9bcfd8)) + (uint32_t)(s * 8) + 2) & 4)) { ready = 1; tex = W(DA(749b60)) ? W(DA(a30720)) : W(DA(a30720) + (uint32_t)(s * 28)); step = how & 0x80 ? 32 : 16; }
        }
        if (!ready) {
            uint32_t a = DA(a50320); node = cy * 128 + cx + 1; uint32_t n = W(a + node * 4 + 0x2014); if (!n) return 0;   // the game makes it
            W(n + 0x38) = W(a + 0x1443c);
        }
    }
    uint32_t far_ = (((W(DA(87cbc4)) - W(DA(87cbb8))) >> 1) + W(DA(87cbb8))) > (uint32_t)level;
    if (far_) { H(DA(87cb74))++; if (water) H(DA(87cbc0))++; else if (SH(tile + 4) > 0x200) H(DA(87cb48))++; else H(DA(74a2f4))++; }
    B(DA(d1c008)) = 0x43;
    if (!(r = new_tri(&t, node ? VT_ATLASTRI : VT_TRI, node ? 0x84 : 0x80))) return 1;
    float ox = F(DA(a68f64)), oy = F(DA(a68f60)), ua, va, ub, vb;
    if (water) { ua = (float)(cx & 7) * 0.125f; va = (float)(cy & 7) * 0.125f; ub = ua + 0.125f; vb = va + 0.125f; tex = DA(992f00); }
    else {
        ua = 0; ub = 1; int in = W(DA(5d54c8)) != 0; float k = 1.0f / (float)step;
        if (!W(W(DA(afc2f4)) + 0x6d4)) { ua = F(in ? DA(5dd324) : DA(5dd328)) * k; ub = F(in ? DA(5dd32c) : DA(5dd330)) * k + 1; }
        va = ua; vb = ub;
    }
    uint32_t uv = DA(5a2ff0) + B(rec + 0x45) * 24u;                       // which corner is which
    uint16_t *dq = g_stereo && lean_now ? deep_of(rec, pool) : NULL;
    uint32_t spec = 0; for (uint32_t i = 0, d = r + 0x20; i < 3; i++, d += 0x20, uv += 8) { W(d + 12) = dq && dq[0] ? DEEP_MARK | dq[i] : 0;
        W(d) = bits(x[i] + ox); W(d + 4) = bits(y[i] + oy); spec |= lit(d, W(rec + 0x16 + 20 * i), !water);
        W(d + 24) = bits(W(uv) ? ub : ua); W(d + 28) = bits(W(uv + 4) ? vb : va);
    }
    W(r + 0xc) = !node && spec ? 8 : 0; W(r + 4) = KNOWN; if (node) W(r + 0x80) = node; else W(r + 0x18) = tex;
    if (kept) lean_check((uint32_t)(uintptr_t)scratch, r, 0);
    return 1;
}
int face_record(CPU *R, uint32_t esp, uint32_t flags) { PROFILE(0xa4)      // a triangle of an object; its texture's place is at esp + 0x440
    uint32_t rec = W(esp + 0x14), t, r, old = 0; static uint32_t last[7]; last_rec = 0;
    if (lean_now) {
        uint32_t now[7] = {W(esp + 0x440), W(esp + 0x444), W(esp + 0x448), W(esp + 0x44c), W(esp + 0x450), W(esp + 0x454), flags}; Mat *m = mat + pool * NMAT;
        if (!nmat || memcmp(now, last, sizeof now)) {
            if (nmat == NMAT) goto full;
            memcpy(last, now, sizeof now); int in = W(DA(5d54c8)) != 0; float px = flt(now[5]), a = F(in ? DA(5dd324) : DA(5dd328)) * px, d = F(in ? DA(5dd32c) : DA(5dd330)) * px - a, k = F(DA(58f47c));
            m[nmat++] = (Mat){now[0], flags, flt(now[1]) + a, flt(now[2]) + a, (flt(now[3]) + d) * k, (flt(now[4]) + d) * k};
        }
        static uint32_t scratch[8]; if (checking > 0) r = (uint32_t)(uintptr_t)scratch, W(r) = VT_FACE; else if (!(r = new_tri(&t, VT_FACE, 0x20))) return 1;
        uint32_t c = W(rec + 0x16); H(rec) = (uint16_t)(nmat - 1); W(r + 0xc) = flags | 0x80 | (!(c & 0xff000000u) && (int32_t)c > 32 ? 8 : 0); W(r + 0x18) = now[0]; W(r + 0x1c) = rec; if (checking <= 0) return 1; old = r;
    }
full:
    r = new_tri(&t, VT_TRI, 0x80); if (!r) return 1;
    int in = W(DA(5d54c8)) != 0; float px = F(esp + 0x454), a = F(in ? DA(5dd324) : DA(5dd328)) * px, d = F(in ? DA(5dd32c) : DA(5dd330)) * px - a, k = F(DA(58f47c));
    float su = (F(esp + 0x44c) + d) * k, sv = (F(esp + 0x450) + d) * k, u0 = F(esp + 0x444) + a, v0 = F(esp + 0x448) + a, ox = F(DA(a68f64)), oy = F(DA(a68f60));
    uint32_t spec = 0; for (uint32_t i = 0, v = r + 0x20, s = rec + 6; i < 3; i++, v += 0x20, s += 20) {
        W(v + 12) = 0; W(v) = bits(F(s) + ox); W(v + 4) = bits(F(s + 4) + oy); spec |= lit(v, W(s + 16), 1);
        if (flags & 0x10) W(v + 16) = 0xffffffffu;
        if (flags & 0x40) W(v + 16) = (W(v + 16) & 0xffffff) | 0xaa000000u;
        W(v + 24) = bits((float)I(s + 8) * su + u0); W(v + 28) = bits((float)I(s + 12) * sv + v0);
    }
    W(r + 0x18) = W(esp + 0x440); W(r + 0xc) = flags | 0x80 | (spec ? 8 : 0); W(r + 4) = KNOWN; if (old) lean_check(old, r, 0); return 1;
}
static void add_face(uint32_t face, const uint32_t v[3], int32_t bias, uint32_t c, const uint32_t i[3], uint32_t id) {
    uint32_t r = W(DA(75d508)); if (W(DA(75d504)) <= r) return;
    W(DA(75d508)) = r + 0x46;
    int32_t z = I(v[0] + 8), k = (int32_t)(((uint32_t)z + W(v[1] + 8) + W(v[2] + 8) + 0x15000u) * 85u) >> 8;
    if (k < 0x40) k = 0; else { k = (k >> 4) + bias; if (k > 0xe00) k = 0xe00; if (k < 0) k = 0; }
    if (z > -0xd00 && !(c & 0xff000000u)) { c += (uint32_t)((int32_t)((uint32_t)(-0xd00 - z) << 5) / 0x2000); if ((int32_t)c < 1) c = 1; }
    uint32_t h = DA(75d50c) + (uint32_t)k * 4; H(r) = 6; W(r + 2) = W(h); W(h) = r;
    B(r + 0x45) = B(face + 7); B(r + 0x44) = (uint8_t)(B(face + 2) + 1); H(r + 0x42) = (uint16_t)id;
    for (int n = 0; n < 3; n++) { uint32_t d = r + 6 + 20 * (uint32_t)n, f = face + 8 + i[n] * 8; W(d) = W(v[n] + 12); W(d + 4) = W(v[n] + 16); W(d + 8) = W(f); W(d + 12) = W(f + 4); W(d + 16) = c; }
    if (g_stereo && lean_now) { uint16_t *q = deep_of(r, pool); if (q) for (int n = 0; n < 3; n++) q[n] = deep16(I(v[n] + 8)); }
}
void face_add(CPU *R, void (*orig)(CPU *)) { PROFILE(0xaa)              // (face, vertices[], bias, colour, i, j, k, object)
    uint32_t vs = ARG(1), i[3] = {ARG(4) & 0xff, ARG(5) & 0xff, ARG(6) & 0xff}, v[3];
    for (int n = 0; n < 3; n++) v[n] = W(vs + i[n] * 4);
    add_face(ARG(0), v, (int32_t)ARG(2), ARG(3), i, ARG(7)); RET(0);
}
void sky_grid(CPU *R, void (*orig)(CPU *)) { PROFILE(0xab)              // (angle, x, y): 26 x 81 points turned round
    int32_t c = I(DA(5de5e8) + ARG(0) * 4), s = I(DA(5ddde8) + ARG(0) * 4); uint32_t x0 = ARG(1), y0 = ARG(2);
    const int32_t *in = (const int32_t *)PTR(DA(d01140));
    for (uint32_t row = DA(cfc340); row <= DA(d00e40); row += 0x300) {
        uint32_t *o = (uint32_t *)PTR(row);
        for (int n = 81; n--; in += 2, o += 2) {
            int32_t x = (int32_t)((uint32_t)in[0] << 9), y = (int32_t)((uint32_t)in[1] << 9);
            o[0] = (uint32_t)(((int64_t)x * c) >> 16) + (uint32_t)(((int64_t)y * s) >> 16) + x0;
            o[1] = (uint32_t)(((int64_t)y * c) >> 16) - (uint32_t)(((int64_t)x * s) >> 16) + y0;
        }
    }
    RET(0);
}

// The stages of a picture and of a turn, for the log (stage() in plat3ds.c)
static void stage_out(int *o) { stage(*o); }
#define STAGE(k) int so_ __attribute__((cleanup(stage_out))) = stage(k)
void picture(CPU *R, void (*orig)(CPU *)) { STAGE(ST_PREPARE); orig(R); }
void landscape(CPU *R, void (*orig)(CPU *)) { stage(ST_LAND); orig(R); stage(ST_2D); }
void walk(CPU *R, void (*orig)(CPU *)) { STAGE(ST_OBJECTS); orig(R); }
// The turn is a list of calls: each is timed by itself (frame_rec in plat3ds.c)
uint32_t turn_us[24], turn_count; static int turn_k; static uint64_t turn_t;
int turn_part(CPU *R, uint32_t esp, uint32_t esi) { uint64_t t = svcGetSystemTick(); if (turn_k < 24) turn_us[turn_k++] += (uint32_t)((t - turn_t) / 268); turn_t = t; return 0; }
int turn_begin(CPU *R, uint32_t esp, uint32_t esi) { stage(ST_TURN); turn_k = 0; turn_count++; turn_t = svcGetSystemTick(); return 0; }
int turn_end(CPU *R, uint32_t esp, uint32_t esi) { turn_part(R, esp, esi); stage(ST_REST); return 0; }
void list_sort(CPU *R, void (*orig)(CPU *)) { PROFILE(0xa5) STAGE(ST_SORT);
    uint32_t t = R->ecx;
    W(t + 0x248046) = 0;
    thiscall(R, DA(460970), DA(993080)); thiscall(R, DA(460970), DA(9a7920)); thiscall(R, DA(460970), DA(a50320));
    uint32_t heads = t + 0x24502e;
    for (uint32_t i = 0, n = W(DA(a6910c)); i <= n; i++) W(heads + i * 4) = 0;
    uint32_t end = W(t + 0x20002a), cfg = W(DA(afc2f4)), m1 = W(cfg + 0x6cc), m2 = W(cfg + 0x6d0), opaque = 0, tail = 0, head = 0, count = 0, last = 0; others = lands = 0; memset(tile_head, 0, sizeof tile_head);
    uint32_t keep = W(DA(5d56ec)), set = W(DA(5d56e8)), c1 = m1 == 1 ? 4 : m1 == 2 ? 1 : m1 == 4 ? 2 : 0, c2 = m2 == 1 ? 4 : m2 == 2 ? 1 : m2 == 4 ? 2 : 0;
    float z = flt(0x3f7fbe77), dz = F(DA(58f4ec));
    W(DA(59df7c)) = 1; list_stereo = g_stereo && nseg;
    if (list_stereo) {      // before the walk: the sky; its last list, the nearest: whatever comes after it, on the screen
        float *f = far_of[half]; int n = H(t + 0x1c), i = 0; if (n > 65536 / 8) n = 65536 / 8; near_z = I(DA(87ca64)); if (near_z < 256) near_z = 256;
        for (int g = 0; g <= nseg; g++) { int e = g < nseg ? segs[g].at : n; float w = !g ? 0 : segs[g - 1].k <= 1 ? 1 : apart(segs[g - 1].k * 16); if (e > n) e = n; for (; i < e; i++) f[i] = w; }
    }
    if (H(t + 0x1c) != W(t + 0x18)) {
        W(t + 0x10) = end - arena(t);
        for (uint32_t r = arena(t), size; r < end; r += size) {
            uint32_t vt = W(r);
            if (vt == VT_TRI) { size = 0x80; if (W(r + 4) != KNOWN && (W(r + 0x74) | W(r + 0x54) | W(r + 0x34))) W(r + 0xc) |= 8; W(r + 4) = 0; }
            else if (vt == VT_TILE) {      // no texture to look at: straight into the chain of its sheet
                uint32_t f = ((W(r + 0xc) & ~7u) & keep) | set, i = W(r + 0x18) * 2 + (f >> 3 & 1); lands++; W(r + 0x14) = bits(z); z -= dz; count++; opaque++; tile_f[i & 1] = f; W(r + 4) = tile_head[i]; tile_head[i] = r; size = 0x20; continue;
            }
            else if (vt <= VT_FACE) { size = 0x20; W(r + 4) = 0; lands++; }
            else if (vt == VT_QUAD) size = 0xa0;
            else if (vt == VT_ATLASTRI) {
                uint32_t n = W(DA(a50320) + W(r + 0x80) * 4 + 0x2014); size = 0x84; W(r + 0x18) = n ? W(W(n) + 0xc) : 0;
                if (n) { float w = F(n + 12), hh = F(n + 16), x = F(n + 4), y = F(n + 8); for (uint32_t v = r + 0x38; v < r + 0x98; v += 0x20) { W(v) = bits(F(v) * w + x); W(v + 4) = bits(F(v + 4) * hh + y); } }
            }
            else { size = thiscall(R, W(vt), r); if (!size) rt_fatal("draw list"); if (vt != VT_ATLASQUAD && vt != VT_SPRITE && vt != VT_ATLASTRI) others++; }
            uint32_t f = W(r + 0xc), k = f & 0x40 ? m1 == 1 ? 5 : 1 : f & 2 ? c2 : f & 1 ? c1 : 0;
            f = (((f & ~7u) | k) & keep) | set; W(r + 0x10) = f; W(r + 0x14) = bits(z); z -= dz; count++;
            if (!(f & 3)) { uint32_t tex = W(r + 0x18), h = heads + (tex ? W(tex + 0x4c) * 4 : 0); uint32_t n = W(h); if (!n && tex) d3d_touch(tex); W(r + 4) = n; W(h) = r; opaque++; }
            else { uint32_t tex = W(r + 0x18); if (tex && tex != last) d3d_touch(last = tex); if (tail) W(tail + 8) = r; else head = r; tail = r; W(r + 8) = 0; }
        }
        W(t + 0x24805a) = count;
    }
    W(DA(59df80)) = opaque; W(t + 0x248032) = tail; W(t + 0x248036) = head;
    R->eax = 0; RET(0);
}

// ---------------- records -> vertices of the GPU ----------------
static int draw_stereo, draw_half;
static inline uint32_t flat_w(uint32_t z) {       // the number of the record is in its depth
    if (!draw_stereo) return 0x3f800000; static float z0, k; if (!k) { z0 = flt(0x3f7fbe77); k = 1 / F(DA(58f4ec)); }
    int i = (int)((z0 - flt(z)) * k + .5f); return i >= 0 && i < 65536 / 8 ? bits(far_of[draw_half][i]) : 0x3f800000;
}
static inline void emit(GpuVertex *o, uint32_t s, uint32_t z, uint32_t w) {
    uint32_t *d = (uint32_t *)o, a = w ? W(s) : bits((F(s) - 200) * (1 + 2 * EYE_ROOM / 400.0f) + 200), b = W(s + 4), c = W(s + 16), e = W(s + 20), f = W(s + 24), g = W(s + 28);
    d[0] = a; d[1] = b; d[2] = z; d[3] = w; d[4] = c; d[5] = e; d[6] = f; d[7] = g;
}
static void other(CPU *R, uint32_t t, uint32_t r) {     // texts and the like: the game's own code, then a copy
    uint32_t v = t + 0x20002e, x = t + 0x24002e;
    W(DA(a68f68)) = W(DA(a68f58)) = v; W(DA(a68f5c)) = W(DA(a68f6c)) = x; H(DA(a68f54)) = 0;
    thiscall(R, W(W(r) + 4), r);
    int nv = (int)(W(DA(a68f58)) - v) / 32, ni = (int)(W(DA(a68f6c)) - x) / 2; if (nv <= 0) return;
    GpuVertex *o; uint16_t *q; int b = gpu_room(nv, ni, &o, &q); if (b < 0) return;
    for (int i = 0; i < nv; i++) for (int k = 0; k < 8; k++) ((uint32_t *)&o[i])[k] = W(v + (uint32_t)(i * 32 + k * 4));
    for (int i = 0; i < ni; i++) q[i] = (uint16_t)(b + H(x + (uint32_t)i * 2));
}
// A picture moved by a part of a pixel may show the column beside it in its texture at one edge: its columns are drawn in by a hair
static inline void hair(GpuVertex *o) {
    float x0 = o[0].x, x1 = x0, u = 0; for (int i = 0; i < 4; i++) { if (o[i].x < x0) x0 = o[i].x; if (o[i].x > x1) x1 = o[i].x; u += o[i].u * .25f; }
    if (x1 - x0 < 1) return; float k = .3f / (x1 - x0); for (int i = 0; i < 4; i++) o[i].u += (u - o[i].u) * k;
}
static void sincos_of(float a, float *s, float *c) {      // 4096 directions: less than a tenth of a pixel off
    static float tab[5120]; if (tab[1024] == 0) for (int i = 0; i < 5120; i++) tab[i] = sinf((float)i * (6.28318531f / 4096));
    int i = (int)(a * (4096 / 6.28318531f) + (a < 0 ? -0.5f : 0.5f)) & 4095; *s = tab[i]; *c = tab[i + 1024];
}
static inline void light(uint32_t *c_, uint32_t *s, int glow) { uint32_t c = *c_, spec = 0;      // as lit()
    if (!(c & 0xff000000u)) {
        int32_t l = (int32_t)c; if (l >= 0x20) { l = 255; if (glow) { uint32_t i = (c - 32) * 5; if (i > 256) i = 256; spec = (((i * 0xfd) & 0xffffff00u) << 8) | ((i * 0xb9) & 0xff00u) | ((i * 0x35) >> 8); } } else l *= 8;
        c = 0xff000000u | (uint32_t)l * 0x10101u;
    }
    *c_ = c; *s = spec;
}
static inline void lean_vertices(uint32_t vt, uint32_t r, uint32_t z, uint32_t *d) {
    uint32_t rec = W(r + 0x1c), c, sp, w[3] = {0x3f800000, 0x3f800000, 0x3f800000}; float ox = list_ox, oy = list_oy;
    if (draw_stereo) { const uint16_t *q = deep_of(rec, list_pool); if (q && q[0]) for (int i = 0; i < 3; i++) w[i] = bits(apart(q[i])); else w[0] = w[1] = w[2] = flat_w(z); }
    if (vt == VT_LAND) {
        uint32_t k = W(rec + 0xe); const Look *l = (const Look *)(uintptr_t)(k & ~31u); const uint32_t *uv = (const uint32_t *)PTR(DA(5a2ff0) + B(rec + 0x45) * 24u);
        for (int i = 3; i--; d += 8, rec += 20, uv += 2) {
            c = W(rec + 0x16); light(&c, &sp, !(k & L_WATER)); d[0] = bits(F(rec + 6) + ox); d[1] = bits(F(rec + 10) + oy); d[2] = z; d[3] = w[2 - i]; d[4] = c; d[5] = sp;
            d[6] = bits(uv[0] ? l->ub : l->ua); d[7] = bits(uv[1] ? l->vb : l->va);
        }
    } else {
        const Mat *m = mat + list_pool * NMAT + H(rec); uint32_t f = m->flags, any = 0;
        for (int i = 3; i--; d += 8, rec += 20) {
            c = W(rec + 0x16); light(&c, &sp, 1); any |= sp; if (f & 0x10) c = 0xffffffffu; if (f & 0x40) c = (c & 0xffffff) | 0xaa000000u;
            d[0] = bits(F(rec + 6) + ox); d[1] = bits(F(rec + 10) + oy); d[2] = z; d[3] = w[2 - i]; d[4] = c; d[5] = sp; d[6] = bits((float)I(rec + 14) * m->su + m->u0); d[7] = bits((float)I(rec + 18) * m->sv + m->v0);
        }
        if (any && !(W(r + 0xc) & 8)) land_odd[1]++;
    }
}
static inline int sane(uint32_t f) { return (f & 0x7fffffffu) < 0x4f800000u; }       // under 4e9 (a point behind the camera is far out), and none of the numbers that are none
static uint32_t bad_records;
static void bad_record(uint32_t vt, uint32_t r, uint32_t p) {
    static uint32_t said; if (bad_records++ && said >= 12) return; said++;
    uint32_t a = W(DA(75d500)); fprintf(stderr, "[bad] kind %lu record %lx of list %lx (half %d), list pool %d, now pool %d lean %d, first pool %lx, second %lx + %lx, next free %lx:", (unsigned long)vt, (unsigned long)p, (unsigned long)r, half, list_pool, pool, lean_now, (unsigned long)a, (unsigned long)pool2, (unsigned long)pool_bytes, (unsigned long)W(DA(75d508)));
    for (uint32_t i = 0; i < 70; i++) fprintf(stderr, "%s%02x", i % 4 ? "" : " ", B(p + i)); fprintf(stderr, "\n");
}
static void lean_record(uint32_t vt, uint32_t r, uint32_t z) {
    // a record that something else has been written over: one such triangle covers the picture, and numbers like 1e31 may stop a real GPU
    uint32_t p = W(r + 0x1c); for (uint32_t i = 6; i < 66; i += 20) if (!sane(W(p + i)) || !sane(W(p + i + 4))) { bad_record(vt, r, p); return; }
    GpuVertex *o; uint16_t *q; int b = gpu_room(3, 3, &o, &q); if (b < 0) return;
    q[0] = (uint16_t)b; q[1] = (uint16_t)(b + 1); q[2] = (uint16_t)(b + 2); lean_vertices(vt, r, z, (uint32_t *)o);
}
// landcheck.txt: every triangle in both ways, compared
static void lean_check(uint32_t r, uint32_t old, uint32_t size) {
    list_ox = F(DA(a68f64)); list_oy = F(DA(a68f60)); list_pool = pool; uint32_t v[24], bad = 0, tex = W(old + 0x18), vt = W(old), fl = W(old + 0xc); lean_vertices(W(r), r, 0, v);
    float x = 0, y = 0, w = 1, h = 1; if (vt == VT_ATLASTRI) { uint32_t n = W(DA(a50320) + W(old + 0x80) * 4 + 0x2014); tex = W(W(n) + 0xc); x = F(n + 4); y = F(n + 8); w = F(n + 12); h = F(n + 16); }
    for (uint32_t i = 0; i < 3; i++) { uint32_t p = old + 0x20 + 0x20 * i, *q = v + 8 * i; if (q[0] != W(p) || q[1] != W(p + 4)) bad |= 1; if (q[4] != W(p + 16) || q[5] != W(p + 20)) bad |= 2; if (fabsf(flt(q[6]) - (F(p + 24) * w + x)) > 1e-5f || fabsf(flt(q[7]) - (F(p + 28) * h + y)) > 1e-5f) bad |= 4; }
    if (tex != W(r + 0x18)) bad |= 8; if (fl != W(r + 0xc)) bad |= 16;
    static uint32_t n[2][2], said, t; uint32_t k = W(r) == VT_FACE; n[k][bad != 0]++; if (bad && said < 40) { said++; fprintf(stderr, "[check] %s differs: %lx, kind %lx, flags %lx %lx, uv %g %g, %g %g, colour %lx %lx\n", k ? "face" : "land", (unsigned long)bad, (unsigned long)vt, (unsigned long)fl, (unsigned long)W(r + 0xc), flt(v[6]), flt(v[7]), F(old + 0x38) * w + x, F(old + 0x3c) * h + y, (unsigned long)v[4], (unsigned long)W(old + 0x30)); }
    if (++t % 200000 == 0) fprintf(stderr, "[check] land %lu alike, %lu not; faces %lu alike, %lu not\n", (unsigned long)n[0][0], (unsigned long)n[0][1], (unsigned long)n[1][0], (unsigned long)n[1][1]);
    (void)size;
}
static void record(CPU *R, uint32_t t, uint32_t r) {
    GpuVertex *o; uint16_t *q; uint32_t vt = W(r), z = W(r + 0x14); int b;
    if (vt <= VT_TILE) { lean_record(vt, r, z); return; }
    if (vt == VT_TRI || vt == VT_ATLASTRI) {
        for (uint32_t v = r + 0x20; v < r + 0x80; v += 0x20) if (!sane(W(v)) || !sane(W(v + 4))) { bad_record(vt, r, r); return; }
        if ((b = gpu_room(3, 3, &o, &q)) < 0) return;
        uint32_t fw = flat_w(z); for (uint32_t i = 0; i < 3; i++) { uint32_t v = r + 0x20 + 0x20 * i, m = W(v + 12); emit(o + i, v, z, draw_stereo && (m & 0xffff0000u) == DEEP_MARK ? bits(apart(m & 0xffff)) : fw); }
        q[0] = (uint16_t)b; q[1] = (uint16_t)(b + 1); q[2] = (uint16_t)(b + 2);
    } else if (vt == VT_QUAD || vt == VT_ATLASQUAD) {
        if ((b = gpu_room(4, 6, &o, &q)) < 0) return;
        uint32_t fw = flat_w(z); for (int i = 0; i < 4; i++) emit(o + i, r + 0x20 + 0x20 * (uint32_t)i, z, fw); if (draw_stereo) hair(o);
        q[0] = q[3] = (uint16_t)b; q[1] = (uint16_t)(b + 1); q[2] = q[4] = (uint16_t)(b + 2); q[5] = (uint16_t)(b + 3);
    } else if (vt == VT_SPRITE) {
        if ((b = gpu_room(4, 6, &o, &q)) < 0) return;
        float x = F(r + 0x24), y = F(r + 0x28), w = F(r + 0x46), h = F(r + 0x4a), a = w, c = 0, e = 0, d = h, zz = flt(z);
        if (W(r + 0x56)) { float s, k; sincos_of(F(r + 0x56), &s, &k); a = w * k; c = -w * s; e = h * s; d = h * k; x -= 0.5f * (e + a); y -= 0.5f * (d + c); }
        uint32_t col = W(r + 0x4e), sp = W(r + 0x52); float u0 = F(r + 0x36), v0 = F(r + 0x3a), u1 = F(r + 0x3e), v1 = F(r + 0x42);
        float sw_ = flt(flat_w(z));
        o[0] = (GpuVertex){x, y, zz, sw_, col, sp, u0, v0}; o[1] = (GpuVertex){x + a, y + c, zz, sw_, col, sp, u1, v0};
        o[2] = (GpuVertex){x + a + e, y + c + d, zz, sw_, col, sp, u1, v1}; o[3] = (GpuVertex){x + e, y + d, zz, sw_, col, sp, u0, v1};
        if (draw_stereo) hair(o);
        q[0] = q[5] = (uint16_t)b; q[1] = (uint16_t)(b + 1); q[2] = q[3] = (uint16_t)(b + 2); q[4] = (uint16_t)(b + 3);
    } else if (gpu_on_worker()) gpu_odd[3]++;                             // the game's own code runs on the first core only
    else other(R, t, r);
}
static CPU *flush_cpu; static uint32_t heads[1024], clear_head;
static void draw_list(void *a) {
    uint32_t t = (uint32_t)(uintptr_t)a, tex; CPU *R = flush_cpu;
    for (int h = 0; h < 2; h++) for (int s = 0; s < 8; s++) { uint32_t r = draw_tiles[2 * s + h]; if (r) d3d_batch_sheet(draw_tf[h], s); for (; r; r = W(r + 4)) lean_record(VT_LAND, r, W(r + 0x14)); }
    for (uint32_t f = 0; f < 1024; f++) {
        uint32_t r = heads[f]; if (!r) continue;
        tex = ~0u;
        for (; r; r = W(r + 4)) { uint32_t x = W(r + 0x18); if (x != tex) { tex = x; d3d_batch(f, x, 0); } record(R, t, r); }
    }
    uint32_t of = ~0u; tex = ~0u;
    for (uint32_t r = clear_head; r; r = W(r + 8)) {
        uint32_t x = W(r + 0x18), f = W(r + 0x10); if (x != tex || f != of) { tex = x; of = f; d3d_batch(f, x, 1); }
        record(R, t, r);
    }
}
void list_flush(CPU *R, void (*orig)(CPU *)) { PROFILE(0xa6) STAGE(ST_HAND);          // (percent of the list)
    uint32_t t = R->ecx, n = W(t + 0x24805a);
    if (lands ? 0 : ARG(0) != 100 || W(t + 0x248042) || W(t + 0x248062)) { gpu_sync(); orig(R); return; }
    if (n) {
        stage(ST_WAIT); gpu_picture_done(); if (others) gpu_sync(); stage(ST_HAND);
        for (uint32_t f = 0; f < 1024; f++) heads[f] = W(t + 0x24402e + f * 4);
        clear_head = W(t + 0x248036); flush_cpu = R; list_ox = F(DA(a68f64)); list_oy = F(DA(a68f60)); list_pool = pool; draw_stereo = list_stereo; draw_half = half; memcpy(draw_tiles, tile_head, sizeof tile_head); memcpy(draw_tf, tile_f, sizeof tile_f); d3d_list_begin();
        W(t + 0x248062) = n; W(DA(59df84)) = 0; W(DA(9858f4)) = 1; W(DA(59df8c)) = 0; W(DA(59df90)) = 0;
        if (others || !gpu_post_list(draw_list, (void *)(uintptr_t)t)) draw_list((void *)(uintptr_t)t); else { gpu_arena(half, 1); if (lean_now) gpu_arena(2 + pool, 1); }
    }
    R->eax = 0; RET(1);
}

// ---------------- the landscape ----------------
typedef struct { int32_t m[9], cx, cy, bend, s, sx, sy, near_, one; float fx, fy; } Cam;
static void camera(Cam *c) {
    static const uint8_t o[9] = {0x00, 0, 0x08, 0x0c, 0x10, 0x14, 0x18, 0x1c, 0x20};
    for (int i = 0; i < 9; i++) c->m[i] = I(DA(74a354) + o[i]);
    uint32_t v = W(DA(afc2f4));
    c->bend = I(DA(87ca5c)); c->s = I(W(DA(74a350)) + 0x2a); c->sx = B(v + 0xcf8); c->sy = B(v + 0xcfc); c->near_ = I(DA(87ca64)); c->one = B(DA(87ca68));
    c->fx = F(v + 0xd00); c->fy = F(v + 0xd04); c->cx = SH(DA(87caa4)); c->cy = SH(DA(87caa6));
}
static inline void transform(const Cam *c, uint32_t v) {
    int32_t x = I(v), y = I(v + 4), z = I(v + 8);
    int32_t X = (z * c->m[2] + x * c->m[0]) >> 14, Y = (z * c->m[5] + y * c->m[4] + x * c->m[3]) >> 14, Z = (z * c->m[8] + y * c->m[7] + x * c->m[6]) >> 14;
    int32_t d = 4 * (Z * Z + X * X);
    Y -= (int16_t)(((int64_t)d * c->bend) >> 32);
    int32_t px = (c->s * X) >> ((16 - c->sx) & 31), py = (Y * c->s) >> ((16 - c->sy) & 31), dz = Z + c->near_; float fx, fy;
    if (dz > 0) { float q = (float)(1u << ((c->one + 16) & 31)) * (1 / 65536.0f) / (float)dz; fx = (float)px * q; fy = (float)py * q; }
    else { fx = (float)-(c->cx << ((c->sx + 0x64) & 31)); fy = (float)-(c->cy << ((c->sy + 0x64) & 31)); }
    W(v) = (uint32_t)X; W(v + 4) = (uint32_t)Y; W(v + 8) = (uint32_t)Z;
    W(v + 12) = bits(c->fx * fx + (float)c->cx); W(v + 16) = bits((float)c->cy - c->fy * fy);
}
// 586000: the root of a whole number, rounded down (the game divides three times on average for it; build3ds/dt/sqat.py: the same for
// all numbers tried). 586074: the angle of a direction, 2048 to the full circle, from the table of the first eighth.
static uint32_t small_seen, small_bad; static void small_check(CPU *R, void (*orig)(CPU *), void (*mine)(CPU *, void (*)(CPU *)));
void whole_root(CPU *R, void (*orig)(CPU *)) { PROFILE(0xb3)
    if (checking > 0 && orig) { small_check(R, orig, whole_root); return; }
    double d = (double)ARG(0);
#ifdef __arm__
    __asm__("vsqrt.f64 %P0, %P1" : "=w"(d) : "w"(d));
#else
    d = __builtin_sqrt(d);
#endif
    R->eax = (uint32_t)d; R->esp += 4;
}
void angle_of(CPU *R, void (*orig)(CPU *)) { PROFILE(0xb4)
    if (checking > 0 && orig) { small_check(R, orig, angle_of); return; }
    int32_t x = (int32_t)ARG(0), y = (int32_t)ARG(1); uint32_t a, b, q, v; R->esp += 4;
    if (!x && !y) { R->eax = 0; return; }
    a = x < 0 ? -(uint32_t)x : (uint32_t)x; b = y < 0 ? -(uint32_t)y : (uint32_t)y;
    int steep = (int32_t)a < (int32_t)b; if (steep) { q = a; a = b; b = q; }
    q = (uint32_t)((double)(b << 8) / (double)a); v = H(DA(5861b4) + q * 2);
    if (x >= 0) v = y >= 0 ? (steep ? 0x400 - v : 0x200 + v) : (steep ? v : 0x200 - v);
    else v = y >= 0 ? (steep ? 0x400 + v : 0x600 - v) : (steep ? 0x800 - v : 0x600 + v);
    R->eax = (q & 0xffff0000u) | (v & 0x7ff);
}
static void small_check(CPU *R, void (*orig)(CPU *), void (*mine)(CPU *, void (*)(CPU *))) {
    CPU c = *R; uint32_t a = ARG(0), b = ARG(1); mine(&c, NULL); orig(R); small_seen++;
    if ((c.eax != R->eax || c.esp != R->esp || c.ecx != R->ecx || c.edx != R->edx || c.ebx != R->ebx) && small_bad++ < 10) fprintf(stderr, "[check] small %s(%lx, %lx): %lx, not %lx\n", mine == angle_of ? "angle" : "root", (unsigned long)a, (unsigned long)b, (unsigned long)c.eax, (unsigned long)R->eax);
    if (small_seen % 20000 == 0) fprintf(stderr, "[check] small %lu tried, %lu not alike\n", (unsigned long)small_seen, (unsigned long)small_bad);
}
void vertex_transform(CPU *R, void (*orig)(CPU *)) { PROFILE(0xb1) Cam c; camera(&c); transform(&c, ARG(0)); RET(0); }

extern uint32_t land_count[4];
#ifdef FINE
#define FSTAGE(k) STAGE(k);
#else
#define FSTAGE(k)
#endif
void land_row(CPU *R, void (*orig)(CPU *)) { PROFILE(0xa1) FSTAGE(ST_ROWS)            // the vertices of one row
    uint32_t p = W(DA(761088)); int s0 = SH(p), e0 = SH(p + 2), s1 = SH(p + 4), e1 = SH(p + 6), s, e;
    if (s0 && s1) { s = s0 < s1 ? s0 : s1; e = e0 > e1 ? e0 : e1; } else if (s0) { s = s0; e = e0; } else { s = s1; e = e1; }
    W(DA(87ca54)) = (uint32_t)(e - s);
    if (e != s) {
        uint32_t v = W(DA(75d4fc)) + (uint32_t)s * 32, col = (uint8_t)((uint32_t)s * 2 + B(DA(87ca88))), x = ((uint32_t)s << 8) + W(DA(87ca80)), y = W(DA(87ca7c));
        int n = e - s + 1, wraps = (int)col + n * 2 >= 256;
        B(DA(87ca8a)) = (uint8_t)col; uint32_t w = H(DA(87ca8a)) & 0xff00u, sea = W(DA(5d45bc)), a = W(DA(89d188)) & 0xff; a *= 257;
        Cam c; camera(&c); land_count[0] += (uint32_t)n;
        for (int i = 0; i < n; i++, v += 32, x += 256, col = (col + 2) & 255) {
            uint32_t tile = tile_of(w | col), k = DA(5aa328) + (B(tile + 12) & 15u) * 14, f = B(k), look = 0;
            W(v) = x; W(v + 8) = y;
            if ((f & 1) || ((f & 0x3c) && (B(k + 13) & 0x80))) { W(v + 4) = (uint32_t)SH(tile + 4); W(v + 20) = (H(tile + 8) >> 10) + 0x20u; }
            else {
                uint32_t pos = ((w & 0xfe00) | (col & 0xfe)) * 8; int h = B(sea + ((pos - a + 0x4c) & 0xffff)) + B(sea + ((pos + a) & 0xffff)), l = (h >> 4) + 16;
                W(v + 4) = (uint32_t)(h >> 3); W(v + 20) = (uint32_t)(l > 32 ? 32 : l); look = 0x80;
            }
            uint32_t t0 = W(tile); if ((t0 & 0x200) && !(t0 & 0x100000)) look |= 0x40;
            W(v + 24) = look; transform(&c, v);
        }
        if (n > 0) { W(DA(87ca54)) = 0; if (wraps) B(DA(87ca8a)) = (uint8_t)col; } else W(DA(87ca54)) = (uint32_t)n;
        W(DA(87ca78)) = x;
    }
    RET(0);
}

typedef struct { int32_t w, h; } Edge;                  // the picture's right and bottom, as the bits of floats: those compare like integers
static inline Edge edges(void) { return (Edge){(int32_t)bits((float)(SH(DA(87ca90)) + (g_stereo ? EYE_ROOM : 0))), (int32_t)bits((float)SH(DA(87ca92)))}; }
static inline uint32_t outside(Edge e, uint32_t v) {
    int32_t x = I(v + 12), y = I(v + 16);
    return ((uint32_t)x > (g_stereo ? 0xc1200000u : 0x80000000u) ? 2u : x >= e.w ? 4u : 0u) | (y >= e.h ? 16u : 0u);
}
static inline float turn(uint32_t a, uint32_t b, uint32_t c) {
    float bx = F(b + 12), by = F(b + 16);
    return (F(c + 16) - by) * (bx - F(a + 12)) - (F(c + 12) - bx) * (by - F(a + 16));
}
void tri_turn(CPU *R, void (*orig)(CPU *)) { PROFILE(0xac)            // (a, b, c): > 0 if it faces us and is not wholly outside
    uint32_t a = ARG(0), b = ARG(1), c = ARG(2); Edge e = edges();
    float r = (outside(e, a) & outside(e, b) & outside(e, c)) ? 0 : turn(a, b, c);
    R->ftop = (R->ftop - 1) & 7; R->st[R->ftop] = r; RET(0);
}

uint32_t land_count[4];     // for the log: points, tiles, triangles
typedef struct { uint32_t next, end, far_, near_; int32_t light; uint32_t gain; } Pool;
static void pool_get(Pool *p) { p->next = W(DA(75d508)); p->end = W(DA(75d504)); p->far_ = W(DA(87cbc4)); p->near_ = W(DA(87cbb8)); p->light = I(DA(89ce45)); p->gain = (uint32_t)B(DA(89ce41)) << 8; }
static void pool_put(const Pool *p) { W(DA(75d508)) = p->next; W(DA(87cbc4)) = p->far_; W(DA(87cbb8)) = p->near_; }
static inline uint32_t shade(const Pool *p, uint32_t v, int32_t z) {
    int32_t d = z - p->light; if (d <= 0) return W(v + 20);
    d = (int32_t)(((int64_t)d * d) >> 16); d = (int32_t)(((int64_t)d * (int32_t)p->gain) >> 16); if (d < 0) d = 0; if (d > 32) d = 32;
    return W(v + 20) - (uint32_t)d;
}
static uint32_t add_tri(Pool *p, uint32_t a, uint32_t b, uint32_t c, uint32_t how) {      // a record of 70 bytes in the list of its distance
    uint32_t r = p->next; if (p->end <= r) return 0;
    p->next = r + 0x46;
    int32_t za = I(a + 8), zb = I(b + 8), zc = I(c + 8), k = (int32_t)(uint32_t)(((uint32_t)za + (uint32_t)zb + (uint32_t)zc + 0x15000u) * 85u) >> 8;
    if ((W(a + 24) | W(b + 24) | W(c + 24)) & 0x40) k += 0x100;
    k = k < 0x40 ? 0 : k >> 4; if (k > 0xe00) k = 0xe00;
    if (p->far_ < (uint32_t)k) p->far_ = (uint32_t)k; if (p->near_ > (uint32_t)k) p->near_ = (uint32_t)k;
    uint32_t h = DA(75d50c) + (uint32_t)k * 4; H(r) = 0; W(r + 2) = W(h); W(h) = r; W(r + 0xe) = 0; B(r + 0x45) = (uint8_t)how;
    W(r + 6) = W(a + 12); W(r + 10) = W(a + 16); W(r + 0x16) = shade(p, a, za);
    W(r + 0x1a) = W(b + 12); W(r + 0x1e) = W(b + 16); W(r + 0x2a) = shade(p, b, zb);
    W(r + 0x2e) = W(c + 12); W(r + 0x32) = W(c + 16); W(r + 0x3e) = shade(p, c, zc);
    if (g_stereo && lean_now) { uint16_t *q = deep_of(r, pool); if (q) q[0] = deep16(za), q[1] = deep16(zb), q[2] = deep16(zc); }
    return r;
}
void land_tri(CPU *R, void (*orig)(CPU *)) { PROFILE(0xad) Pool p; pool_get(&p); R->eax = add_tri(&p, ARG(0), ARG(1), ARG(2), ARG(3)); pool_put(&p); RET(0); }

static inline void note(uint32_t rec, uint32_t kind, uint32_t v, uint32_t col, uint32_t row, uint32_t corner) {   // which tile the triangle is of
    uint32_t i = W(DA(87ca20)), q = DA(76108c) + i * 8; W(DA(87ca20)) = i + 1; H(rec + 0x42) = (uint16_t)i; B(rec + 0x44) = (uint8_t)kind;
    B(q) = (uint8_t)col; B(q + 1) = (uint8_t)row; H(q + 2) = (uint16_t)(int32_t)F(v + 12); H(q + 4) = (uint16_t)(int32_t)F(v + 16); B(q + 6) = (uint8_t)corner;
}
// What land_record finds out for every triangle, here for a tile. 0: the game's own code must do it
static uint32_t tile_look(uint32_t tile, uint32_t row, uint32_t col, uint32_t *tex) {
    if (nlook >= NLOOK) { land_odd[0]++; return 0; }
    uint32_t cx = col >> 1, cy = row >> 1; Look *l = look + pool * NLOOK + nlook;
    if (B(DA(5aa328) + (B(tile + 12) & 15u) * 14) & 2) {
        l->ua = (float)(cx & 7) * 0.125f; l->va = (float)(cy & 7) * 0.125f; l->ub = l->ua + 0.125f; l->vb = l->va + 0.125f; *tex = DA(992f00); nlook++; return (uint32_t)(uintptr_t)l | L_WATER;
    }
    if (B(tile + 2) & 4) return 0;
    uint32_t how = B(DA(895da7)), node = 0, step = 8, ready = 0; float x = 0, y = 0, w = 1, h = 1;
    if (!(how & 0x40)) {
        int s = SH(W(DA(9bcfc8)) + (cy * 128 + cx) * 2);
        if (s != -1 && (B(W(DA(9bcfd8)) + (uint32_t)(s * 8) + 2) & 4)) { ready = 1; *tex = W(DA(749b60)) ? W(DA(a30720)) : W(DA(a30720) + (uint32_t)(s * 28)); step = how & 0x80 ? 32 : 16; }
    }
    if (!ready) {
        uint32_t a = DA(a50320); node = cy * 128 + cx + 1; uint32_t n = W(a + node * 4 + 0x2014); if (!n) return 0;   // the game makes it
        W(n + 0x38) = W(a + 0x1443c); *tex = W(W(n) + 0xc); x = F(n + 4); y = F(n + 8); w = F(n + 12); h = F(n + 16);
    }
    float ua = 0, ub = 1;
    int sh = -1; float uv[4]; static int own = -1; if (own < 0) own = access("/3ds/populous/nosheet.txt", F_OK) == 0;
    if (!node && !own && checking <= 0 && (sh = d3d_cell(*tex, uv)) >= 0) { *tex = (uint32_t)sh; x = uv[0]; y = uv[1]; w = uv[2]; h = uv[3]; }
    if (!W(W(DA(afc2f4)) + 0x6d4)) { int in = W(DA(5d54c8)) != 0; float k = 1.0f / (float)step; ua = F(in ? DA(5dd324) : DA(5dd328)) * k; ub = F(in ? DA(5dd32c) : DA(5dd330)) * k + 1; }
    l->ua = ua * w + x; l->ub = ub * w + x; l->va = ua * h + y; l->vb = ub * h + y; nlook++;
    return (uint32_t)(uintptr_t)l | (node ? 0 : L_HOT) | (sh >= 0 ? L_SHEET : 0) | (SH(tile + 4) > 0x200 ? L_HIGH : 0);
}
static inline int hot(uint32_t r) { return I(r + 0x16) > 32 || I(r + 0x2a) > 32 || I(r + 0x3e) > 32; }
void land_tris(CPU *R, void (*orig)(CPU *)) { PROFILE(0xa2) FSTAGE(ST_TRIS)           // the triangles between two rows of vertices
    uint32_t p = W(DA(761088)); int s = SH(p), n = SH(p + 2) - s;
    uint32_t a = W(DA(75d4f8)) + (uint32_t)s * 32, b = W(DA(75d4fc)) + (uint32_t)s * 32, col = (uint8_t)((uint32_t)s * 2 + B(DA(87ca88))), x = ((uint32_t)s << 8) + W(DA(87ca80));
    uint32_t row = (uint8_t)(B(DA(87ca8b)) - 2), mode = B(DA(895da8)); W(DA(87ca54)) = (uint32_t)n; B(DA(87ca8a)) = (uint8_t)col; W(DA(87ca78)) = x;
    if (n > 0) {
        land_count[1] += (uint32_t)n;
        Pool P; pool_get(&P); int quick = lean_now && !(mode & 12); float mx = (float)SH(DA(87caa0)), my = (float)SH(DA(87caa2)); Edge e = edges(); uint32_t oa = outside(e, a), ob = outside(e, b);
        for (; n > 0; n--, a += 32, b += 32, col = (col + 2) & 255, x += 256) {
            uint32_t tile = tile_of(row << 8 | col), t0 = W(tile), r1 = 0, r2 = 0, oc = outside(e, a + 32), od = outside(e, b + 32), flat = mode & 8;   // a c above, b d below
            if (mode & 4) { W(DA(87ca4c))++; if (t0 & 8) W(DA(87ca50))++; }
            if (H(tile + 6)) { W(DA(87ca54)) = (uint32_t)n; B(DA(87ca8a)) = (uint8_t)col; W(DA(87ca78)) = x; pool_put(&P); int o_ = stage(ST_THINGS); guest_call(R, DA(46ec80), 1, tile); stage(o_); pool_get(&P); }
            if (!(oa & ob & oc & od) && !(flat && (B(DA(5aa328) + (B(tile + 12) & 15u) * 14) & 0x3e))) {
                if (!(t0 & 1)) {
                    if (!(oa & ob & od) && (flat || turn(a, b, b + 32) > 0)) r1 = add_tri(&P, a, b, b + 32, 0);
                    if (!(od & oc & oa) && (flat || turn(b + 32, a + 32, a) > 0)) r2 = add_tri(&P, b + 32, a + 32, a, 2);
                    if (r1) note(r1, 0, a + 32, col, row, 0);
                    if (r2) note(r2, 1, b, col, row, 2);
                } else {
                    if (!(oc & oa & ob) && (flat || turn(a + 32, a, b) > 0)) r1 = add_tri(&P, a + 32, a, b, 3);
                    if (!(ob & od & oc) && (flat || turn(b, b + 32, a + 32) > 0)) r2 = add_tri(&P, b, b + 32, a + 32, 1);
                    if (r1) note(r1, 2, b + 32, col, row, 1);
                    if (r2) note(r2, 3, a, col, row, 3);
                }
            }
            t0 = W(tile); uint32_t how = 0;
            if (t0 & 0x2001c80) {
                if (t0 & 0x880) { W(DA(87ca54)) = (uint32_t)n; B(DA(87ca8a)) = (uint8_t)col; W(DA(87ca78)) = x; if (!guest_call(R, DA(44b060), 0)) how = 1 | (W(tile) & 0x180); }
                else if ((t0 & 0x400) && (int)(B(tile + 11) & 15) - (int8_t)B(DA(89c6f0)) == 1) how = 1 | 0x400;
                if (how) { W(DA(87ca54)) = (uint32_t)n; B(DA(87ca8a)) = (uint8_t)col; W(DA(87ca78)) = x; pool_put(&P); guest_call(R, DA(474ba0), 6, tile, r1, r2, a, b, how & ~1u); pool_get(&P); }
            }
            if (quick && (r1 | r2) && !how) {
                float x0 = F(a + 12) - mx, x1 = F(b + 12) - mx, x2 = F(a + 44) - mx, x3 = F(b + 44) - mx, y0 = F(a + 16) - my, y1 = F(b + 16) - my, y2 = F(a + 48) - my, y3 = F(b + 48) - my;
                land_count[2] += (r1 != 0) + (r2 != 0);
                if ((spread(x0, x1, x2, 2) && (x3 > 2) == (x0 > 2) && (x3 < -2) == (x0 < -2)) || (spread(y0, y1, y2, 2) && (y3 > 2) == (y0 > 2) && (y3 < -2) == (y0 < -2))) {     // not under the cursor
                    uint32_t tex = 0, l = tile_look(tile, row, col, &tex);
                    if (l) { uint32_t k = l & ~(uint32_t)L_HOT; if (r1) { W(r1 + 0xe) = k | (l & L_HOT && hot(r1)); W(r1 + 0x12) = tex; } if (r2) { W(r2 + 0xe) = k | (l & L_HOT && hot(r2)); W(r2 + 0x12) = tex; } }
                }
            }
            oa = oc; ob = od;
        }
        pool_put(&P); W(DA(87ca54)) = 0; B(DA(87ca8a)) = (uint8_t)col; W(DA(87ca78)) = x;
    }
    RET(0);
}

// 4be330 keeps the textures of the tiles, 512 of them, in the order of their last use: from the nearest triangle to the farthest it
// puts each one's tile to the end of a chain and notes those without a texture. It read every record of the landscape and all 3585
// lists; the lists nearer than the first and farther than the last triangle are left out here.
#define FETCH(p) __builtin_prefetch(PTR(p))
uint32_t at_result; int tile_use(CPU *R, uint32_t esp, uint32_t esi) { PROFILE(0xb5)
    uint32_t T = W(DA(9bcfc8)), N = W(DA(9bcfd8)), out = W(DA(9bcda4)), head = W(DA(9bcfbc)), tail = W(DA(9bcfc0)), all = B(DA(895da8)) & 4, from = W(DA(87cbb8)), to = W(DA(87cbc4)); int left = 512, missing = 0;
    if (to > 0xe00) to = 0xe00;
    for (uint32_t h = DA(75d50c) + from * 4; from <= to && left > 0; from++, h += 4) for (uint32_t r = W(h), next; r && left > 0; r = next) {
        next = W(r + 2); if (B(r)) continue; if (next) FETCH(next);
        uint32_t q = DA(76108c) + H(r + 0x42) * 8u, c = B(q), w = B(q + 1);
        uint32_t cx = c >> 1, cy = w >> 1, t = T + (cy * 128 + cx) * 2; int s = SH(t); if (s == -2) continue;
        uint32_t n = N + (uint32_t)(s * 8); if (s != -1 && (B(n + 2) & 1)) continue;                      // the other half of a tile already seen
        if (!all && (B(DA(5aa328) + (B(tile_of(w << 8 | c) + 12) & 15u) * 14) & 2)) continue;
        left--;
        if (s == -1) { B(out) = (uint8_t)cx; B(out + 1) = (uint8_t)cy; out += 2; missing++; H(t) = 0xfffe; continue; }
        B(n + 2) |= 1; if ((uint32_t)s == tail) continue;
        uint32_t prev = H(n + 4), nx = H(n + 6); H(N + (uint32_t)((int16_t)nx * 8) + 4) = (uint16_t)prev;
        if ((uint32_t)s == head) head = (uint32_t)(int32_t)(int16_t)nx; else H(N + (uint32_t)((int16_t)prev * 8) + 6) = (uint16_t)nx;
        H(N + tail * 8 + 6) = (uint16_t)s; H(n + 4) = (uint16_t)tail; H(n + 6) = 0xffff; tail = (uint32_t)s;
    }
    W(DA(9bcfbc)) = head; W(DA(9bcfc0)) = tail; at_result = (uint32_t)missing; return 1;
}
// 4673b0 goes through the 3585 lists from the farthest on: here to the next one with something in it
int walk_next(CPU *R, uint32_t esp, uint32_t esi) {
    last_rec = 0; uint32_t p = W(esp + 0x150), n = W(esp + 0x30), k = n; while (k > 1 && !W(p)) { p -= 4; k--; }
    if (k != n) { W(esp + 0x150) = p; W(esp + 0x30) = k; }
    if (g_stereo && nseg < NSEG) { segs[nseg].at = H(W(DA(5ce0bc)) + 0x1c); segs[nseg++].k = (uint16_t)((p - DA(75d50c)) / 4); }
    return 0;
}

extern uint32_t object_none; static int object_cut_check; uint32_t object_wrong;
// ---------------- objects: loops of 4708d0 (POPTB_AT), its variables at esp ----------------
#define VERTS DA(74daf8)
// The game sends every object of the 1400 tiles around the camera through all of its sums, though no more than 300 of those can be
// seen, and throws the faces away one by one. Here a ball around the object is held against the sides of the picture first.
uint32_t object_seen, object_cut, object_none;
static struct Ball { uint32_t hdr, s; int n; float r; } balls[256];
static float ball(uint32_t hdr) {      // the farthest point of a model from its middle
    uint32_t s = W(hdr + 0x18), i = (hdr >> 2 ^ hdr >> 10) & 255; int n = SH(hdr + 4);
    if (balls[i].hdr == hdr && balls[i].s == s && balls[i].n == n) return balls[i].r;
    float most = 0; for (int k = 0; k < n; k++) { float x = (float)SH(s + (uint32_t)k * 6), y = (float)SH(s + (uint32_t)k * 6 + 2), z = (float)SH(s + (uint32_t)k * 6 + 4), q = x * x + y * y + z * z; if (q > most) most = q; }
    balls[i].hdr = hdr; balls[i].s = s; balls[i].n = n; return balls[i].r = sqrtf(most);
}
static int beyond(const Cam *c, float x, float y, float z, float r) {
    const float u = 1.0f / 16384; const int32_t *m = c->m; float m0 = (float)m[0] * u, m2 = (float)m[2] * u, m3 = (float)m[3] * u, m4 = (float)m[4] * u, m5 = (float)m[5] * u, m6 = (float)m[6] * u, m7 = (float)m[7] * u, m8 = (float)m[8] * u;
    float X = z * m2 + x * m0, Y = z * m5 + y * m4 + x * m3, Z = z * m8 + y * m7 + x * m6, big = m0 * m0 + m2 * m2, b2 = m3 * m3 + m4 * m4 + m5 * m5, b3 = m6 * m6 + m7 * m7 + m8 * m8; if (b2 > big) big = b2; if (b3 > big) big = b3;
    Y -= (float)(int16_t)(int32_t)((Z * Z + X * X) * 4 * (float)c->bend * (1 / 4294967296.0f));
    r = r * 1.2f * sqrtf(big) + 48;                                    // some room for the bend of the world and for what stands on it
    float D = Z + (float)c->near_, q = (float)(1u << ((c->one + 16) & 31)) * (1 / 65536.0f) * (float)c->s, kx = c->fx * q / (float)(1u << ((16 - c->sx) & 31)), ky = c->fy * q / (float)(1u << ((16 - c->sy) & 31));
    float w = (float)SH(DA(87ca90)), h = (float)SH(DA(87ca92)), right = w - (float)c->cx, left = (float)c->cx, low = h - (float)c->cy, nx = kx * kx;
    if (D < -r) return 1;
    if (kx * X - right * D > r * sqrtf(nx + right * right) || -kx * X - left * D > r * sqrtf(nx + left * left)) return 1;
    return -ky * Y - low * D > r * sqrtf(ky * ky + low * low);
}
// For every face of every object the game works out, in every picture, how the light falls on it (40cd00: a normal, a root, two angles)
// and writes that into the model. It follows from the model, its size and how it is turned alone, so for whatever stands still it is
// the same each time: kept here. Not for those whose points follow the ground (deformed).
typedef struct { uint32_t hdr, verts, faces, sum; int32_t k, m[9]; int n, turned, ang, ready; uint16_t *v; } Shade;
#define NSHADE 512
static Shade shades[NSHADE], *shade_new, *shade_try; uint32_t shade_hit, shade_miss, shade_bad;
static void shades_clear(void) { for (int i = 0; i < NSHADE; i++) shades[i].ready = 0; shade_new = shade_try = NULL; }
static int shade_find(uint32_t hdr, int32_t k, int turned, uint32_t mat_, int ang, int deformed) {
    shade_new = shade_try = NULL; int n = SH(hdr + 2), nv = SH(hdr + 4); if (n <= 0 || nv <= 0 || deformed) return 0;
    Shade q; q.hdr = hdr; q.verts = W(hdr + 0x18); q.faces = W(hdr + 0x10); q.k = k; q.n = n; q.turned = turned != 0; q.ang = ang;
    q.sum = W(q.verts) + W(q.verts + (uint32_t)nv * 6 - 4) * 3 + W(q.faces + 0x28) * 5 + W(q.faces + (uint32_t)(n - 1) * 0x3c + 0x28) * 7;
    uint32_t h = hdr * 2654435761u ^ (uint32_t)k * 40503u ^ (uint32_t)ang * 0x9e3779b1u; for (int i = 0; i < 9; i++) { q.m[i] = turned ? I(mat_ + 4 * (uint32_t)i) : 0; h = (h ^ (uint32_t)q.m[i]) * 16777619u; }
    Shade *s = &shades[(h ^ h >> 15) & (NSHADE - 1)];
    if (s->ready && s->hdr == q.hdr && s->verts == q.verts && s->faces == q.faces && s->sum == q.sum && s->k == k && s->n == n && s->turned == q.turned && s->ang == ang && !memcmp(s->m, q.m, sizeof q.m)) {
        shade_hit++; if (checking > 0) { shade_try = s; return 0; }
        uint32_t f = q.faces; const uint16_t *v = s->v; for (; n--; f += 0x3c) H(f) = *v++;
        return 1;
    }
    shade_miss++; uint16_t *v = s->v; if (!v || s->n < n) { free(v); v = malloc((size_t)n * 2); } q.ready = 0; q.v = v; *s = q; if (v) shade_new = s;
    return 0;
}
static void shade_done(void) {
    if (shade_new) { uint32_t f = shade_new->faces; for (int i = 0; i < shade_new->n; i++, f += 0x3c) shade_new->v[i] = H(f); shade_new->ready = 1; shade_new = NULL; }
    if (shade_try) { uint32_t f = shade_try->faces; for (int i = 0; i < shade_try->n; i++, f += 0x3c) if (shade_try->v[i] != H(f) && shade_bad++ < 10) fprintf(stderr, "[check] light of face %d: %x, not %x\n", i, shade_try->v[i], H(f)); shade_try = NULL; }
}
int face_light(CPU *R, uint32_t esp, uint32_t esi) { PROFILE(0xb7)
    uint32_t obj = W(esp + 0x80); return shade_find(W(esp + 0x14), I(esp + 0x18), (int)W(esp + 0x1c), esp + 0x58, SH(esp + 0x12), (B(obj + 0xc) & 4) && !(B(obj + 0x16) & 0x10));
}
int face_light2(CPU *R, uint32_t esp, uint32_t esi) { PROFILE(0xb8)      // 471c40
    uint32_t obj = W(esp + 0x90); return shade_find(W(esp + 0x28), I(esp + 0x30), (int)W(esp + 0x1c), esp + 0x58, SH(esp + 0x24), B(obj + 0xc) & 4);
}
int face_light_end(CPU *R, uint32_t esp, uint32_t esi) { shade_done(); return 0; }
void level_start(CPU *R, void (*orig)(CPU *)) { shades_clear(); memset(balls, 0, sizeof balls); orig(R); }
int object_cull(CPU *R, uint32_t esp, uint32_t esi) { PROFILE(0xb6)
    static int off = -1; if (off < 0) off = access("/3ds/populous/nocull.txt", F_OK) == 0;
    Cam c; camera(&c); uint32_t hdr = W(esp + 0x14); object_seen++;
    if (off || !beyond(&c, (float)I(esp + 0x50), (float)SH(esp + 0x24), (float)I(esp + 0x54), ball(hdr) * (float)I(esp + 0x18) * (1 / 256.0f))) return 0;
    object_cut++;
    if (checking > 0) {      // the way of the game, to see whether anything of it would have been in the picture
        uint32_t t = W(esp + 0x50); (void)t; object_cut_check = 1; return 0;
    }
    return 1;
}
// People, trees and the like, one picture each with its foot at x, y: put in line though far right of the picture or below it
uint32_t sprite_seen, sprite_cut;
static int sprite_out(uint32_t x_, uint32_t y_, uint32_t obj) {
    static int off = -1; if (off < 0) off = access("/3ds/populous/nocull.txt", F_OK) == 0;
    float x = flt(x_), y = flt(y_); sprite_seen++;
    if (off || B(obj + 0x2a) == 6 || (x > -100 && x < (float)SH(DA(87ca90)) + 100 && y < (float)SH(DA(87ca92)) + 200)) return 0;
    sprite_cut++; return 1;
}
int sprite_cull(CPU *R, uint32_t esp, uint32_t esi) { return sprite_out(W(esp + 0x20), W(esp + 0x24), esi); }
int sprite_cull2(CPU *R, uint32_t esp, uint32_t esi) { return sprite_out(W(esp + 0x14), W(esp + 0x18), esi); }
int object_points(CPU *R, uint32_t esp, uint32_t esi) { PROFILE(0xa7)     // scaled, turned, moved
    uint32_t hdr = W(esp + 0x14), s = W(hdr + 0x18), v = VERTS, dx = W(esp + 0x50), dz = W(esp + 0x54), dy = (uint32_t)SH(esp + 0x24); int32_t k = I(esp + 0x18), m[9]; int turned = W(esp + 0x1c) != 0;
    W(esp + 0x44) = hdr + 4; for (int i = 0; i < 9; i++) m[i] = I(esp + 0x58 + 4 * (uint32_t)i);
    for (int n = SH(hdr + 4); n > 0; n--, s += 6, v += 32) {
        int32_t x = (SH(s) * k) >> 8, y = (SH(s + 2) * k) >> 8, z = (SH(s + 4) * k) >> 8;
        if (turned) { int32_t a = (m[0] * x + m[1] * y + m[2] * z) >> 14, b = (m[3] * x + m[4] * y + m[5] * z) >> 14, c = (m[6] * x + m[7] * y + m[8] * z) >> 14; x = a; y = b; z = c; }
        W(v) = (uint32_t)x + dx; W(v + 4) = (uint32_t)y + dy; W(v + 8) = (uint32_t)z + dz; W(v + 24) = 0;
    }
    return 1;
}
int object_view(CPU *R, uint32_t esp, uint32_t esi) { PROFILE(0xa8)       // through the camera
    Cam c; camera(&c); uint32_t v = VERTS; for (int n = SH(W(esp + 0x44)); n > 0; n--, v += 32) transform(&c, v);
    return 1;
}
int object_faces(CPU *R, uint32_t esp, uint32_t esi) { PROFILE(0xa9)
    uint32_t hdr = W(esp + 0x14), obj = W(esp + 0x80), f = W(hdr + 0x10), id = W(esp + 0x48), marked = W(esp + 0x4c); int special = B(hdr) & 1; Edge e = edges();
    uint32_t team = (uint32_t)(int32_t)(int8_t)(B(obj + 0x2a) == 2 && (B(obj + 0x9c) & 1) ? B(obj + 0xaa) : B(obj + 0x2f));
    int any = 0; static const uint32_t ix[2][3] = {{0, 1, 2}, {0, 2, 3}};
    for (int n = SH(hdr + 2); n > 0; n--, f += 0x3c) {
        uint32_t v[4], o[4], col = marked ? B(DA(897987)) ? 0xffffffffu : 0xffc8c8c8u : B(DA(89bc8e) + (uint32_t)SH(f));
        int32_t bias = -((int8_t)B(hdr + 6) + (int8_t)B(f + 0x3a)); int quad = B(f + 6) > 3;
        for (uint32_t i = 0; i < 4; i++) { v[i] = VERTS + (uint32_t)(SH(f + 0x28 + 2 * i) * 32); o[i] = i < 3 || quad ? outside(e, v[i]) : 0; }
        for (int t = 0; t <= quad; t++) {
            if (object_cut_check && !(o[ix[t][0]] & o[ix[t][1]] & o[ix[t][2]]) && turn(v[ix[t][0]], v[ix[t][1]], v[ix[t][2]]) > 0) { object_wrong++; if (object_wrong < 10) fprintf(stderr, "[check] a face at %d %d of an object left out\n", (int)F(v[0] + 12), (int)F(v[0] + 16)); }
            const uint32_t *i = ix[t]; uint32_t p[3] = {v[i[0]], v[i[1]], v[i[2]]};
            if ((o[i[0]] & o[i[1]] & o[i[2]]) || !(turn(p[0], p[1], p[2]) > 0)) continue; any = 1;
            if (special && (B(DA(5aa218) + (uint32_t)SH(f + 2)) & 1)) {      // in the colours of its tribe
                for (uint32_t k = 0; k < 4; k++) W(esp + 0x34 + 4 * k) = v[k];
                uint32_t sp = R->esp; R->esp = esp; guest_call(R, DA(471a80), 9, f, esp + 0x34, (uint32_t)bias, col, i[0], i[1], i[2], team, id); R->esp = sp;
            } else add_face(f, p, bias, col, i, id);
        }
    }
    if (!any) object_none++;
    object_cut_check = 0; return 1;
}
#endif
