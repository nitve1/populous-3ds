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
// Memory asked for before it is needed: the old 3DS has 16 KB of cache and nothing behind it. The test version switches it to compare
#if defined(BENCH) || defined(SORTLOG)
int g_opt = 1;
#define AHEAD(p) do { if (g_opt) __builtin_prefetch(PTR(p)); } while (0)
#else
#define AHEAD(p) __builtin_prefetch(PTR(p))
#endif
void d3d_batch(uint32_t flags, uint32_t tex, int translucent);
void d3d_list_begin(void); void d3d_list_keep(int k); void d3d_list_use(int k);
void d3d_touch(uint32_t tex); int d3d_cell(uint32_t tex, float *uv); int d3d_cell_known(uint32_t tex); int side_ready(void); void side_start(void (*f)(void)); void side_wait(void); void d3d_batch_sheet(uint32_t f, int n); void d3d_list_begin2(void);

static inline uint32_t bits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static inline float flt(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
static inline float F(uint32_t p) { return flt(W(p)); }
static uint32_t thiscall(CPU *R, uint32_t fn, uint32_t this_) { uint32_t c = R->ecx; R->ecx = this_; uint32_t r = guest_call(R, fn, 0); R->ecx = c; return r; }

// ---------------- the list: records of 128, 160... bytes from this + 0x2a ----------------
// Two halves by turns: the second core may still read the last picture's. Aligned, unlike the game's.
static inline uint32_t tile_of(uint32_t w) { return DA(8a03e4) + 4 * ((w & 0xfe) * 2 | (w & 0xfe00)); }
static int half, others, lands; static uint32_t tile_head[16], tile_f[2], draw_tiles[16], draw_tf[2];
typedef struct { int32_t m[9], cx, cy, bend, s, sx, sy, near_, one; float fx, fy; } Cam;
static uint32_t gl_class[16]; int gl_on, gl_n, gl_shown; static int gl_sort; static uint32_t gl_flags; static void gl_begin(void); static void gl_draw(void); static void gl_post(void);
static inline uint32_t arena(uint32_t t) { return ((t + 0x2a + 31) & ~31u) + (half ? 0x100000 : 0); }
static void want_begin(void);
void list_begin(CPU *R, void (*orig)(CPU *)) { PROFILE(0xae)
    uint32_t t = R->ecx, used = W(t + 0x20002a) - arena(t);
    if (used > 0xff000 && used < 0x200000) gpu_sync();                    // it ran into the other half
    orig(R); want_begin(); half ^= 1; gpu_arena(half, 0); W(t + 0x20002a) = arena(t);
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
static int segs_ready(void) { if (!segs) segs = malloc(NSEG * sizeof *segs); return segs != NULL; }
static int deep_ready(void) {
    if (!deep) { deep = malloc(2 * NDEEP * sizeof *deep); segs_ready(); far_of[0] = malloc(2 * 65536 / 8 * sizeof(float)); if (far_of[0]) far_of[1] = far_of[0] + 65536 / 8; }
    return deep && segs && far_of[0];
}
static inline float apart(int z) { float d = (float)(z - 0x7000 + near_z), w = d > 0 ? (float)near_z / d : 2; return w > 2 ? 2 : w; }      // z is 0x7000 more than the game's; what stands at the middle of the view is on the screen
static uint32_t pool_base(int which); static int pool_now(void); static inline uint16_t *deep_of(uint32_t rec, int which) { uint32_t i = (rec - pool_base(which)) / 0x46; return i < NDEEP ? deep[(uint32_t)which * NDEEP + i] : NULL; }
static inline uint16_t deep16(int32_t z) { z += 0x7000; return (uint16_t)(z < 1 ? 1 : z > 65535 ? 65535 : z); }
static inline uint32_t copy_moved(uint32_t d, uint32_t s, float ox, float oy) {
    uint32_t a = W(s), b = W(s + 4), c = W(s + 8), e = W(s + 16), f = W(s + 20), g = W(s + 24), h = W(s + 28);
    W(d) = bits(flt(a) + ox); W(d + 4) = bits(flt(b) + oy); W(d + 8) = c; W(d + 16) = e; W(d + 20) = f; W(d + 24) = g; W(d + 28) = h; return f;
}
// Records we made ourselves, and the textures they want: with nothing else in the list the second core can put it in order (sort_late)
#define NWANT 512
int d3d_fresh(uint32_t tex); static uint32_t ours, want_last, want_n, want_of[NWANT]; static uint16_t want_at[4096], want_no;
static inline void want(uint32_t tex) {
    if (tex == want_last) return; want_last = tex; if (!tex) return;
    uint32_t id = W(tex + 0x4c); if (id >= 4096) { want_n = NWANT + 1; return; } if (want_at[id] == want_no) return; want_at[id] = want_no;
    if (want_n < NWANT) want_of[want_n++] = tex; else want_n = NWANT + 1;
}
static uint32_t odd_of[32]; static int nodd;
static int nfresh; static void want_begin(void) { nodd = 0; nfresh = 0; ours = want_last = want_n = 0; if (!++want_no) { memset(want_at, 0, sizeof want_at); want_no = 1; } }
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
        W(t + 0x20002a) = r + 0x80; H(t + 0x1c)++; ours++; want(ARG(3));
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
        W(t + 0x20002a) = r + 0xa0; H(t + 0x1c)++; ours++; want(ARG(4));
    }
    RET(6);
}

// The game's walk over the distances (4673b0) made three vertices on its stack out of each record and handed them to
// list_tri. These two do both at once; recomp/gen.py calls them in the middle of that function (POPTB_AT).
static inline uint32_t new_tri(uint32_t *t, uint32_t vt, uint32_t size) {
    *t = W(DA(5ce0bc)); uint32_t r = W(*t + 0x20002a); if (!r || r > *t + 0x1ff82a) return 0;
    W(*t + 0x20002a) = r + size; H(*t + 0x1c)++; ours++; W(r) = vt; W(r + 4) = 0; W(r + 8) = 0; W(r + 0x1c) = 0; return r;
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
#define NLOOK 2048      // 1435 tiles are asked about at most
#define NMAT 1024
static Look *look; static Mat *mat; static int nlook, nmat, pool = -1, lean = -1; static uint32_t pool2, pool_bytes; uint32_t land_odd[4];
enum { L_HOT = 1, L_WATER = 2, L_HIGH = 4, L_SHEET = 8 };       // in the low bits of the address of a Look
// 46e030, at the start of the landscape, empties the pool of records. There are two of them now, by turns, as the second core reads the records of the last picture.
static uint32_t first_end, face_key[256], face_mat[256]; static int lean_now;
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
static uint32_t row_now, row_new; static void rows_clear(void);
// Taken at the start: in the middle of a level on an old 3DS no 256 KB in a row may be left, and everything went the slow old way then
int lean_reserve(void) { if (!look) look = memalign(32, 2 * NLOOK * sizeof *look); if (!mat) mat = malloc(2 * NMAT * sizeof *mat); segs_ready(); return look && mat; }
void pool_reset(CPU *R, void (*orig)(CPU *)) { PROFILE(0xb2)
    orig(R); uint32_t a = W(DA(75d500)), e = W(DA(75d504));
    if (lean < 0) {
        lean = 0; if (!a || access("/3ds/populous/oldland.txt", F_OK) == 0) return;
        if (lean_reserve()) lean = 1; else fprintf(stderr, "[land] no memory for the quick way\n");
    }
    if (!lean || !a) return;
    // Both are ours. The game's own pool is its scratch paper as well: a menu writes its texts there once the landscape is drawn, and with the
    // drawing put off to the second core every other picture had letters for coordinates (a sky that flashed, numbers like 1e31 for the GPU).
    if (!pool2 || (e != pool2 + pool_bytes && e != pool2 + 2 * pool_bytes + 0x46)) first_end = e;
    uint32_t n = first_end - a; if (n > 0x96000) n = 0x96000;
    if (n != pool_bytes) { gpu_sync(); if (pool2) gfree(pool2); pool_bytes = n; pool2 = gmalloc(2 * (n + 0x46)); fprintf(stderr, "[land] two pools of %lu KB\n", (unsigned long)n >> 10); }
    if (!pool2) { lean = lean_now = 0; return; }
    if (lean_now) { uint32_t u = W(DA(75d508)) - (pool2 + (pool ? n + 0x46 : 0)); static uint32_t most; if (u <= n && u > most + 20000) { most = u; fprintf(stderr, "[land] %lu KB of a pool used\n", (unsigned long)u >> 10); } }
    lean_now = 1; pool = pool == 0; gpu_arena(2 + pool, 0); row_now++; if (row_new) row_new--; nlook = nmat = 0; memset(face_key, 0, sizeof face_key); gpu_cell_frame();
    g_stereo = gpu_stereo() && deep_ready(); nseg = 0; last_rec = 0; if (g_stereo) memset(deep + pool * NDEEP, 0, NDEEP * sizeof *deep);
    uint32_t p = pool2 + (pool ? n + 0x46 : 0); W(DA(75d508)) = p; W(DA(75d504)) = p + n; gl_begin();
}
static float list_ox, list_oy; static int list_pool, checking = -1; static void lean_check(uint32_t r, uint32_t old, uint32_t size);
static inline int spread(float a, float b, float c, float m) { return (a > m && b > m && c > m) || (a < -m && b < -m && c < -m); }
// A tile seen for the first time was painted a moment ago (4be330), after its triangles were made. The game then showed the coarse tile, made a place for that
// one too, and the fine one came with the next picture: every new tile was made twice, 10 ms a picture while the view turned on the ordinary 3DS.
// Its picture gets its colours later (4e4c50), so where it lies in the sheets is found out when the list is sorted.
static struct { uint32_t r, rec, tex, slot; float ua, ub; Look *l; } fresh_of[1024]; static int nfresh; uint32_t fresh_n, fresh_late;
static inline int hot(uint32_t r);
static void fresh_tiles(void) {
    for (int i = 0; i < nfresh; i++) {
        uint32_t r = fresh_of[i].r, rec = fresh_of[i].rec, tex = fresh_of[i].tex; Look *l = fresh_of[i].l; float uv[4] = {0, 0, 1, 1}; if (B(DA(5d50f8) + fresh_of[i].slot)) fresh_late++;
        int sh = d3d_cell(tex, uv); if (sh >= 0) { W(r + 0x18) = W(rec + 0x12) = (uint32_t)sh; } else { W(r) = VT_LAND; W(r + 0x18) = W(rec + 0x12) = tex; W(rec + 0xe) &= ~(uint32_t)L_SHEET; want(tex); }
        l->ua = fresh_of[i].ua * uv[2] + uv[0]; l->ub = fresh_of[i].ub * uv[2] + uv[0]; l->va = fresh_of[i].ua * uv[3] + uv[1]; l->vb = fresh_of[i].ub * uv[3] + uv[1];
    }
    fresh_n += (uint32_t)nfresh; nfresh = 0;
}
int land_record(CPU *R, uint32_t esp, uint32_t esi) { PROFILE(0xa3)
    uint32_t rec = W(esp + 0x14), mode = B(DA(895da8)), known = W(rec + 0xe); int level = I(esp + 0x30); { uint32_t nx = W(rec + 2); if (nx) { AHEAD(nx); AHEAD(nx + 32); } }
    last_rec = lean_now ? rec : 0;
    if ((mode & 12) || B(DA(87cae9)) || W(DA(749bec))) return 0;
    static uint32_t scratch[8]; uint32_t kept = 0; if (checking < 0) checking = access("/3ds/populous/landcheck.txt", F_OK) == 0;
    if (known && checking) { kept = known; scratch[0] = VT_LAND; scratch[3] = known & L_HOT ? 8 : 0; scratch[6] = W(rec + 0x12); scratch[7] = rec; }
    else if (known) {
        uint32_t t, r;
        if ((((W(DA(87cbc4)) - W(DA(87cbb8))) >> 1) + W(DA(87cbb8))) > (uint32_t)level) { H(DA(87cb74))++; if (known & L_WATER) H(DA(87cbc0))++; else if (known & L_HIGH) H(DA(87cb48))++; else H(DA(74a2f4))++; }
        B(DA(d1c008)) = 0x43;
        if (!(known & L_SHEET)) want(W(rec + 0x12)); if ((r = new_tri(&t, known & L_SHEET ? VT_TILE : VT_LAND, 0x20))) { W(r + 0xc) = known & L_HOT ? 8 : 0; W(r + 0x18) = W(rec + 0x12); W(r + 0x1c) = rec; }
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
    if (lean_now && checking <= 0 && !known && !water && !node && nlook < NLOOK && nfresh < 1024) {
        if (!(r = new_tri(&t, VT_TILE, 0x20))) return 1;
        int in = W(DA(5d54c8)) != 0; float k = 1.0f / (float)step, a = 0, b = 1; if (!W(W(DA(afc2f4)) + 0x6d4)) { a = F(in ? DA(5dd324) : DA(5dd328)) * k; b = F(in ? DA(5dd32c) : DA(5dd330)) * k + 1; }
        Look *l = look + pool * NLOOK + nlook++; int h = hot(rec); W(rec + 0xe) = (uint32_t)(uintptr_t)l | L_SHEET | (h ? L_HOT : 0) | (SH(tile + 4) > 0x200 ? L_HIGH : 0);
        W(r + 0xc) = h ? 8 : 0; W(r + 0x18) = 0; W(r + 0x1c) = rec; int s = SH(W(DA(9bcfc8)) + (cy * 128 + cx) * 2);
        fresh_of[nfresh].r = r; fresh_of[nfresh].rec = rec; fresh_of[nfresh].tex = tex; fresh_of[nfresh].slot = (uint32_t)s; fresh_of[nfresh].ua = a; fresh_of[nfresh].ub = b; fresh_of[nfresh++].l = l; return 1;
    }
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
    W(r + 0xc) = !node && spec ? 8 : 0; W(r + 4) = KNOWN; if (node) W(r + 0x80) = node; else W(r + 0x18) = tex; if (!node) want(tex);
    if (kept) lean_check((uint32_t)(uintptr_t)scratch, r, 0);
    return 1;
}
int face_record(CPU *R, uint32_t esp, uint32_t flags) { PROFILE(0xa4)      // a triangle of an object; its texture's place is at esp + 0x440
    uint32_t rec = W(esp + 0x14), t, r, old = 0; { uint32_t nx = W(rec + 2); if (nx) { AHEAD(nx); AHEAD(nx + 32); } } static uint32_t last[7]; last_rec = 0;
    if (lean_now) {
        uint32_t now[7] = {W(esp + 0x440), W(esp + 0x444), W(esp + 0x448), W(esp + 0x44c), W(esp + 0x450), W(esp + 0x454), flags}; Mat *m = mat + pool * NMAT;
        if (!nmat || memcmp(now, last, sizeof now)) {
            if (nmat == NMAT) goto full;
            memcpy(last, now, sizeof now); int in = W(DA(5d54c8)) != 0; float px = flt(now[5]), a = F(in ? DA(5dd324) : DA(5dd328)) * px, d = F(in ? DA(5dd32c) : DA(5dd330)) * px - a, k = F(DA(58f47c));
            m[nmat++] = (Mat){now[0], flags, flt(now[1]) + a, flt(now[2]) + a, (flt(now[3]) + d) * k, (flt(now[4]) + d) * k};
        }
        want(now[0]); static uint32_t scratch[8]; if (checking > 0) r = (uint32_t)(uintptr_t)scratch, W(r) = VT_FACE; else if (!(r = new_tri(&t, VT_FACE, 0x20))) return 1;
        uint32_t c = W(rec + 0x16); H(rec) = (uint16_t)(nmat - 1); W(r + 0xc) = flags | 0x80 | (!(c & 0xff000000u) && (int32_t)c > 32 ? 8 : 0); W(r + 0x18) = now[0]; W(r + 0x1c) = rec; W(r + 8) = !(c >> 24) || c >> 24 == 255; if (checking <= 0) return 1; old = r;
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
    want(W(esp + 0x440)); W(r + 0x18) = W(esp + 0x440); W(r + 0xc) = flags | 0x80 | (spec ? 8 : 0); W(r + 4) = KNOWN; if (old) lean_check(old, r, 0); return 1;
}
static void add_face(uint32_t face, const uint32_t v[3], int32_t bias, uint32_t c, const uint32_t i[3], uint32_t id) { PROFILE(0xd4)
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
void landscape(CPU *R, void (*orig)(CPU *)) { stage(ST_LAND); gl_on = gl_n = 0;
    orig(R); stage(ST_2D); }
void land_join(CPU *R);
void walk(CPU *R, void (*orig)(CPU *)) { land_join(R); STAGE(ST_OBJECTS); orig(R); }
// The turn is a list of calls: each is timed by itself (frame_rec in plat3ds.c)
uint32_t turn_us[24], turn_count; static int turn_k; static uint64_t turn_t;
int turn_part(CPU *R, uint32_t esp, uint32_t esi) { uint64_t t = svcGetSystemTick(); if (turn_k < 24) turn_us[turn_k++] += (uint32_t)((t - turn_t) / 268); turn_t = t; return 0; }
// 4bee20(tile, where): paints 8 x 8 points of the ground's picture. A spell that moves the ground moves some 80 corners in a turn and has all
// tiles around painted again after each one, the same tile up to 25 times. In a turn they are only noted, and painted once at its end.
static uint32_t paint_at[1024]; static uint16_t paint_tile[1024], paint_n; static uint32_t paint_on[512]; static int in_turn, had_turn; static void (*paint_orig)(CPU *);
uint32_t paint_asked, paint_done;
static uint32_t shade_same, shade_diff;
// 80bee20(place, to): the coarse picture of one tile, 8 x 8 points
#define GA_LAND 0x84a03e4u
#define GA_CHG 0x82906d8u      // how many, +8 what for, +410 which
static inline uint32_t sq(uint32_t x, uint32_t z) { return GA_LAND + ((x & 0xfe) << 3) + ((z & 0xfe) << 10); }
static void shade_tile(uint32_t w, uint32_t to) {
    uint32_t x = w & 255, z = w >> 8 & 255; int32_t d[4], h[4], a[4];      // light, height, steepness at (x,z) (x+2,z) (x+2,z+2) (x,z+2)
    for (int i = 0; i < 4; i++) { const uint8_t *c = PTR(sq(x + (i == 1 || i == 2 ? 2 : 0), z + (i >= 2 ? 2 : 0))); int v = *(const int16_t *)(c + 4) + 0x4b; if (c[10]) { v += 0x4b; if (v > 0x3fe) v = 0x3fe; } d[i] = c[13]; h[i] = v; a[i] = c[10]; }
    int32_t dy = (d[3] - d[0]) * 8192, dx = (d[1] - d[0]) * 8192, ddx = ((d[2] - d[3]) * 8192 - dx) >> 3, d0 = d[0] << 16;
    int32_t hy = (h[3] - h[0]) * 8192, hx = (h[1] - h[0]) * 8192, dhx = ((h[2] - h[3]) * 8192 - hx) >> 3, h0 = h[0] * 65536;
    int32_t ay = (a[3] - a[0]) * 8192, ax = (a[1] - a[0]) * 8192, dax = ((a[2] - a[3]) * 8192 - ax) >> 3, a0 = a[0] << 16;
    const int8_t *n = (const int8_t *)PTR(W(DA(5d45d0)) + (((z & 14) >> 1) * 256 + ((x & 14) >> 1)) * 32); uint8_t *o = PTR(to);
    uint32_t rough = W(DA(5d45b8)), col = W(DA(5d45c8)), pal = W(DA(5d45cc));
    for (int r = 0; r < 8; r++, o += 256, n += 1024) {
        int32_t dv = d0, hv = h0, av = a0; const int8_t *q = n; __builtin_prefetch(n + 1024);
        for (int i = 0; i < 8; i++, q += 4) {
            int32_t k = *q, t = (int32_t)((uint32_t)(SH(rough + (uint32_t)((hv >> 16) * 2)) * k) & 0xfffffc03u) >> 2, l = (k >> 2) + (dv >> 16);
            t += (int32_t)((uint32_t)hv & 0xffff00ffu) >> 8; if (l & 0xff00) { if (l < 0) l = 0; else if (l > 255) l = 255; }
            o[i] = B((uint32_t)(B((uint32_t)(t + l) + col) + (av >> 18) * 128) + pal); hv += hx; dv += dx; av += ax;
        }
        d0 += dy; h0 += hy; a0 += ay; dx += ddx; hx += dhx; ax += dax;
    }
}
static void paint_all(CPU *R, uint32_t esp) {
    if (!paint_n) return;
    PROFILE(0xd7) CPU c = *R; int n = paint_n; paint_n = 0;
    for (int i = 0; i < n; i++) { c.esp = esp - 64; wr32(c.esp + 4, paint_tile[i]); wr32(c.esp + 8, paint_at[i]); B(DA(9bc318) + (paint_tile[i] >> 3 & 31) + (uint32_t)(paint_tile[i] >> 11 & 31) * 32) = 1; 
        if (checking <= 0 || !paint_orig) { shade_tile(paint_tile[i], paint_at[i]); continue; }
        uint8_t was[64], mine[64]; for (int k = 0; k < 8; k++) memcpy(was + k * 8, PTR(paint_at[i] + (uint32_t)k * 256), 8);
        shade_tile(paint_tile[i], paint_at[i]); for (int k = 0; k < 8; k++) memcpy(mine + k * 8, PTR(paint_at[i] + (uint32_t)k * 256), 8), memcpy(PTR(paint_at[i] + (uint32_t)k * 256), was + k * 8, 8);
        paint_orig(&c); int bad = 0; for (int k = 0; k < 8; k++) bad |= memcmp(mine + k * 8, PTR(paint_at[i] + (uint32_t)k * 256), 8); if (bad) shade_diff++; else shade_same++;
        if ((shade_same + shade_diff) % 1000 == 0) fprintf(stderr, "[check] ground shaded %lu alike, %lu not\n", (unsigned long)shade_same, (unsigned long)shade_diff);
    }
    memset(paint_on, 0, sizeof paint_on); paint_done += (uint32_t)n;
}
static void paint_note(CPU *R, uint32_t t, uint32_t to);
// At the end of a turn only the first of them, the others with the next turns: a house that levels its ground moves the same ones again and again
#ifndef PAINT_TURN
#define PAINT_TURN 24
#endif
static void paint_some(CPU *R, uint32_t esp) {
    extern int g_behind; const uint32_t some = g_behind && paint_n < 512 ? PAINT_TURN / 2 : PAINT_TURN;
    if (paint_n <= some || checking > 0) { paint_all(R, esp); return; }
    PROFILE(0xd7) for (uint32_t i = 0; i < some; i++) {
        uint32_t w = paint_tile[i], x = w >> 1 & 127, z = w >> 9 & 127, k = z << 7 | x; shade_tile(w, paint_at[i]); paint_on[k >> 5] &= ~(1u << (k & 31)); B(DA(9bc318) + (x >> 2) + (z & ~3u) * 8) = 1;
    }
    paint_n -= some; memmove(paint_tile, paint_tile + some, paint_n * sizeof *paint_tile); memmove(paint_at, paint_at + some, paint_n * sizeof *paint_at); paint_done += some;
}
void land_paint(CPU *R, void (*orig)(CPU *)) {
    if (!in_turn || !orig) { if (orig) orig(R); return; }
    paint_orig = orig; paint_note(R, ARG(0), ARG(1)); RET(0);
}
static void paint_note(CPU *R, uint32_t t, uint32_t to) {
    t &= 0xffff; uint32_t k = (t >> 1 & 127) | (t >> 9 & 127) << 7; paint_asked++;
    if (!(paint_on[k >> 5] & 1u << (k & 31))) {
        if (paint_n == 1024) paint_all(R, R->esp);
        paint_on[k >> 5] |= 1u << (k & 31); paint_tile[paint_n] = (uint16_t)t; paint_at[paint_n++] = to;
    }
}
void land_marks(CPU *R, void (*orig)(CPU *)) { paint_all(R, R->esp); if (orig) orig(R); }      // others who draw on that picture: after the ground
// 420840(how, person, from, to, ..), looks for a way: 0 found, 1 none. It gives up after 200 corners, and that is the longest search of all:
// 50 ms on an old 3DS. The same ones come again and again (a tribe that looks for whom to attack, people who cannot get somewhere), so the
// ones without an answer are kept: as long as the map of where people can walk stays the same, and when it changed a little (a tree has grown)
// still for 5 seconds, for the tribes of the computer a minute.
typedef struct { uint32_t way, who, map, used, turn; } NoWay;
static NoWay no_way[64]; static uint32_t way_map, way_turn = ~0u; uint32_t way_saved, way_us;
static uint32_t way_bits(void) {      // two maps of 256 x 256 bits, looked at once a turn
    uint32_t now = rd32(0x849d188u); if (now == way_turn) return way_map;
    way_turn = now; uint32_t sum = 1, w[8]; const uint8_t *p = PTR(0x856aabau);
    for (int i = 0; i < 16384; i += 32) { memcpy(w, p + i, 32); for (int k = 0; k < 8; k++) sum = (sum << 5 | sum >> 27) * 9 + w[k]; }
    return way_map = sum;
}
void way_find(CPU *R, void (*orig)(CPU *)) {
    uint32_t p = ARG(1), a = ARG(2), b = ARG(3), way = B(a) | (uint32_t)B(a + 1) << 8 | (uint32_t)B(b) << 16 | (uint32_t)B(b + 1) << 24, map = way_bits();
    uint32_t who = (ARG(0) & 255) | (uint32_t)B(p + 0x2f) << 8 | (uint32_t)B(p + 0x2b) << 12 | (ARG(4) & 1) << 17 | (ARG(5) & 1) << 18 | (uint32_t)(B(0x85557aau) & 1) << 19 | (uint32_t)((rd32(p + 0x10) & 0x10007) != 0) << 20 | (uint32_t)(H(p + 0x9f) != 0) << 21 | (uint32_t)(rd32(p + 0x10) >> 25 & 1) << 22;
    uint32_t now = rd32(0x849d188u), most = who >> 19 & 1 ? 1500 : 120;
    NoWay *n = no_way, *old = no_way; for (int i = 0; i < 64; i++, n++) { if (n->used && n->way == way && n->who == who && (n->map == map || now - n->turn < most)) break; if (n->used < old->used) old = n; }
    int known = n < no_way + 64; uint64_t t1 = svcGetSystemTick(); static uint32_t clock; clock++;
    if (known) n->used = clock;
#ifndef PROFWAY      // PROFWAY: both ways, compared
    if (known) {      // what the game leaves behind when it finds none
        way_saved++; wr32(p + 0x10, rd32(p + 0x10) & 0xfbffffffu); B(a + 2) = B(b + 2) = 0; B(0x8555bd8u) = 0; wr32(0x85557d0u, rd32(a)); wr32(0x85557d4u, rd32(b)); wr32(0x856aa74u, 0x856aabau);
        R->eax = 1; RET(0); return;
    }
    orig(R);
#else
    static uint32_t tried, hits, wrong; uint64_t t0 = svcGetSystemTick(); orig(R); uint32_t us = (uint32_t)(svcGetSystemTick() - t0) / 268; tried++; hits += (uint32_t)known; wrong += known && R->eax != 1;
    if (us > 1500 || known || tried % 500 == 0) fprintf(stderr, "[try] turn %lu ai %d tribe %d %04lx to %04lx: %lu in %lu us, known %d; of %lu known %lu wrong %lu\n", (unsigned long)rd32(0x849d188u), B(0x85557aau), B(p + 0x2f), (unsigned long)way & 0xffff, (unsigned long)way >> 16, (unsigned long)R->eax, (unsigned long)us, known, (unsigned long)tried, (unsigned long)hits, (unsigned long)wrong);
#endif
    if (R->eax == 1 && !known) { old->way = way; old->who = who; old->map = map; old->used = clock; old->turn = now; }
    way_us += (uint32_t)(svcGetSystemTick() - t1) / 268;
}
// 422020(place, direction, last): one step of that search, may one go there: 3 no, 0 yes, others are buildings
static int way_mine(uint32_t at, uint32_t dir, uint32_t st) {      // -1: one for the game itself
    uint32_t d = 0x819bd90u + dir * 10, x = (rd32(at) + rd32(d)) & 255, y = (rd32(at + 4) + rd32(d + 4)) & 255, i = y << 8 | x;
    if (!(B(rd32(0x856aa74u) + (i >> 3)) & 1 << (i & 7))) return 3;
    uint32_t c = 0x84a03e4u + ((x & 254) * 2 + (i & 0xfe00)) * 4; if (rd32(st) == c) return B(st + 8);
    int how = B(at + 8), r = 0; if (how == 1) return -1;
    if (!how) {
        int in = B(c + 1) & 2, odd = (rd32(rd32(0x85557c8u) + 0x10) & 0x10007) != 0;
        if (!odd && in) r = 1;
        else { int t = B(0x81aa328u + (B(c + 12) & 15u) * 14); if (t & 1) { if (odd && in) return -1; } else if ((t & 0x3c) && B(0x82513d7u)) return -1; else r = 4; }
    }
    return r | 0x100;      // 0x100: a new square, to be noted
}
void way_step(CPU *R, void (*orig)(CPU *)) {
    uint32_t at = ARG(0), dir = ARG(1), st = ARG(2); int r = way_mine(at, dir, st);
#ifdef PROFWAY
    static uint32_t steps, wrong; steps++; orig(R); if (r >= 0 && (r & 255) != (int)(R->eax & 255) && wrong++ < 20) fprintf(stderr, "[step] %d, not %d\n", r & 255, (int)(R->eax & 255));
    if (steps % 200000 == 0) fprintf(stderr, "[step] %lu, wrong %lu\n", (unsigned long)steps, (unsigned long)wrong);
#else
    if (r < 0) { orig(R); return; }
    B(0x82513dcu) = 0;
    if (r & 0x100) { uint32_t d = 0x819bd90u + dir * 10, x = (rd32(at) + rd32(d)) & 255, y = (rd32(at + 4) + rd32(d + 4)) & 255; wr32(st, 0x84a03e4u + ((x & 254) * 2 + ((y << 8) & 0xfe00)) * 4); B(st + 8) = (uint8_t)r; }
    R->eax = (uint32_t)r & 255; RET(0);
#endif
}
void f_80bf1b0(CPU *R);
// ---------------- houses that level their ground ----------------
// 408080 moves the corners under a house, 16 and more, and after each one (44fde0) everything around was worked out again: 25 tiles, where people can walk,
// what stands there. The same tile came up to 16 times, 0.6 ms a corner on the ordinary 3DS, and at the end of a battle some 20 corners a turn. The loop
// of 408080 reads heights only, so the corners are noted there and what is around them is done once, when the loop is over.
#define LEVEL_ROWS 64
static struct { int n, x0, z0; uint16_t at[256]; uint64_t cell[LEVEL_ROWS / 2 + 4]; } level;
uint32_t level_corners, level_times, same_looks, new_looks;
// 422bd0 for the four half squares of a square: is the ground there even enough? bit: (x odd) + 2 * (z odd); two limits, for two maps
static uint32_t walk_square(uint32_t x, uint32_t z) {
    uint32_t c = sq(x, z), f = W(c); if (f & 0x80004) return 0;
    int32_t a = SH(c + 4), b = SH(sq(x, z + 2) + 4), d = SH(sq(x + 2, z + 2) + 4), e = SH(sq(x + 2, z) + 4), l0 = I(0x81aa450u), l1 = I(0x81aa454u); uint32_t r = 0;
#define LO2(p, q) ((p) < (q) ? (p) : (q))
#define HI2(p, q) ((p) > (q) ? (p) : (q))
    // the diagonal: which three corners a half square looks at, or all four
    for (int how = 0; how < 4; how++) {      // 0: x, z even; 1: z odd; 2: both odd; 3: x odd
        int32_t p, q, s, t; int all = (f & 1) ? (how & 1) : !(how & 1);
        if (all) p = a, q = b, s = d, t = e; else if (f & 1) { if (!how) p = a, q = b, s = t = e; else p = b, q = d, s = t = e; } else if (how == 1) p = a, q = b, s = t = d; else p = a, q = d, s = t = e;
        int32_t lo = LO2(LO2(LO2(0x400, p), q), LO2(s, t)), hi = HI2(HI2(HI2(0, p), q), HI2(s, t)) - lo; static const uint8_t bit[4] = {0, 2, 3, 1};
        if (hi <= l0) r |= 1u << bit[how]; if (hi <= l1) r |= 16u << bit[how];
    }
    return r;
}
static inline void walk_put(uint32_t x, uint32_t z, uint32_t r, uint32_t which) {      // which: the half squares to be noted
    for (int k = 0; k < 4; k++) if (which >> k & 1) { uint32_t i = ((z + (uint32_t)(k >> 1)) & 255) << 8 | ((x + (uint32_t)(k & 1)) & 255), m = 1u << (i & 7); uint32_t p = 0x856aabau + (i >> 3), q = 0x856cabau + (i >> 3); 
        B(p) = (uint8_t)(r >> k & 1 ? B(p) | m : B(p) & ~m); B(q) = (uint8_t)(r >> (k + 4) & 1 ? B(q) | m : B(q) & ~m); }
}
void walk_map(CPU *R, void (*orig)(CPU *)) { PROFILE(0xec)      // 422a60(place, radius): the two maps of where people can walk
    uint32_t w = ARG(0); int32_t r = (int16_t)ARG(1), n = r * 4 + 1; (void)orig; W(0x856aa74u) = 0x856aabau;
    if (n > 0) { int x0 = (int)(w & 255) - 2 * r, z0 = (int)(w >> 8 & 255) - 2 * r, x1 = x0 + n, z1 = z0 + n; if (n > 256) x1 = x0 + 256, z1 = z0 + 256;
        for (int z = z0 & ~1; z < z1; z += 2) for (int x = x0 & ~1; x < x1; x += 2) {
            uint32_t which = 15; if (x < x0) which &= 10; if (x + 1 >= x1) which &= 5; if (z < z0) which &= 12; if (z + 1 >= z1) which &= 3;
            walk_put((uint32_t)x & 255, (uint32_t)z & 255, walk_square((uint32_t)x & 255, (uint32_t)z & 255), which); } }
    RET(0);
}
static void ground_changed(CPU *R);
static void level_done(CPU *R) {
    if (!level.n) return;
    PROFILE(0xed) int n = level.n; level.n = 0; level_times++; level_corners += (uint32_t)n;
    uint64_t near_[LEVEL_ROWS / 2 + 4] = {0}, by[LEVEL_ROWS / 2 + 4] = {0}, walk[LEVEL_ROWS / 2 + 4] = {0};      // squares, from (x0, z0) on: people in them, buildings in them; the walking map
    for (int i = 0; i < n; i++) {
        int x = (int)((level.at[i] - (uint32_t)level.x0) & 255) >> 1, z = (int)(((level.at[i] >> 8) - (uint32_t)level.z0) & 255) >> 1;
        for (int k = -1; k < 2; k++) near_[z + k] |= 7ull << (x - 1), walk[z + k] |= 7ull << (x - 1); for (int k = -2; k < 2; k++) by[z + k] |= 15ull << (x - 2);
    }
    // 44ddf0: noted as changed, 5 x 5 squares for each corner
    for (int z = 0; z < LEVEL_ROWS / 2; z++) for (uint64_t m = level.cell[z]; m; m &= m - 1) {
        uint32_t x = (uint32_t)(level.x0 + 2 * __builtin_ctzll(m)) & 255, zz = (uint32_t)(level.z0 + 2 * z) & 255, g = GA_CHG - 0x4000 + (zz >> 1) * 128 + (x >> 1), k = W(GA_CHG); if (B(g)) continue;
        H(GA_CHG + 0x410 + k * 2) = (uint16_t)(zz << 8 | x); B(GA_CHG + 8 + k) = 1; B(g) = 1; W(GA_CHG) = ++k; if (k == 0x400) ground_changed(R);
    }
    memset(level.cell, 0, sizeof level.cell); ground_changed(R);
    // 44f2f0: who stands there has to look at the ground again, and buildings next to it
    W(0x824f470u) |= 2; const uint32_t things = 0x8490390u;
    for (int z = 0; z < LEVEL_ROWS / 2; z++) for (uint64_t m = by[z] | near_[z] | walk[z]; m; m &= m - 1) {
        int b = __builtin_ctzll(m); uint32_t x = (uint32_t)(level.x0 + 2 * b) & 255, zz = (uint32_t)(level.z0 + 2 * z) & 255, c = sq(x, zz);
        if (near_[z] >> b & 1) for (uint32_t t = W(things + (uint32_t)SH(c + 6) * 4); t; t = W(things + H(t + 0x20) * 4u)) W(t + 0xc) |= 4;
        if (by[z] >> b & 1) { uint32_t id = H(c + 8) & 0x3ffu; if (id) { if (W(c) & 0x200) W(c) |= 0x20000; W(W(things + id * 4) + 0xc) |= 4; } }
    }
    for (int i = 0; i < n; i++) for (uint32_t p = 0; p < 4; p++) {      // the computer's tribes: near their place?
        uint32_t t = 0x849d1c8u + p * 0xc65; if (!B(t + 0xc20) || W(t + 0x949)) continue;
        int32_t dx = (int16_t)(((level.at[i] & 0xfeu) + 1) << 8) - SH(t + 0x911), dz = (int16_t)(((level.at[i] >> 8 & 0xfeu) + 1) << 8) - SH(t + 0x913); if (abs(dx) < 7 << 9 && abs(dz) < 7 << 9) B(0x856eabau + p) = 1;
    }
    // 422a60: 5 x 5 half squares from two before the corner on: of the last square only its first half
    W(0x856aa74u) = 0x856aabau; uint64_t half[LEVEL_ROWS / 2 + 4][2] = {{0}};      // [0] even rows, [1] odd rows; two bits a square would not fit: even columns here, odd ones follow from the square before
    uint64_t odd[LEVEL_ROWS / 2 + 4][2] = {{0}};
    for (int i = 0; i < n; i++) {
        int x = (int)((level.at[i] - (uint32_t)level.x0) & 255) >> 1, z = (int)(((level.at[i] >> 8) - (uint32_t)level.z0) & 255) >> 1;
        for (int k = -1; k < 2; k++) for (int o = 0; o < (k < 1 ? 2 : 1); o++) half[z + k][o] |= 7ull << (x - 1), odd[z + k][o] |= 3ull << (x - 1);
    }
    for (int z = 0; z < LEVEL_ROWS / 2; z++) for (uint64_t m = walk[z]; m; m &= m - 1) {
        int b = __builtin_ctzll(m); uint32_t x = (uint32_t)(level.x0 + 2 * b) & 255, zz = (uint32_t)(level.z0 + 2 * z) & 255, which = (uint32_t)((half[z][0] >> b & 1) | (odd[z][0] >> b & 1) << 1 | (half[z][1] >> b & 1) << 2 | (odd[z][1] >> b & 1) << 3);
        walk_put(x, zz, walk_square(x, zz), which);
    }
}
int level_end(CPU *R, uint32_t esp, uint32_t esi) { if (level.n) { CPU c = *R; c.esp = esp - 64; level_done(&c); } return 0; }      // behind the loop of 408080
static int level_note(uint32_t c, int32_t h) {      // 0: this one in the game's way
    uint32_t i = (c - GA_LAND) >> 4, x = (i & 127) * 2, z = (i >> 7) * 2; if (h <= 0 || level.n >= 256) return 0;
    if (!level.n) level.x0 = (int)((x - 24) & 255), level.z0 = (int)((z - 24) & 255);
    int gx = (int)((x - (uint32_t)level.x0) & 255) >> 1, gz = (int)((z - (uint32_t)level.z0) & 255) >> 1; if (gx < 3 || gz < 3 || gx > LEVEL_ROWS / 2 - 4 || gz > LEVEL_ROWS / 2 - 4) return 0;
    // water next to it: the shore is put right (0 becomes 1) after each corner, so there the order counts
    for (int k = -2; k < 3; k++) { uint64_t m = 31ull << (gx - 2) & ~level.cell[gz + k]; for (; m; m &= m - 1) if (!H(sq((uint32_t)(level.x0 + 2 * __builtin_ctzll(m)), z + (uint32_t)(2 * k)) + 4)) return 0; }
    for (int k = -2; k < 3; k++) level.cell[gz + k] |= 31ull << (gx - 2);
    level.at[level.n++] = (uint16_t)(z << 8 | x); return 1;
}
void corner_set(CPU *R, void (*orig)(CPU *)) {      // 44fde0(corner, height, step, look around): one step nearer to that height
    uint32_t c = ARG(0); int32_t h = SH(c + 4), to = (int16_t)ARG(1), step = (int16_t)ARG(2), d = h - to, now = abs(d) <= step ? to : d > 0 ? h - step : h + step;
    if (rd32(R->esp) != 0x80083a2u || !B(R->esp + 16) || !d) { if (level.n) level_done(R); orig(R); return; }
    if (!level_note(c, (int16_t)now)) { if (level.n) level_done(R); orig(R); return; }
    H(c + 4) = (uint16_t)now; R->eax = (R->eax & ~255u) | (abs(d) <= step); RET(0);
}
// What a tile looks like is made from height, light and steepness of its four corners. A number of these, as they were when it was last painted: most of the tiles around a
// corner that moved look as before, and need no new picture. Forgotten when a game is loaded (the turns do not go on by one)
static uint32_t look_of[128 * 128];
static int look_new(uint32_t x, uint32_t z) {
    uint32_t s = 0x9e3779b9u; for (int i = 0; i < 4; i++) { uint32_t c = sq(x + (i & 1) * 2u, z + (i >> 1) * 2u); s = (s ^ ((uint32_t)H(c + 4) | (uint32_t)B(c + 13) << 16 | (uint32_t)B(c + 10) << 24)) * 0x85ebca6bu; s ^= s >> 15; }
    uint32_t *o = &look_of[(z >> 1) * 128 + (x >> 1)]; if (!s) s = 1; if (*o == s) { same_looks++; return 0; } *o = s; new_looks++; return 1;
}
static void looks_check(void) { static uint32_t last; uint32_t t = rd32(0x849d188u); if (t != last && t != last + 1) memset(look_of, 0, sizeof look_of); last = t; }
static void ground_changed(CPU *R) {
    looks_check();
    uint32_t n = W(GA_CHG), w; const uint32_t kind = 0x81aa328u;
    static const int8_t nx[9] = {0, 0, 2, 0, -2, 2, 2, -2, -2}, nz[9] = {0, 2, 0, -2, 0, 2, -2, -2, 2}, fx[7] = {-2, 0, 2, 4, 4, 4, 4}, fz[7] = {4, 4, 4, 4, 2, 0, -2};
    for (uint32_t i = 0; i < n; i++) {
        w = H(GA_CHG + 0x410 + i * 2); uint32_t x = w & 255, z = w >> 8, c = sq(x, z), f = W(c) | 0x10; int32_t h[9], top = 0, low = 0x401, at = 0; uint32_t p[9];
        for (int k = 0; k < 9; k++) { p[k] = sq(x + (uint32_t)nx[k], z + (uint32_t)nz[k]); h[k] = SH(p[k] + 4); if (h[k] > top) top = h[k]; if (h[k] < low) low = h[k], at = k; }
        int32_t m = (h[5] + h[1] + h[2] + h[0]) >> 2, e0 = abs(m - h[0]), e1 = abs(m - h[1]), e2 = abs(m - h[2]), e3 = abs(m - h[5]), e = e0 > e1 ? e0 : e1; if (e2 > e) e = e2; if (e3 > e) e = e3;
        f = e0 == e || e3 == e ? f | 1 : f & ~1u; B(c + 14) = (uint8_t)((B(c + 14) & 15) | at << 4);
        if (top) {
            if (!(f & 0x4000000)) { int32_t v = (top - low) >> 3; B(c + 10) = (uint8_t)(v > 127 ? 127 : v < 1 ? 1 : v); }
            f = low > 0 && top < 0x200 ? f | 0x20 : f & ~0x20u;
        } else if (!(f & 0x4000000)) B(c + 10) = 0;
        f &= ~0x1000000u;
        if (!h[0] && !h[1] && !h[2] && !h[5]) {      // water, and far from the shore
            int k; for (k = 1; k < 9 && !(B(p[k] + 1) & 2); k++) {}
            if (k == 9) {
                int32_t far_ = (int32_t)W(0x81aa450u) * 7 / 8, ok = h[3] <= far_ && h[4] <= far_ && h[6] <= far_ && h[7] <= far_ && h[8] <= far_;
                for (k = 0; ok && k < 7; k++) ok = SH(sq(x + (uint32_t)fx[k], z + (uint32_t)fz[k]) + 4) <= far_;
                if (ok) f |= 0x1000000;
            }
        }
        W(c) = f;
    }
    for (uint32_t i = 0; i < n; i++) {
        w = H(GA_CHG + 0x410 + i * 2); uint32_t x = w & 255, z = w >> 8, c = sq(x, z); int a0 = B(c + 10), a1 = B(sq(x, z + 2) + 10), a2 = B(sq(x + 2, z + 2) + 10), a3 = B(sq(x + 2, z) + 10);
        uint32_t f = W(c); f = a0 > 0xaa || a1 > 0xaa || a2 > 0xaa || a3 > 0xaa ? f | 0x40000 : f & ~0x40000u;
        uint32_t t = B(0x81aa318u + (uint32_t)((a0 != 0) + (a1 != 0) * 2 + (a2 != 0) * 4 + (a3 != 0) * 8)) & 15u; B(c + 12) = (uint8_t)((B(c + 12) & 0xf0) | t);
        if ((f & 0x1000000) && !(B(kind + t * 14) & 0x3c)) f &= ~0x1000000u;
        W(c) = f;
    }
    int keep = B(0x849c661u) & 0x80, sx = SH(0x8537aa8u), sz = SH(0x8537aaau), s0 = SH(0x8537aacu);
    for (uint32_t i = 0; i < n; i++) {
        w = H(GA_CHG + 0x410 + i * 2); uint32_t x = w & 255, z = w >> 8, c = sq(x, z);
        if (!keep && !H(c + 4) && (B(kind + (B(c + 12) & 15u) * 14) & 1) && (B(kind + (B(sq(x, z - 2) + 12) & 15u) * 14) & 1) && (B(kind + (B(sq(x - 2, z - 2) + 12) & 15u) * 14) & 1) && (B(kind + (B(sq(x - 2, z) + 12) & 15u) * 14) & 1)) H(c + 4) = 1;
        if (B(GA_CHG + 8 + i)) { int h = SH(c + 4), v = ((SH(sq(x, z + 2) + 4) - h) * sz - (h - SH(sq(x + 2, z) + 4)) * sx + s0) / 0x15e + ((B(c + 14) & 15) + 8) * 16; B(c + 13) = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }
    }
    if (B(DA(5d45a8)) == 3) for (uint32_t i = 0; i < n; i++) if (B(GA_CHG + 8 + i)) {      // the picture of the tile is old now
        w = H(GA_CHG + 0x410 + i * 2); uint32_t x = (w & 255) >> 1, z = w >> 9; if (!look_new(w & 255, w >> 8) && n < 0x400 && checking <= 0) continue; int32_t t = SH(W(DA(9bcfc8)) + (z * 128 + x) * 2);
        if (t >= 0) { uint32_t r = W(DA(9bcfd8)) + (uint32_t)t * 8; B(r + 2) &= 0xfd; B(r + 3)++; }
        uint32_t to = W(DA(5d45b0)) + ((x & ~31u) << 11) + ((z & ~31u) << 13) + ((x & 31) << 3) + ((z & 31) << 11);
        if (B(0x8495da8u) & 4) { uint32_t sp = R->esp; wr32(sp - 4, to); wr32(sp - 8, w); wr32(sp - 12, 0); R->esp = sp - 12; f_80bf1b0(R); R->esp = sp; } else if (in_turn) paint_note(R, w, to); else shade_tile(w, to);
        B(DA(9bc318) + (x >> 2) + (z & ~3u) * 8) = 1;
    }
    for (uint32_t i = 0; i < n; i++) { w = H(GA_CHG + 0x410 + i * 2); B(GA_CHG - 0x4000 + (w >> 9) * 128 + ((w & 255) >> 1)) = 0; }      // the game cleared all 16 KB, each turn, and with them the cache
    W(GA_CHG) = 0; W(0x849c661u) &= 0xffffff7fu;
}
// 804df40. With landcheck.txt: both ways, compared
void land_changed(CPU *R, void (*orig)(CPU *)) { PROFILE(0xd6)
    if (checking > 0) {
        static uint8_t *was, *mine; static uint32_t same, diff, squares; const uint32_t at[5] = {GA_LAND, W(DA(5d45b0)), W(DA(9bcfd8)), DA(9bc318), GA_CHG - 0x4000}, len[5] = {0x40000, 0x100000, 0x1000, 0x400, 0x4000}; uint32_t all = 0, o = 0, n = W(GA_CHG);
        for (int i = 0; i < 5; i++) all += len[i]; if (!was) was = malloc(all), mine = malloc(all);
        if (!was || !mine) { static int said; if (!said++) fprintf(stderr, "[check] no memory for the ground\n"); orig(R); return; }
        for (int i = 0; i < 5; o += len[i++]) memcpy(was + o, PTR(at[i]), len[i]); uint32_t flag = W(0x849c661u);
        ground_changed(R); o = 0;
        for (int i = 0; i < 5; o += len[i++]) { memcpy(mine + o, PTR(at[i]), len[i]); memcpy(PTR(at[i]), was + o, len[i]); } W(GA_CHG) = n; W(0x849c661u) = flag; orig(R); o = 0; int bad = -1;
        for (int i = 0; i < 5; o += len[i++]) if (memcmp(mine + o, PTR(at[i]), len[i])) bad = i;
        squares += n; if (bad < 0) same++; else if (diff++ < 10) fprintf(stderr, "[bad] ground changed: part %d, %lu squares\n", bad, (unsigned long)n);
        static uint32_t said, sq0; if (n && squares - sq0 > 500) { sq0 = squares; fprintf(stderr, "[check] ground changed %lu times alike, %lu not, %lu squares\n", (unsigned long)same, (unsigned long)diff, (unsigned long)squares); } (void)said; return;
    }
    ground_changed(R); RET(0);
}
// ---------------- the round map ----------------
// 420040 made the game's own round map in every picture: the ground, and a dot for every person. The bottom screen has a map of ours (panel3ds.c) and
// nobody saw that one: 1.6 ms a picture on the ordinary 3DS. Now it is made when it is asked for (41fce0 shows it), and it has not been so far.
static void (*map_orig)(CPU *); uint32_t map_saved, map_made;
void map_make(CPU *R, void (*orig)(CPU *)) { map_orig = orig; map_saved++; RET(0); }
void map_show(CPU *R, void (*orig)(CPU *)) {
    if (map_orig) { uint32_t sp = R->esp; wr32(sp - 4, 0); R->esp = sp - 4; map_orig(R); R->esp = sp; map_orig = NULL; map_made++; }
    orig(R);
}
// ---------------- walks over everything there is ----------------
// 2000 things of 179 bytes in a chain: each step waits for the memory. The order of the last walk tells what comes next; if it is wrong now, nothing is lost.
static uint32_t chain[2048]; static int chain_n;
#define CHAIN_AHEAD(i) (chain[(i) + 3 < chain_n ? (i) + 3 : 0])
void things_clear(CPU *R, void (*orig)(CPU *)) { PROFILE(0xd8)      // 4eca90
    int i = 0; for (uint32_t t = W(0x8490324u); t; i++) {
        if (i < 2045) { uint32_t a = CHAIN_AHEAD(i); if (a) { AHEAD(a + 4); AHEAD(a + 0x35); } chain[i] = t; }
        uint32_t f = H(t + 0x35); if (f & 1) H(t + 0x35) = (uint16_t)(f & 0xfffe); t = W(t + 4);
    }
    chain_n = i < 2045 ? i : 2045;
    for (uint32_t t = W(0x8490330u); t; t = W(t + 4)) { uint32_t f = H(t + 0x35); if (f & 1) H(t + 0x35) = (uint16_t)(f & 0xfffe); }
    RET(0);
}
void f_80ee7b0(CPU *R);
void things_animate(CPU *R, void (*orig)(CPU *)) {      // 4ee770
    if (!(B(0x849c661u) & 2)) for (int k = 0; k < 2; k++) {
        int i = 0; for (uint32_t t = W(k ? 0x8490330u : 0x8490324u); t; i++) {
            if (!k && i < chain_n) { uint32_t a = CHAIN_AHEAD(i); if (a) { AHEAD(a + 4); AHEAD(a + 0x24); AHEAD(a + 0x3b); } }
            uint32_t sp = R->esp; wr32(sp - 4, t); wr32(sp - 8, 0); R->esp = sp - 8; f_80ee7b0(R); R->esp = sp; t = W(t + 4);
        }
    }
    RET(0);
}
int thing_ahead(CPU *R, uint32_t esp, uint32_t esi) { if (esi) for (uint32_t i = 0; i < 192; i += 32) AHEAD(esi + i); return 0; }      // 4ec6f0: the next one, while this one has its turn
int turn_begin(CPU *R, uint32_t esp, uint32_t esi) { stage(ST_TURN); in_turn = had_turn = 1; turn_k = 0; turn_count++; turn_t = svcGetSystemTick(); return 0; }
int turn_end(CPU *R, uint32_t esp, uint32_t esi) { turn_part(R, esp, esi); in_turn = 0; paint_some(R, esp); stage(ST_REST);
    static int said; static uint32_t s0, a0, d0; uint32_t us = turn_us[5];
    if (us > 35000 && said < 400) { said++; fprintf(stderr, "[turn] %lu ms, of it ways %lu ms; ways known %lu, ground asked %lu done %lu\n", (unsigned long)us / 1000, (unsigned long)way_us / 1000, (unsigned long)(way_saved - s0), (unsigned long)(paint_asked - a0), (unsigned long)(paint_done - d0)); }
    way_us = 0; s0 = way_saved; a0 = paint_asked; d0 = paint_done; return 0; }
// ---------------- the pictures of the people, packed into shared textures ----------------
// The game had six pages of 128 x 128: in a big battle a new picture threw others out all the time, and a page was made anew almost every frame.
#ifndef PAGES
#define PAGES 24
#endif
#ifndef PAGES2
#define PAGES2 8
#endif
uint8_t *d3d_pixels(uint32_t surf, int *pitch, int *w, int *h, uint32_t *alpha);
int sprite_pages(CPU *R, uint32_t esp, uint32_t esi) { W(DA(5d20fc)) = PAGES; W(DA(5d2100)) = PAGES2; return 0; }
// The game made a whole page anew for each new picture: all of its pictures sorted, given places and unpacked again, in nearly every picture while the
// view turns (2 to 3 ms on the ordinary 3DS). Now a new one goes where there is room; if there is none, the page not used for the longest time is emptied.
// The game's own way stays for what does not fit. nopack.txt: as it was
typedef struct { uint32_t pg, first; int n; uint8_t h[128]; int fw, fh; } Room;      // height taken in each pair of columns; the smallest that found no place
static Room room_of[3][PAGES]; static int room_cur[3]; uint32_t pack_n[4];           // pictures added, pages emptied, times the game did it, its reasons
static void guest_free(CPU *R, uint32_t p) { uint32_t sp = R->esp; wr32(sp - 4, p); wr32(sp - 8, 0); R->esp = sp - 8; void f_815ad50(CPU *R); f_815ad50(R); R->esp = sp; }
static int room_find(Room *m, int cols, int H_, int w, int h, int *x, int *y) {
    if (w >= m->fw && h >= m->fh) return 0;
    int c = (w + 1) / 2, best = 1 << 30;
    for (int i = 0; i + c <= cols; ) { int top = 0, at = i; for (int k = i; k < i + c; k++) if (m->h[k] >= top) { top = m->h[k]; at = k; } if (top + h <= H_ && top < best) { best = top; *x = i * 2; *y = top; } i = top + h <= H_ ? i + 1 : at + 1; }
    if (best == 1 << 30) { m->fw = w; m->fh = h; return 0; }
    return 1;
}
static void room_take(Room *m, int x, int y, int w, int h) { for (int k = x / 2; k < (x + w + 1) / 2; k++) m->h[k] = (uint8_t)(y + h); }
static int pack_own(CPU *R, uint32_t a, int A) {
    static int off = -1; if (off < 0) off = access("/3ds/populous/nopack.txt", F_OK) == 0;
    uint32_t n = W(a + 0x10), np = W(a + 0xc), now = W(a + 0x1443c), pw = W(a + 0x1446c), ph = W(a + 0x14470); static uint32_t pic[32]; static struct { uint8_t pg, x, y; } to[32]; static Room m[PAGES]; uint8_t empty[PAGES] = {0}, used[PAGES] = {0};
    if (off || n > 32 || !np || np > PAGES || pw > 256 || (pw & 1) || ph > 255) return 0;
    for (uint32_t i = 0; i < n; i++) { uint32_t p = W(a + 0x14 + i * 4), h = W(p + 0x20), k = i; if (W(p) || !W(p + 0x1c) || W(p + 0x1c) > pw || h > ph) return 0; for (; k && W(pic[k - 1] + 0x20) < h; k--) pic[k] = pic[k - 1]; pic[k] = p; }
    for (uint32_t k = 0; k < np; k++) {
        uint32_t pg = a + 0x12018 + k * 36; Room *o = &room_of[A][k];
        if (o->pg != pg || o->first != W(pg + 0x18) || o->n < 0) { memset(o, 0, sizeof *o); o->pg = pg; o->first = W(pg + 0x18); o->fw = o->fh = 1 << 20; for (uint32_t p = o->first; p; p = W(p + 0x2c)) for (int c = I(p + 0x14) / 2, y = I(p + 0x18) + I(p + 0x20); c < (I(p + 0x14) + I(p + 0x1c) + 1) / 2 && c < 128; c++) if (o->h[c] < y) o->h[c] = (uint8_t)y; }
        m[k] = *o;
    }
    int cur = room_cur[A] < (int)np ? room_cur[A] : 0;
    for (uint32_t i = 0; i < n; i++) {
        int w = I(pic[i] + 0x1c), h = I(pic[i] + 0x20), x = 0, y = 0, k = -1;
        for (uint32_t j = 0; j < np; j++) { int q = (cur + (int)j) % (int)np; if (room_find(&m[q], (int)pw / 2, (int)ph, w, h, &x, &y)) { k = q; break; } }
        if (k < 0) {      // empty the page whose pictures were not used for the longest time
            uint32_t old = 2; for (uint32_t j = 0; j < np; j++) { if (used[j]) continue; uint32_t least = ~0u; for (uint32_t p = W(a + 0x12030 + j * 36); p; p = W(p + 0x2c)) if (now - W(p + 0x38) < least) least = now - W(p + 0x38); if (least > old) { old = least; k = (int)j; } }
            if (k < 0) return 0;
            empty[k] = 1; memset(m[k].h, 0, sizeof m[k].h); m[k].fw = m[k].fh = 1 << 20; if (!room_find(&m[k], (int)pw / 2, (int)ph, w, h, &x, &y)) return 0;
        }
        to[i].pg = (uint8_t)k; to[i].x = (uint8_t)x; to[i].y = (uint8_t)y; used[k] = 1; cur = k; room_take(&m[k], x, y, w, h);
    }
    int pitch, sw, sh; uint32_t am, am0; if (!d3d_pixels(W(a + 0x14440), &pitch, &sw, &sh, &am0)) return 0;
    for (uint32_t k = 0; k < np; k++) if (used[k] && (!d3d_pixels(W(a + 0x12018 + k * 36), &pitch, &sw, &sh, &am) || am != am0 || sw != (int)pw || sh != (int)ph)) return 0;
    for (uint32_t k = 0; k < np; k++) if (empty[k]) {
        uint32_t pg = a + 0x12018 + k * 36; for (uint32_t p = W(pg + 0x18), q; p; p = q) { q = W(p + 0x2c); W(a + 0x2014 + W(p + 0x30) * 4) = 0; guest_free(R, W(p + 0x34)); guest_free(R, p); }
        W(pg + 0x18) = W(pg + 0x1c) = 0; uint8_t *d = d3d_pixels(W(pg), &pitch, &sw, &sh, &am); for (int y = 0; y < sh; y++) memset(d + y * pitch, 0, (size_t)sw * 2); pack_n[1]++;
    }
    float iw = 1.0f / (float)pw, ih = 1.0f / (float)ph;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t p = pic[i], pg = a + 0x12018 + to[i].pg * 36u, l = W(pg + 0x1c), d = W(p + 0x34), sp = R->esp, c = R->ecx;
        W(p) = pg; W(p + 0x14) = to[i].x; W(p + 0x18) = to[i].y; W(p + 4) = bits((float)to[i].x * iw); W(p + 8) = bits((float)to[i].y * ih); W(p + 0xc) = bits((float)W(p + 0x1c) * iw); W(p + 0x10) = bits((float)W(p + 0x20) * ih);
        if (l) W(l + 0x2c) = p; else W(pg + 0x18) = p; W(pg + 0x1c) = p; W(p + 0x24) = W(p + 0x28) = W(p + 0x2c) = 0;
        R->ecx = d; guest_call(R, W(W(d)), 2, W(pg), p); R->esp = sp; R->ecx = c; pack_n[0]++;
    }
    for (uint32_t k = 0; k < np; k++) if (used[k]) { m[k].first = W(a + 0x12030 + k * 36); room_of[A][k] = m[k]; } else { room_of[A][k].fw = m[k].fw; room_of[A][k].fh = m[k].fh; }
    room_cur[A] = cur; return 1;
}
static void pack_pages(CPU *R, uint32_t a) {
    int A = a == DA(993080) ? 0 : a == DA(9a7920) ? 1 : 2;
    if (W(a + 0x10) && !pack_own(R, a, A)) { pack_n[2]++; thiscall(R, DA(460970), a); for (int k = 0; k < PAGES; k++) room_of[A][k].n = -1; return; }
    W(a + 0x14894) = W(a + 0x14898) = W(a + 0x1489c) = 0; W(a + 0x1443c)++; W(a + 4) = 0;       // nothing new: only the number of the picture
}
void page_clear(CPU *R, void (*orig)(CPU *)) { PROFILE(0xc4)
    int p, w, h; uint32_t a, c = W(R->esp + 8) & 0xffff; uint8_t *d = d3d_pixels(W(R->esp + 4), &p, &w, &h, &a); if (!d) { orig(R); return; }
    if (c == 0 && p == w * 2) memset(d, 0, (size_t)p * h);
    else for (; h--; d += p) for (int x = 0; x < w; x++) ((uint16_t *)(void *)d)[x] = (uint16_t)c;
    R->eax = 0; RET(0);
}
// One picture unpacked into its place; with flag 1 its colours run a pixel over the edge, with no alpha, for the smoothing
void sprite_cell(CPU *R, void (*orig)(CPU *)) { PROFILE(0xc5)
    uint32_t e = R->esp, head = W(e + 4), rect = W(e + 20), flags = W(e + 24), sh = W(e + 28) & 31, one = 1u << sh, amask; int pitch, sw, shh;
    uint8_t *mem = d3d_pixels(W(e + 8), &pitch, &sw, &shh, &amask); if (!mem) { orig(R); return; }
    int px = I(e + 12), py = I(e + 16), left = I(rect), top = I(rect + 4), w = (int)((I(rect + 8) - left + one - 1) >> sh), h = (int)((I(rect + 12) - top + one - 1) >> sh), rows = H(head + 6);
    const int8_t *s = (const int8_t *)PTR(W(head)); const uint32_t *pal = (const uint32_t *)PTR(R->ecx); uint16_t *base = (uint16_t *)(void *)mem + px, *end = (uint16_t *)(void *)(mem + pitch * shh);
    for (int y = 0; y < rows; y++) {
        uint16_t *d = (uint16_t *)(void *)((uint8_t *)base + (((y - top) >> sh) + py) * pitch); int x = -left, n;
        while ((n = *s++) != 0) {
            if (n < 0) { x -= n; continue; }
            const uint8_t *q = (const uint8_t *)s; s += n; int to = x + n;
            if (!sh) { uint16_t *o = d + x; if (o < (uint16_t *)(void *)mem || o + n > end) { x = to; continue; } for (; n--; ) *o++ = (uint16_t)pal[*q++]; }
            else for (int i = x; i < to; i += (int)one, q += one) { uint16_t *o = d + (i >> sh); if (o >= (uint16_t *)(void *)mem && o < end) *o = (uint16_t)pal[*q]; }
            x = to;
        }
        for (uint32_t i = one - 1; i; i--, y++) while ((n = *s++) != 0) if (n > 0) s += n;
    }
    if ((flags & 1) && w > 0 && h > 0 && w <= 256) {
        uint16_t m = (uint16_t)~amask, was[256]; uint8_t *l = (uint8_t *)base + py * pitch;
        for (int y = 0; y < h; y++, l += pitch) { uint16_t *d = (uint16_t *)(void *)l, a = d[0];
            for (int x = 1; x < w; x++) { uint16_t c = d[x]; if (!c != !a) { if (c) d[x - 1] = c & m; else d[x] = a & m; } a = c; } }
        l = (uint8_t *)base + py * pitch; memcpy(was, l, (size_t)w * 2);
        for (int y = 1; y < h; y++) { uint16_t *u = (uint16_t *)(void *)l, *d = (uint16_t *)(void *)(l += pitch);
            for (int x = 0; x < w; x++) { uint16_t c = d[x], a = was[x]; if (!c != !a) { if (c) u[x] = c & m; else d[x] = a & m; } was[x] = c; } }
    }
    R->eax = 0; RET(8);
}
// The size of a person's record: where its picture lies in the page and on the screen
static uint32_t blank[8], nblank;      // pictures with nothing in them: once the game has looked, they are left out
static inline int is_blank(uint32_t e) { for (uint32_t i = 0; i < nblank; i++) if (blank[i] == e) return 1; return 0; }
static inline int size_sprite(uint32_t r) {
    uint32_t f = W(r + 0x20), bank = W(r + 0x2c), e = W(bank + 4) + H(r + 0x30) * 36, id, n;
    if ((f & 12) || !W(e + 0x14) || !(id = W(e + (f & 16 ? 0x20 : 0x1c))) || !(n = W(W(bank + (f & 2 ? 0x14 : 0x10)) + id * 4 + 0x2014))) return 0;
    uint32_t page = W(n), c = W(r + 0xc), m = W(r + 0x32), cfg = W(DA(afc2f4)); float inv = F(page + 0x10), u = F(n + 4), v = F(n + 8), w = F(n + 12), h = F(n + 16), a, b, k;
    if (!(f & 0x20)) {
        k = F(DA(5dd334)) * inv;
        if (W(cfg + 0x640) == 1) { if (!W(DA(5d54c8))) c |= 0x20; a = b = inv * F(DA(58f880)); } else { c |= 0x20; a = F(DA(5dd328)) * inv; b = F(DA(5dd330)) * inv; }
    } else { k = 0; a = F(DA(5dd324)) * inv; b = F(DA(5dd32c)) * inv; }
    float u0 = a + u, v0 = a + v, u1 = b + u + w, v1 = b + v + h, ox, oy, sx = F(r + 0x46), sy = F(r + 0x4a), fw = (float)H(e), fh = (float)H(e + 2), cw = (float)W(e + 0x14), ch = (float)W(e + 0x18);
    if (m & 1) { float t = u0; u0 = u1 + k; u1 = t + k; ox = (float)(H(e) - W(e + 0x14) - W(e + 0xc)); } else ox = (float)W(e + 0xc);
    if (m & 2) { float t = v0; v0 = v1 + k; v1 = t + k; oy = (float)(H(e + 2) - W(e + 0x18) - W(e + 0x10)); } else oy = (float)W(e + 0x10);
    if (fw != sx) { float q = sx / fw; ox *= q; cw *= q; } if (fh != sy) { float q = sy / fh; oy *= q; ch *= q; }
    if (W(r + 0x52)) c |= 8;
    W(r + 0xc) = c; W(r + 0x18) = W(page + 0xc); W(r + 0x24) = bits(F(r + 0x24) + ox); W(r + 0x28) = bits(F(r + 0x28) + oy);
    W(r + 0x36) = bits(u0); W(r + 0x3a) = bits(v0); W(r + 0x3e) = bits(u1); W(r + 0x42) = bits(v1); W(r + 0x46) = bits(cw); W(r + 0x4a) = bits(ch);
    return 1;
}
void sprite_size(CPU *R, void (*orig)(CPU *)) { if (size_sprite(R->ecx)) { R->eax = 0x5a; RET(0); } else orig(R); }
// Pictures with holes (people, trees, thatched roofs): every texel is there or it is not. The game drew them one by one from the back,
// 500 changes of texture in a battle. With their depth written they may go by texture, 50 changes. Truly half-seen things stay in order.
#define NCUT 256
static uint32_t cut_of[3080], cut_id[2][NCUT], cut_head[2][NCUT]; static int ncut[2];
static inline int whole(uint32_t vt, uint32_t r, uint32_t was, uint32_t f) {
    if (vt == VT_SPRITE) return (f & 3) == 2 && W(r + 0x4e) >> 24 == 255;
    if ((f & 0x147) != 1 || !(was & 2)) return 0;
    return vt == VT_FACE ? W(r + 8) == 1 : vt == VT_TRI && (W(r + 0x30) & W(r + 0x50) & W(r + 0x70)) >> 24 == 255;
}
typedef struct { int on; uint32_t from, end, keep, set, m1, c1, c2; float dz; } Late;
static Late late, draw_late; static uint32_t heads_none; uint32_t late_n, late_odd; int gpu_worker_ready(void);
void list_sort(CPU *R, void (*orig)(CPU *)) { PROFILE(0xa5) STAGE(ST_SORT);
    uint32_t t = R->ecx;
    W(t + 0x248046) = 0; gpu_list_done();      // its records and textures are what is changed here
#ifdef ATLASLOG
    { static uint32_t n; static const uint32_t at[3] = {DA(993080), DA(9a7920), DA(a50320)}; static uint32_t s[3], f[3], m[3], us[3]; for (int i = 0; i < 3; i++) { uint32_t c = W(at[i] + 0x10); if (c) f[i]++; s[i] += c; if (c > m[i]) m[i] = c; uint64_t t0 = svcGetSystemTick(); pack_pages(R, at[i]); us[i] += (uint32_t)((svcGetSystemTick() - t0) / 268); }
      if (++n % 120 == 0) { for (int i = 0; i < 3; i++) fprintf(stderr, "[atlas] %d: new %lu in %lu of 120 pictures, most %lu, %lu us a picture\n", i, (unsigned long)s[i], (unsigned long)f[i], (unsigned long)m[i], (unsigned long)us[i] / 120); memset(s, 0, sizeof s); memset(f, 0, sizeof f); memset(m, 0, sizeof m); memset(us, 0, sizeof us); } }
#else
    pack_pages(R, DA(993080)); pack_pages(R, DA(9a7920)); pack_pages(R, DA(a50320));
#endif
#ifdef ATLASLOG
    { static uint32_t n, big[3], was[3]; for (int i = 0; i < 3; i++) { uint32_t a = i == 0 ? DA(993080) : i == 1 ? DA(9a7920) : DA(a50320); (void)was; if (n % 120 == 0) { fprintf(stderr, "[atlas] %d: pages %lu, %lu x %lu, uploads so far %lu; used", i, (unsigned long)W(a + 0xc), (unsigned long)W(a + 0x1446c), (unsigned long)W(a + 0x14470), (unsigned long)big[i]); for (uint32_t k = 0; k < W(a + 0xc) && k < 24; k++) { int c = 0; uint32_t px = 0; for (uint32_t q = W(a + 0x12030 + k * 36); q; q = W(q + 0x2c)) c++, px += W(q + 0x1c) * W(q + 0x20); fprintf(stderr, " %d/%lu%%", c, (unsigned long)(px * 100 / (W(a + 0x1446c) * W(a + 0x14470)))); } fprintf(stderr, "\n"); } } n++; }
#endif
#ifdef SORTLOG
    { static uint32_t no; if (no++ % 200 == 100) fprintf(stderr, "[sort] lean %d/%d, stereo %d, checking %d, ours %lu of %lu, want %lu, pool %lx, odd %lu %lu %lu\n", lean_now, lean, g_stereo, checking, (unsigned long)ours, (unsigned long)H(t + 0x1c), (unsigned long)want_n, (unsigned long)pool2, (unsigned long)land_odd[0], (unsigned long)land_odd[1], (unsigned long)land_odd[2]); }
#endif
    if (nfresh) fresh_tiles();
    late.on = 0;
    if (lean_now && !gl_sort && !gl_on && !g_stereo && checking <= 0 && ours == H(t + 0x1c) && ours != W(t + 0x18) && want_n <= NWANT && gpu_worker_ready()) {
        static const uint32_t at[3] = {DA(993080), DA(9a7920), DA(a50320)};
        for (int i = 0; i < 3; i++) for (uint32_t k = 0, n = W(at[i] + 0xc); k < n && k < PAGES; k++) { uint32_t q = W(at[i] + 0x12030 + k * 36), pg = q ? W(q) : 0; if (pg) d3d_touch(W(pg + 0xc)); }
        for (int i = 0; i < nodd; i++) { uint32_t r = odd_of[i]; if (thiscall(R, W(VT_SPRITE), r) != 0x5a) rt_fatal("draw list"); W(r + 4) = KNOWN; if (W(r + 0x18)) d3d_touch(W(r + 0x18)); uint32_t e = W(W(r + 0x2c) + 4) + H(r + 0x30) * 36; if (!W(e + 0x14) && !is_blank(e) && nblank < 8) blank[nblank++] = e; }
        for (uint32_t i = 0; i < want_n; i++) d3d_touch(want_of[i]);
        uint32_t cfg = W(DA(afc2f4)), m1 = W(cfg + 0x6cc), m2 = W(cfg + 0x6d0);
        late = (Late){1, arena(t), W(t + 0x20002a), W(DA(5d56ec)), W(DA(5d56e8)), m1, m1 == 1 ? 4 : m1 == 2 ? 1 : m1 == 4 ? 2 : 0, m2 == 1 ? 4 : m2 == 2 ? 1 : m2 == 4 ? 2 : 0, F(DA(58f4ec))};
        others = 0; lands = 1; ncut[0] = ncut[1] = 0; memset(tile_head, 0, sizeof tile_head); list_stereo = 0; W(DA(59df7c)) = 1; W(DA(59df80)) = 0;
        if (heads_none <= W(DA(a6910c))) { for (uint32_t i = 0, n = W(DA(a6910c)); i <= n; i++) W(t + 0x24502e + i * 4) = 0; heads_none = W(DA(a6910c)) + 1; }
        W(t + 0x10) = late.end - late.from; W(t + 0x24805a) = ours; W(t + 0x248032) = W(t + 0x248036) = 0; late_n++; R->eax = 0; RET(0); return;
    }
#if defined(BENCH) || defined(SORTLOG)
    { static uint32_t no; if (lean_now && checking <= 0 && no++ % 200 == 100) { uint32_t k[8] = {0}; for (uint32_t r = arena(t), i = 0; i < H(t + 0x1c) && r < W(t + 0x20002a); i++) { uint32_t v = W(r), z = v == VT_TRI ? 0x80 : v == VT_QUAD ? 0xa0 : v == VT_ATLASTRI ? 0x84 : v == VT_SPRITE ? 0x5a : v <= VT_TILE ? 0x20 : 0; k[v == VT_TRI ? 0 : v == VT_QUAD ? 1 : v == VT_ATLASTRI ? 2 : v == VT_SPRITE ? 3 : v <= VT_TILE ? 4 : 5]++; if (!z) { k[6] = v; break; } r += z; }
        fprintf(stderr, "[sort] fresh %lu late %lu; here: ours %lu of %lu, textures %lu; tri %lu quad %lu atlas %lu sprite %lu lean %lu, then %lx; %d %d\n", (unsigned long)fresh_n, (unsigned long)fresh_late, (unsigned long)ours, (unsigned long)H(t + 0x1c), (unsigned long)want_n, (unsigned long)k[0], (unsigned long)k[1], (unsigned long)k[2], (unsigned long)k[3], (unsigned long)k[4], (unsigned long)k[6], gpu_worker_ready(), (int)W(t + 0x18)); } }
#endif
    heads_none = 0; uint32_t heads = t + 0x24502e;
    for (uint32_t i = 0, n = W(DA(a6910c)); i <= n; i++) W(heads + i * 4) = 0;
    uint32_t end = W(t + 0x20002a), cfg = W(DA(afc2f4)), m1 = W(cfg + 0x6cc), m2 = W(cfg + 0x6d0), opaque = 0, tail = 0, head = 0, count = 0, last = 0; others = lands = 0; memset(tile_head, 0, sizeof tile_head);
    uint32_t keep = W(DA(5d56ec)), set = W(DA(5d56e8)), c1 = m1 == 1 ? 4 : m1 == 2 ? 1 : m1 == 4 ? 2 : 0, c2 = m2 == 1 ? 4 : m2 == 2 ? 1 : m2 == 4 ? 2 : 0;
    ncut[0] = ncut[1] = 0;
    float z = flt(0x3f7fbe77), dz = F(DA(58f4ec));
    // With the landscape made by the GPU the depth cannot be the number of the record: it follows from the number of its list of distance, for both alike
    int by_list = gl_sort, seg = 0, at = 0, next = 0x7fffffff, in = 0; float zs = 1.0f / 65536; if (by_list) { gl_sort = 0; next = nseg ? segs[0].at : next; z = .9985f; dz = 1.0f / 32768; gl_flags = (0 & keep) | set; lands += gl_n; }
#define DEPTH() do { if (by_list) { while (at >= next) { int k = segs[seg++].k; next = seg < nseg ? segs[seg].at : 0x7fffffff; in = k > 0; if (in) { z = .25f + .68f * (float)(k + 1) / 3586; dz = zs / 2; z -= dz; } else { z = .2499f; dz = 1.0f / 32768; } if (in && z > .5f) dz = zs / 2; } at++; } } while (0)
    W(DA(59df7c)) = 1; list_stereo = g_stereo && nseg;
    if (list_stereo) {      // before the walk: the sky; its last list, the nearest: whatever comes after it, on the screen
        float *f = far_of[half]; int n = H(t + 0x1c), i = 0; if (n > 65536 / 8) n = 65536 / 8; near_z = I(DA(87ca64)); if (near_z < 256) near_z = 256;
        for (int g = 0; g <= nseg; g++) { int e = g < nseg ? segs[g].at : n; float w = !g ? 0 : segs[g - 1].k <= 1 ? 1 : apart(segs[g - 1].k * 16); if (e > n) e = n; for (; i < e; i++) f[i] = w; }
    }
    if (H(t + 0x1c) != W(t + 0x18)) {
        W(t + 0x10) = end - arena(t);
        for (uint32_t r = arena(t), size; r < end; r += size) {
            uint32_t vt = W(r); DEPTH(); AHEAD(r + (vt == VT_TRI ? 0x100u : vt == VT_QUAD ? 0x140u : 0x80u));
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
            else if (vt == VT_SPRITE && size_sprite(r)) size = 0x5a;
            else { size = thiscall(R, W(vt), r); if (!size) rt_fatal("draw list");
                if (vt == VT_SPRITE && nblank < 8) { uint32_t e = W(W(r + 0x2c) + 4) + H(r + 0x30) * 36; if (!W(e + 0x14) && !is_blank(e)) blank[nblank++] = e; }
                if (vt != VT_ATLASQUAD && vt != VT_SPRITE && vt != VT_ATLASTRI) others++; }
            uint32_t f = W(r + 0xc), was = f, k = f & 0x40 ? m1 == 1 ? 5 : 1 : f & 2 ? c2 : f & 1 ? c1 : 0;
            f = (((f & ~7u) | k) & keep) | set; W(r + 0x10) = f; W(r + 0x14) = bits(z); z -= dz; count++;
            if (!(f & 3)) { uint32_t tex = W(r + 0x18), h = heads + (tex ? W(tex + 0x4c) * 4 : 0); uint32_t n = W(h); if (!n && tex) d3d_touch(tex); W(r + 4) = n; W(h) = r; opaque++; }
            else if (lands && whole(vt, r, was, f) && W(r + 0x18) && W(W(r + 0x18) + 0x4c) < 3080 && ncut[0] < NCUT && ncut[1] < NCUT) {
                uint32_t tex = W(r + 0x18), id = W(tex + 0x4c), h = cut_of[id]; if (!h) { int s = vt == VT_SPRITE; d3d_touch(tex); cut_id[s][ncut[s]++] = id; } W(r + 4) = h; cut_of[id] = r;
            }
            else { uint32_t tex = W(r + 0x18); if (tex && tex != last) d3d_touch(last = tex); if (tail) W(tail + 8) = r; else head = r; tail = r; W(r + 8) = 0; }
        }
        W(t + 0x24805a) = count;
        for (int s = 0; s < 2; s++) for (int i = 0; i < ncut[s]; i++) { uint32_t *h = &cut_of[cut_id[s][i]]; cut_head[s][i] = *h; *h = 0; }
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
static CPU *flush_cpu; static uint32_t heads[1024], clear_head, draw_cut[2][NCUT]; static int draw_ncut[2];
// The order of list_sort on the second core, for a list of nothing but our own records; the textures are ready
#define NLATE 256
static uint32_t late_of[3080]; static uint16_t late_id[NLATE];
static void sort_late(const Late *l) {
    int nlate = 0;
    float z = flt(0x3f7fbe77), dz = l->dz; uint32_t keep = l->keep, set = l->set, tail = 0, head = 0, size; int land = 0, nc[2] = {0, 0}; memset(heads, 0, sizeof heads); memset(draw_tiles, 0, sizeof draw_tiles);
    for (uint32_t r = l->from, end = l->end; r < end; r += size) {
        uint32_t vt = W(r), f = W(r + 0xc), was; __builtin_prefetch(PTR(r + (vt == VT_TRI ? 0x100u : vt == VT_QUAD ? 0x140u : 0x80u)));
        if (vt == VT_TILE) {
            f = ((f & ~7u) & keep) | set; uint32_t i = W(r + 0x18) * 2 + (f >> 3 & 1); land = 1; W(r + 0x14) = bits(z); z -= dz; draw_tf[i & 1] = f; W(r + 4) = draw_tiles[i]; draw_tiles[i] = r; size = 0x20; continue;
        }
        if (vt <= VT_FACE) { size = 0x20; land = 1; }
        else if (vt == VT_TRI) { size = 0x80; if (W(r + 4) != KNOWN && (W(r + 0x74) | W(r + 0x54) | W(r + 0x34))) f |= 8; }
        else if (vt == VT_QUAD) size = 0xa0;
        else if (vt == VT_ATLASTRI) {
            uint32_t n = W(DA(a50320) + W(r + 0x80) * 4 + 0x2014); size = 0x84; W(r + 0x18) = n ? W(W(n) + 0xc) : 0;
            if (n) { float w = F(n + 12), hh = F(n + 16), x = F(n + 4), y = F(n + 8); for (uint32_t v = r + 0x38; v < r + 0x98; v += 0x20) { W(v) = bits(F(v) * w + x); W(v + 4) = bits(F(v + 4) * hh + y); } }
        } else if (vt == VT_SPRITE) { size = 0x5a; if (W(r + 4) != KNOWN && !size_sprite(r)) { if (W(W(W(r + 0x2c) + 4) + H(r + 0x30) * 36 + 0x14)) late_odd++; z -= dz; continue; } f = W(r + 0xc); }
        else { late_odd++; break; }
        uint32_t tex = W(r + 0x18); was = f; f = (((f & ~7u) | (f & 0x40 ? l->m1 == 1 ? 5 : 1 : f & 2 ? l->c2 : f & 1 ? l->c1 : 0)) & keep) | set; W(r + 0xc) = was; W(r + 0x10) = f; W(r + 0x14) = bits(z); z -= dz;
#if defined(BENCH) || defined(SORTLOG)
        if (tex && !d3d_fresh(tex)) late_odd++;
#endif
        if (!(f & 3)) {
            uint32_t id = tex ? W(tex + 0x4c) : 0, h; if (id >= 3080 || (!(h = late_of[id]) && nlate == NLATE)) { W(r + 4) = heads[f & 1023]; heads[f & 1023] = r; }
            else { if (!h) late_id[nlate++] = id; W(r + 4) = h; late_of[id] = r; }
        }
        else if (land && whole(vt, r, was, f) && tex && W(tex + 0x4c) < 3080 && nc[0] < NCUT && nc[1] < NCUT) {
            uint32_t id = W(tex + 0x4c), h = cut_of[id]; if (!h) { int s = vt == VT_SPRITE; cut_id[s][nc[s]++] = id; } W(r + 4) = h; cut_of[id] = r;
        } else { if (tail) W(tail + 8) = r; else head = r; tail = r; W(r + 8) = 0; }
    }
    for (int i = 0; i < nlate; i++) { uint32_t r = late_of[late_id[i]], n; late_of[late_id[i]] = 0; for (; r; r = n) { uint32_t *h = &heads[W(r + 0x10) & 1023]; n = W(r + 4); W(r + 4) = *h; *h = r; } }      // by texture, then by flags
    clear_head = head; for (int s = 0; s < 2; s++) { draw_ncut[s] = nc[s]; for (int i = 0; i < nc[s]; i++) { uint32_t *h = &cut_of[cut_id[s][i]]; draw_cut[s][i] = *h; *h = 0; } }
}
// The records of a list lie all over the memory, and the old 3DS has 16 KB of cache and nothing behind it: while one is made, the next one's own memory
// is on its way (the ground's: 70 bytes elsewhere), and the start of the one after that
static inline void draw_ahead(uint32_t n, uint32_t link) {
    if (!n) return;
    if (W(n) <= VT_TILE) { uint32_t p = W(n + 0x1c); __builtin_prefetch(PTR(p + 4)); __builtin_prefetch(PTR(p + 36)); __builtin_prefetch(PTR(p + 68)); } else { __builtin_prefetch(PTR(n + 0x40)); __builtin_prefetch(PTR(n + 0x60)); }
    n = W(n + link); if (n) __builtin_prefetch(PTR(n));
}
static void draw_list(void *a) {
    uint32_t t = (uint32_t)(uintptr_t)a, tex; CPU *R = flush_cpu; if (draw_late.on) sort_late(&draw_late); gl_draw();
    for (int h = 0; h < 2; h++) for (int s = 0; s < 8; s++) { uint32_t r = draw_tiles[2 * s + h]; if (r) d3d_batch_sheet(draw_tf[h], s); for (uint32_t n; r; r = n) { n = W(r + 4); draw_ahead(n, 4); lean_record(VT_LAND, r, W(r + 0x14)); } }
    for (uint32_t f = 0; f < 1024; f++) {
        uint32_t r = heads[f]; if (!r) continue;
        tex = ~0u;
        for (uint32_t n; r; r = n) { n = W(r + 4); draw_ahead(n, 4); uint32_t x = W(r + 0x18); if (x != tex) { tex = x; d3d_batch(f, x, 0); } record(R, t, r); }
    }
    for (int s = 0; s < 2; s++) for (int i = 0; i < draw_ncut[s]; i++) {
        uint32_t of = ~0u; for (uint32_t r = draw_cut[s][i]; r; r = W(r + 4)) { uint32_t f = W(r + 0x10); if (f != of) { of = f; d3d_batch(f, W(r + 0x18), 2); } record(R, t, r); }
    }
#ifdef ATLASLOG
    { static uint32_t n; if (++n % 120 == 0) { uint32_t op = 0, opr = 0, tr = 0, trr = 0, kinds_[8] = {0}, big = 0, lx = ~0u, lf = ~0u, texs = 0; static uint32_t seen[256];
      for (uint32_t f = 0; f < 1024; f++) { lx = ~0u; uint32_t run = 0; if (heads[f]) fprintf(stderr, "[batches] flags %lx:", (unsigned long)f); uint32_t b0 = op, r0 = opr; for (uint32_t r = heads[f]; r; r = W(r + 4)) { if (W(r + 0x18) != lx) { lx = W(r + 0x18); op++; run = 0; } opr++; run++; } if (heads[f]) fprintf(stderr, " %lu batches, %lu records\n", (unsigned long)(op - b0), (unsigned long)(opr - r0)); }
      lx = ~0u; for (uint32_t r = clear_head; r; r = W(r + 8)) { uint32_t x = W(r + 0x18), f = W(r + 0x10), v = W(r); trr++; if (x != lx || f != lf) { tr++; lx = x; lf = f; kinds_[v == VT_SPRITE ? 0 : v == VT_FACE ? 1 : v == VT_LAND ? 2 : v == VT_TRI ? 3 : v == VT_QUAD ? 4 : v == VT_ATLASQUAD ? 5 : v == VT_ATLASTRI ? 6 : 7]++; uint32_t i = 0; while (i < texs && seen[i] != x) i++; if (i == texs && texs < 256) seen[texs++] = x; } }
      { static uint32_t key[40]; uint32_t cnt[40] = {0}; int nk = 0; for (uint32_t r = clear_head; r; r = W(r + 8)) { uint32_t v = W(r), k = (v & 0xff) << 16 | W(r + 0x10), al = v == VT_SPRITE ? W(r + 0x4e) >> 24 : v <= VT_FACE ? 0x100 : W(r + 0x30) >> 24; k |= (al == 0xff ? 1u : al == 0x100 ? 2u : 0) << 24; int i = 0; while (i < nk && key[i] != k) i++; if (i == nk && nk < 40) key[nk++] = k; if (i < 40) cnt[i]++; }
        for (int i = 0; i < nk; i++) fprintf(stderr, "[batches] clear: kind %02lx flags %lx solid %lu: %lu\n", (unsigned long)(key[i] >> 16 & 255), (unsigned long)(key[i] & 0xffff), (unsigned long)(key[i] >> 24), (unsigned long)cnt[i]); }
      { void d3d_alpha_of(uint32_t, uint32_t *); static uint32_t done_[200]; static int nd; for (uint32_t r = clear_head; r; r = W(r + 8)) { uint32_t x = W(r + 0x18), k = W(r) + (W(r + 0x10) << 20) + x * 7; int i = 0; if (!x) continue; while (i < nd && done_[i] != k) i++; if (i < nd || nd == 200) continue; done_[nd++] = k; uint32_t o[8]; d3d_alpha_of(x, o); fprintf(stderr, "[alpha] kind %02lx flags %lx: %lu wide, mask %lx, none %lu, %lu %lu %lu, all %lu\n", (unsigned long)(W(r) & 255), (unsigned long)W(r + 0x10), (unsigned long)o[5], (unsigned long)o[6], (unsigned long)o[0], (unsigned long)o[1], (unsigned long)o[2], (unsigned long)o[3], (unsigned long)o[4]); } }
      (void)big; fprintf(stderr, "[batches] opaque %lu of %lu records; clear %lu of %lu, %lu textures; begun by sprite %lu face %lu land %lu tri %lu quad %lu atlas quad %lu atlas tri %lu other %lu\n", (unsigned long)op, (unsigned long)opr, (unsigned long)tr, (unsigned long)trr, (unsigned long)texs, (unsigned long)kinds_[0], (unsigned long)kinds_[1], (unsigned long)kinds_[2], (unsigned long)kinds_[3], (unsigned long)kinds_[4], (unsigned long)kinds_[5], (unsigned long)kinds_[6], (unsigned long)kinds_[7]); } }
#endif
    uint32_t of = ~0u; tex = ~0u;
    for (uint32_t r = clear_head, n; r; r = n) {
        n = W(r + 8); draw_ahead(n, 8); uint32_t x = W(r + 0x18), f = W(r + 0x10); if (x != tex || f != of) { tex = x; of = f; d3d_batch(f, x, 1); }
        record(R, t, r);
    }
}
// What a list needs that waits its turn on the second core: the next one is made meanwhile. By the half its records are in, which is not used again before it is drawn
static struct { Late late; CPU *R; float ox, oy; int pool, stereo; uint32_t t; } next_list[2];
static void draw_next(void *a) {
    int k = (int)(uintptr_t)a; draw_late = next_list[k].late; flush_cpu = next_list[k].R; list_ox = next_list[k].ox; list_oy = next_list[k].oy; list_pool = next_list[k].pool; draw_stereo = next_list[k].stereo; draw_half = k;
    d3d_list_use(k); draw_list((void *)(uintptr_t)next_list[k].t);
}
void list_flush(CPU *R, void (*orig)(CPU *)) { PROFILE(0xa6) STAGE(ST_HAND);          // (percent of the list)
    uint32_t t = R->ecx, n = W(t + 0x24805a);
    if (lands ? 0 : ARG(0) != 100 || W(t + 0x248042) || W(t + 0x248062)) { gpu_sync(); orig(R); return; }
    if (n && late.on && !others && !gl_n) {
        next_list[half].late = late; next_list[half].R = R; next_list[half].ox = F(DA(a68f64)); next_list[half].oy = F(DA(a68f60)); next_list[half].pool = pool; next_list[half].stereo = list_stereo; next_list[half].t = t; __sync_synchronize();
        if (gpu_post_next(draw_next, (void *)(uintptr_t)half)) {
            late.on = 0; ncut[0] = ncut[1] = 0; d3d_list_keep(half); gpu_arena(half, 1); if (lean_now) gpu_arena(2 + pool, 1);
            W(t + 0x248062) = n; W(DA(59df84)) = 0; W(DA(9858f4)) = 1; W(DA(59df8c)) = 0; W(DA(59df90)) = 0; R->eax = 0; RET(1); return;
        }
    }
    if (n) {
        stage(ST_WAIT); gpu_picture_done(); if (others) gpu_sync(); stage(ST_HAND);
        draw_late = late; late.on = 0; if (!draw_late.on) for (uint32_t f = 0; f < 1024; f++) heads[f] = W(t + 0x24402e + f * 4);
        clear_head = W(t + 0x248036); for (int s = 0; s < 2; s++) { draw_ncut[s] = ncut[s]; memcpy(draw_cut[s], cut_head[s], (size_t)ncut[s] * 4); ncut[s] = 0; } flush_cpu = R; list_ox = F(DA(a68f64)); list_oy = F(DA(a68f60)); list_pool = pool; draw_stereo = list_stereo; draw_half = half; memcpy(draw_tiles, tile_head, sizeof tile_head); memcpy(draw_tf, tile_f, sizeof tile_f); gl_post(); d3d_list_begin();
        W(t + 0x248062) = n; W(DA(59df84)) = 0; W(DA(9858f4)) = 1; W(DA(59df8c)) = 0; W(DA(59df90)) = 0;
        if (others || !gpu_post_list(draw_list, (void *)(uintptr_t)t)) draw_list((void *)(uintptr_t)t); else { gpu_arena(half, 1); if (lean_now) gpu_arena(2 + pool, 1); }
    }
    R->eax = 0; RET(1);
}

// ---------------- the landscape ----------------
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
static uint32_t small_seen, small_bad, small_of[2]; static void small_check(CPU *R, void (*orig)(CPU *), void (*mine)(CPU *, void (*)(CPU *)));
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
// 49c890(place, n, quarter turn): the place n steps along a square spiral around one. The game walked the ring to it step by step, up to
// 8 k of them; people looking for something to do ask for hundreds of places in a turn
void spiral_at(CPU *R, void (*orig)(CPU *)) { PROFILE(0xb9)
    if (checking > 0 && orig) { small_check(R, orig, spiral_at); return; }
    uint32_t n = ARG(1), how = ARG(2), hi = how; if (n >= 1u << 20) { if (orig) orig(R); return; }
    int k = (int)((__builtin_sqrtf((float)(n + 1)) - 1) * 0.5f) + 1; while (k > 1 && 4 * (uint32_t)k * (uint32_t)(k - 1) > n) k--; while (4 * (uint32_t)k * (uint32_t)(k + 1) <= n) k++;
    int m = (int)n - 4 * k * (k - 1), s = 2 * k, x = -k, y = k;
    if (m <= s) x += m; else if (m <= 2 * s) { x += s; y -= m - s; } else if (m <= 3 * s) { x += 3 * s - m; y -= s; } else y -= 4 * s - m;
    if (how == 1) { int t = x; x = y; y = -t; hi = (uint32_t)t; } else if (how == 2) { x = -x; y = -y; } else if (how == 3) { int t = x; x = -y; y = t; hi = (uint32_t)t; }
    uint32_t at = ARG(0); R->eax = (hi & 0xffff0000u) | ((at + 2 * (uint32_t)x) & 0xff) | ((at + ((uint32_t)y << 9)) & 0xff00); R->esp += 4;
}
// 44e940(x, y): how high the ground is there, between the corners of its tile
void ground_at(CPU *R, void (*orig)(CPU *)) { PROFILE(0xba)
    if (checking > 0 && orig) { small_check(R, orig, ground_at); return; }
    uint32_t x = ARG(0) & 0xffff, y = ARG(1) & 0xffff, w = x >> 8 | (y & 0xff00), t = tile_of(w), e = tile_of(((w + 2) & 0xff) | (w & 0xff00)), u = (w & 0xff) | ((w + 0x200) & 0xff00), v = tile_of(((u + 2) & 0xff) | (u & 0xff00)); u = tile_of(u);
    int dx = (int)(x & 0x1fe) >> 1, dy = (int)(y & 0x1fe) >> 1, h = SH(t + 4), hx = SH(e + 4), hy = SH(u + 4), hd = SH(v + 4), r; uint32_t up = (uint32_t)h & 0xffff0000u;
    if (!(B(t) & 1)) {
        if (dy < dx) r = (((hd - hx) * dy) >> 8) + (((hx - h) * dx) >> 8) + h;
        else r = (((hd - hy) * dx) >> 8) + (((hy - h) * dy) >> 8) + h;
    } else if (dx + dy < 256) r = (((hx - h) * dx) >> 8) + (((hy - h) * dy) >> 8) + h;
    else { if (hd != hy || hx != hd) up = 0; r = (((hx - hd) * (256 - dy)) >> 8) + (((hy - hd) * (256 - dx)) >> 8) + hd; }
    R->eax = up | ((uint32_t)r & 0xffff); R->esp += 4;
}
static void small_check(CPU *R, void (*orig)(CPU *), void (*mine)(CPU *, void (*)(CPU *))) {
    CPU c = *R; uint32_t a = ARG(0), b = ARG(1); mine(&c, NULL); orig(R); small_seen++; small_of[0] += mine == spiral_at; small_of[1] += mine == ground_at;
    if ((c.eax != R->eax || c.esp != R->esp || c.ebx != R->ebx || ((mine == angle_of || mine == whole_root) && (c.ecx != R->ecx || c.edx != R->edx))) && small_bad++ < 10) fprintf(stderr, "[check] small %s(%lx, %lx): %lx, not %lx\n", mine == angle_of ? "angle" : mine == whole_root ? "root" : mine == spiral_at ? "spiral" : "ground", (unsigned long)a, (unsigned long)b, (unsigned long)c.eax, (unsigned long)R->eax);
    if (small_seen % 20000 == 0) fprintf(stderr, "[check] small %lu tried (spiral %lu, ground %lu), %lu not alike\n", (unsigned long)small_seen, (unsigned long)small_of[0], (unsigned long)small_of[1], (unsigned long)small_bad);
}
static uint32_t seen_hdr;      // whose points are in seen[] below
void vertex_transform(CPU *R, void (*orig)(CPU *)) { PROFILE(0xb1) seen_hdr = 0; Cam c; camera(&c); transform(&c, ARG(0)); RET(0); }

extern uint32_t land_count[4];
#ifdef FINE
#define FSTAGE(k) STAGE(k);
#else
#define FSTAGE(k)
#endif
static void gl_transform(uint32_t v);
static inline void land_point(const Cam *c, uint32_t v, uint32_t x, uint32_t y, uint32_t w, uint32_t col, uint32_t sea, uint32_t a, int *top) {
    uint32_t tile = tile_of(w | col), k = DA(5aa328) + (B(tile + 12) & 15u) * 14, f = B(k), look = 0;
    W(v) = x; W(v + 8) = y;
    if ((f & 1) || ((f & 0x3c) && (B(k + 13) & 0x80))) { int high = SH(tile + 4); if (high > *top) *top = high; W(v + 4) = (uint32_t)high; W(v + 20) = (H(tile + 8) >> 10) + 0x20u; }
    else {
        uint32_t pos = ((w & 0xfe00) | (col & 0xfe)) * 8; int h = B(sea + ((pos - a + 0x4c) & 0xffff)) + B(sea + ((pos + a) & 0xffff)), l = (h >> 4) + 16;
        W(v + 4) = (uint32_t)(h >> 3); W(v + 20) = (uint32_t)(l > 32 ? 32 : l); look = 0x80;
    }
    uint32_t t0 = W(tile); if ((t0 & 0x200) && !(t0 & 0x100000)) look |= 0x40;
    W(v + 24) = look; if (gl_on) gl_transform(v); else transform(c, v);
}
static void gl_cut(float A, float B_, int *lo, int *hi) {      // A * i + B >= 0
    if (fabsf(A) < 1e-6f) { if (B_ < 0) *hi = -1; return; }
    float t = -B_ / A; if (A > 0) { int i = t < -1e6f ? -1000000 : t > 1e6f ? 1000000 : (int)floorf(t); if (i > *lo) *lo = i; } else { int i = t < -1e6f ? -1000000 : t > 1e6f ? 1000000 : (int)ceilf(t); if (i < *hi) *hi = i; }
}
// The game makes the points of the whole round country about the camera, 1500, of which the picture shows a third. Which part of a row can
// be seen at all follows from its two ends: left, right and behind the camera, with two tiles to spare and room for a hill of 3000.
typedef struct { int32_t w, h; } Edge;                  // the picture's right and bottom, as the bits of floats: those compare like integers
static inline Edge edges(void) { return (Edge){(int32_t)bits((float)(SH(DA(87ca90)) + (g_stereo ? EYE_ROOM : 0))), (int32_t)bits((float)SH(DA(87ca92)))}; }
static inline uint32_t outside(Edge e, uint32_t v) {
    int32_t x = I(v + 12), y = I(v + 16);
    return ((uint32_t)x > (g_stereo ? 0xc1200000u : 0x80000000u) ? 2u : x >= e.w ? 4u : 0u) | (y >= e.h ? 16u : 0u);
}
static struct { uint32_t row; int lo, hi; } span[2]; uint32_t span_wrong;
// How high a hill can be is remembered for each row of the world; every 16th picture a row is taken as if it could hold the highest one,
// so what has grown out of sight is known soon. Rows below the picture fall away altogether.
static int16_t row_top[128];
static void rows_clear(void) { memset(row_top, 0, sizeof row_top); row_new = 32; }
static void row_span(const Cam *c, uint32_t row, uint32_t x_, uint32_t y_, int n, int *lo, int *hi) {
    const float u = 1.0f / 16384; const int32_t *m = c->m; float q = (float)(1u << ((c->one + 16) & 31)) * (1 / 65536.0f) * (float)c->s, x = (float)(int32_t)x_, y = (float)(int32_t)y_;
    float m0 = (float)m[0] * u, m2 = (float)m[2] * u, m6 = (float)m[6] * u, m7 = (float)m[7] * u, m8 = (float)m[8] * u, kx = c->fx * q / (float)(1u << ((16 - c->sx) & 31)), more = g_stereo ? 3 * EYE_ROOM : 4;
    int most = row_top[row]; for (int i = -2; i <= 2; i++) { int k = row_top[(row + (uint32_t)i) & 127]; if (k > most) most = k; } float T = row_new || !((row_now + row) & 15) ? 3000 : (float)most + 100;
    float m3 = (float)m[3] * u, m4 = (float)m[4] * u, m5 = (float)m[5] * u, ky = c->fy * q / (float)(1u << ((16 - c->sy) & 31)), low = (float)SH(DA(87ca92)) - (float)c->cy + 4;
    float right = (float)SH(DA(87ca90)) - (float)c->cx + more, left = (float)c->cx + more, D = m6 * x + m8 * y + (float)c->near_, X = m0 * x + m2 * y, eD = 300 * (fabsf(m6) + fabsf(m8)) + (m7 > 0 ? m7 * T : m7 * -200), eX = 300 * (fabsf(m0) + fabsf(m2));
    *lo = 0; *hi = n - 1; gl_cut(m6 * 256, D + eD, lo, hi);
    gl_cut((right * m6 - kx * m0) * 256, right * (D + eD) - kx * (X - eX), lo, hi); gl_cut((left * m6 + kx * m0) * 256, left * (D + eD) + kx * (X + eX), lo, hi);
    gl_cut((low * m6 + ky * m3) * 256, low * (D + eD) + ky * (m3 * x + m5 * y + 300 * (fabsf(m3) + fabsf(m5)) + (m4 > 0 ? m4 * T : m4 * -200)), lo, hi);
    if (*hi >= n) *hi = n - 1; if (*lo < 0) *lo = 0;
}
static int split_note_row(void), split_note_tiles(void);
void land_row(CPU *R, void (*orig)(CPU *)) { PROFILE(0xa1) FSTAGE(ST_ROWS)            // the vertices of one row
    if (split_note_row()) { RET(0); return; }
    uint32_t p = W(DA(761088)); int s0 = SH(p), e0 = SH(p + 2), s1 = SH(p + 4), e1 = SH(p + 6), s, e;
    if (s0 && s1) { s = s0 < s1 ? s0 : s1; e = e0 > e1 ? e0 : e1; } else if (s0) { s = s0; e = e0; } else { s = s1; e = e1; }
    W(DA(87ca54)) = (uint32_t)(e - s);
    if (e != s) {
        uint32_t v = W(DA(75d4fc)) + (uint32_t)s * 32, col = (uint8_t)((uint32_t)s * 2 + B(DA(87ca88))), x = ((uint32_t)s << 8) + W(DA(87ca80)), y = W(DA(87ca7c));
        int n = e - s + 1, wraps = (int)col + n * 2 >= 256;
        B(DA(87ca8a)) = (uint8_t)col; uint32_t w = H(DA(87ca8a)) & 0xff00u, sea = W(DA(5d45bc)), a = W(DA(89d188)) & 0xff; a *= 257;
        if (gl_on) { W(DA(87ca54)) = 0; if (wraps) B(DA(87ca8a)) = (uint8_t)(col + 2 * (uint32_t)n); W(DA(87ca78)) = x + 256u * (uint32_t)n; RET(0); return; }      // the few that are wanted: land_tris
        Cam c; camera(&c); 
        int lo = 0, hi = n - 1; if (!(B(DA(895da8)) & 12)) row_span(&c, w >> 9, x, y, n, &lo, &hi);
        if (checking > 0 && row_now == 150) { int f = -1, l = -1; int t_ = 0; for (int i = 0; i < n; i++) { land_point(&c, v + (uint32_t)i * 32, x + (uint32_t)i * 256, y, w, (col + 2 * (uint32_t)i) & 255, sea, a, &t_); if (!outside(edges(), v + (uint32_t)i * 32)) { if (f < 0) f = i; l = i; } } fprintf(stderr, "[row] %lu of %d: %d..%d, really %d..%d, top %d\n", (unsigned long)(w >> 9), n, lo, hi, f, l, row_top[w >> 9]); }
        span[1] = span[0]; span[0].row = W(DA(75d4fc)); span[0].lo = s + lo; span[0].hi = s + hi;
        if (checking > 0) lo = 0, hi = n - 1;
        if (hi >= lo) { uint32_t v_ = v + (uint32_t)lo * 32, x_ = x + (uint32_t)lo * 256, c_ = (col + 2 * (uint32_t)lo) & 255; int top = 0; for (int i = lo; i <= hi; i++, v_ += 32, x_ += 256, c_ = (c_ + 2) & 255) { land_point(&c, v_, x_, y, w, c_, sea, a, &top); } if (top > row_top[w >> 9]) row_top[w >> 9] = (int16_t)top; }
        land_count[0] += hi >= lo ? (uint32_t)(hi - lo + 1) : 0; x += 256 * (uint32_t)n; col = (col + 2 * (uint32_t)n) & 255;
        if (n > 0) { W(DA(87ca54)) = 0; if (wraps) B(DA(87ca8a)) = (uint8_t)col; } else W(DA(87ca54)) = (uint32_t)n;
        W(DA(87ca78)) = x;
    }
    RET(0);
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
static inline uint32_t make_tri(Pool *p, uint32_t a, uint32_t b, uint32_t c, uint32_t how, uint32_t *list) {     // a record of 70 bytes in the list of its distance
    uint32_t r = p->next; if (p->end <= r) return 0;
    p->next = r + 0x46;
    int32_t za = I(a + 8), zb = I(b + 8), zc = I(c + 8), k = (int32_t)(uint32_t)(((uint32_t)za + (uint32_t)zb + (uint32_t)zc + 0x15000u) * 85u) >> 8;
    if ((W(a + 24) | W(b + 24) | W(c + 24)) & 0x40) k += 0x100;
    k = k < 0x40 ? 0 : k >> 4; if (k > 0xe00) k = 0xe00;
    if (p->far_ < (uint32_t)k) p->far_ = (uint32_t)k; if (p->near_ > (uint32_t)k) p->near_ = (uint32_t)k;
    *list = (uint32_t)k; H(r) = 0; W(r + 0xe) = 0; B(r + 0x45) = (uint8_t)how;
    W(r + 6) = W(a + 12); W(r + 10) = W(a + 16); W(r + 0x16) = shade(p, a, za);
    W(r + 0x1a) = W(b + 12); W(r + 0x1e) = W(b + 16); W(r + 0x2a) = shade(p, b, zb);
    W(r + 0x2e) = W(c + 12); W(r + 0x32) = W(c + 16); W(r + 0x3e) = shade(p, c, zc);
    if (g_stereo && lean_now) { uint16_t *q = deep_of(r, pool); if (q) q[0] = deep16(za), q[1] = deep16(zb), q[2] = deep16(zc); }
    return r;
}
static uint32_t split_old[2048]; static int split_no, split_check;      // splitcheck.txt: the records made the old way, in order
static uint32_t add_tri(Pool *p, uint32_t a, uint32_t b, uint32_t c, uint32_t how) { PROFILE(0xd1)
    uint32_t k = 0, r = make_tri(p, a, b, c, how, &k); if (!r) return 0;
    uint32_t h = DA(75d50c) + k * 4; W(r + 2) = W(h); W(h) = r; if (split_check > 0 && split_no < 2048) split_old[split_no++] = r; return r;
}
void land_tri(CPU *R, void (*orig)(CPU *)) { PROFILE(0xad) Pool p; pool_get(&p); R->eax = add_tri(&p, ARG(0), ARG(1), ARG(2), ARG(3)); pool_put(&p); RET(0); }

static inline void note(uint32_t rec, uint32_t kind, uint32_t v, uint32_t col, uint32_t row, uint32_t corner) { PROFILE(0xd2)   // which tile the triangle is of
    uint32_t i = W(DA(87ca20)), q = DA(76108c) + i * 8; W(DA(87ca20)) = i + 1; H(rec + 0x42) = (uint16_t)i; B(rec + 0x44) = (uint8_t)kind;
    B(q) = (uint8_t)col; B(q + 1) = (uint8_t)row; H(q + 2) = (uint16_t)(int32_t)F(v + 12); H(q + 4) = (uint16_t)(int32_t)F(v + 16); B(q + 6) = (uint8_t)corner;
}
// What land_record finds out for every triangle, here for a tile. 0: the game's own code must do it
#define LOOK_LATER 1u      // for the second core: a texture has to be put into a sheet first, which the first core does
static inline uint32_t tile_look_(uint32_t tile, uint32_t row, uint32_t col, uint32_t *tex, int side) {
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
    if (side && !node && !own && checking <= 0 && !d3d_cell_known(*tex)) return LOOK_LATER;
    if (!node && !own && checking <= 0 && (sh = d3d_cell(*tex, uv)) >= 0) { *tex = (uint32_t)sh; x = uv[0]; y = uv[1]; w = uv[2]; h = uv[3]; }
    if (!W(W(DA(afc2f4)) + 0x6d4)) { int in = W(DA(5d54c8)) != 0; float k = 1.0f / (float)step; ua = F(in ? DA(5dd324) : DA(5dd328)) * k; ub = F(in ? DA(5dd32c) : DA(5dd330)) * k + 1; }
    l->ua = ua * w + x; l->ub = ub * w + x; l->va = ua * h + y; l->vb = ub * h + y; nlook++;
    return (uint32_t)(uintptr_t)l | (node ? 0 : L_HOT) | (sh >= 0 ? L_SHEET : 0) | (SH(tile + 4) > 0x200 ? L_HIGH : 0);
}
static uint32_t tile_look(uint32_t tile, uint32_t row, uint32_t col, uint32_t *tex) { PROFILE(0xd0) return tile_look_(tile, row, col, tex, 0); }
static inline int hot(uint32_t r) { return I(r + 0x16) > 32 || I(r + 0x2a) > 32 || I(r + 0x3e) > 32; }
// ---------------- the landscape made by the GPU ----------------
// The corners of all 16384 tiles lie in memory the GPU reads (1 MB), four to a tile as each tile has a picture of its own. The game writes heights and
// lights from many places, so what a corner is made of is held against what it was (gl_seen) whenever it comes past; the four tiles around one that
// changed are made anew. Water and shores move all the time: theirs are made for every picture, in gl_live. What this cannot do (the tile under
// the cursor, marks of buildings, a tile without a picture yet) goes the old way, tile by tile.
#define GL_MOST 1280
#ifdef GLDBG
static int gl_t4; 
#define DBG(k) (gl_t4 == (k))
#else
#define DBG(k) 0
#endif
#ifdef GLHAZ      // counts writes to corners that a picture under way may use: has to stay 0
static uint32_t haz_[3];
#endif
#ifdef GLDBG
static uint32_t glc[4];
#define GLC(n) glc[n]++
#else
#define GLC(n)
#endif
#ifdef GLHAZ
#define GLHAZ_(i) haz_[1]++; if (gl_t[i].made && haz_was < 3) haz_[0]++;
#else
#define GLHAZ_(i)
#endif
#define SHEETS_MOST 5      // gpu3ds.c
#define GL_LISTS 24      // still or live * 12 + picture (5 sheets, water) * 2 + shine
static LandVertex *gl_still, *gl_live; static uint16_t *gl_ix; typedef struct { uint32_t seen; uint16_t cell, tex, shown, still; uint8_t made, most; int16_t sum, range, slope; uint8_t formed, live; } GlTile; static GlTile *gl_t; static uint16_t gl_now; static int16_t gl_top[128];      // all that is asked of a tile lies together; the highest corner of each row so far
static struct GlFrame { LandView view; int n; uint32_t water, flags; uint16_t what[GL_MOST], of[GL_MOST]; } gl_frame[2], *gl; static int gl_side, gl_lives, gl_k0, gl_k1, gl_ab;
static struct { float m0, m2, m3, m4, m5, m6, m7, m8, kx, ky, near_, right, left, low, tx, ty, bend, eX, eY, eD; } gc; static Cam gl_cam; static uint32_t gl_sea, gl_a, gl_x0; uint32_t gl_built, gl_old, gl_lost, gl_seen_n;
static uint16_t gl_livei[GL_MOST], gl_livec[GL_MOST], gl_use[GL_MOST], gl_next[GL_MOST], gl_head[33]; static int gl_nuse; static struct GlFrame *gl_out;
static void gl_ahead(void);
static void gl_begin(void) {      // from pool_reset, at the start of the landscape
#ifndef GPULAND      // only in the GPU trials (mkgpu.sh): on an ordinary 3DS it was no faster than the old way (2026-12-27)
    return;
#endif
    static int state = -1; if (state < 0) {
        state = 0; if (access("/3ds/populous/cpuland.txt", F_OK) != 0 && segs_ready()) {
            uint32_t a = 65536 * sizeof(LandVertex), b = 2 * 4 * GL_MOST * sizeof(LandVertex), c = 2 * 6 * GL_MOST * 2; uint8_t *m = gpu_land_mem(a + b + c);
            gl_t = memalign(32, 16384 * sizeof *gl_t); if (!gl_t) m = NULL; else memset(gl_t, 0, 16384 * sizeof *gl_t);
            if (m) { gl_still = (LandVertex *)(void *)m; gl_live = (LandVertex *)(void *)(m + a); gl_ix = (uint16_t *)(void *)(m + a + b); state = 1; }
            fprintf(stderr, "[land] by the GPU: %s\n", m ? "yes" : "no memory");
        }
        gl_ab = access("/3ds/populous/landab.txt", F_OK) == 0;
    }
    if (!state || g_stereo || (B(DA(895da8)) & 12) || (gl_ab && (osGetTime() / 4000 & 1))) return;
#ifdef GLDBG
    gl_t4 = (int)(osGetTime() / 3000 % 6);
#endif
    gl_on = 1; gl_now++; gl_side = pool; gl = &gl_frame[gl_side]; gl->n = 0; gl_lives = 0; gl_nuse = 0; memset(gl_head, 0xff, sizeof gl_head); gl_k0 = 0x7fffffff; gl_k1 = 0;
    Cam *c = &gl_cam; camera(c); const float u = 1.0f / 16384; const int32_t *m = c->m;
    float q = (float)(1u << ((c->one + 16) & 31)) * (1 / 65536.0f) * (float)c->s, w = (float)SH(DA(87ca90)), h = (float)SH(DA(87ca92));
    gc.m0 = (float)m[0] * u; gc.m2 = (float)m[2] * u; gc.m3 = (float)m[3] * u; gc.m4 = (float)m[4] * u; gc.m5 = (float)m[5] * u; gc.m6 = (float)m[6] * u; gc.m7 = (float)m[7] * u; gc.m8 = (float)m[8] * u;
    gc.kx = c->fx * q / (float)(1u << ((16 - c->sx) & 31)); gc.ky = c->fy * q / (float)(1u << ((16 - c->sy) & 31)); gc.near_ = (float)c->near_;
    gc.right = w - (float)c->cx; gc.left = (float)c->cx; gc.low = h - (float)c->cy; gc.tx = (float)(SH(DA(87caa0)) - c->cx); gc.ty = (float)(c->cy - SH(DA(87caa2)));
    gc.bend = (float)c->bend * (4 / 4294967296.0f); gc.eX = 132 * (fabsf(gc.m0) + fabsf(gc.m2)); gc.eY = 132 * (fabsf(gc.m3) + fabsf(gc.m5)); gc.eD = 132 * (fabsf(gc.m6) + fabsf(gc.m8));
    for (uint32_t i = 0; i < 16; i++) { uint32_t k_ = DA(5aa328) + i * 14, f = B(k_), sea = !((f & 1) || ((f & 0x3c) && (B(k_ + 13) & 0x80))); gl_class[i] = sea << 24 | (f & 2) << 24 | 1u << 31; }
    gl_sea = W(DA(5d45bc)); gl_a = (W(DA(89d188)) & 0xff) * 257; gl_x0 = 1; gl_ahead();
}
static void gl_transform(uint32_t v) {      // transform() without its rounding to whole numbers: or there are holes between a tile made here and one made by the GPU
    float x = (float)I(v), h = (float)I(v + 4), y = (float)I(v + 8), X = gc.m0 * x + gc.m2 * y, Y = gc.m3 * x + gc.m4 * h + gc.m5 * y, Z = gc.m6 * x + gc.m7 * h + gc.m8 * y, d = Z + gc.near_;
    Y -= (X * X + Z * Z) * gc.bend; W(v) = (uint32_t)(int32_t)X; W(v + 4) = (uint32_t)(int32_t)Y; W(v + 8) = (uint32_t)(int32_t)Z;
    if (d > 0) { W(v + 12) = bits((float)gl_cam.cx + gc.kx * X / d); W(v + 16) = bits((float)gl_cam.cy - gc.ky * Y / d); }
    else { const Cam *c = &gl_cam; W(v + 12) = bits(c->fx * (float)-(c->cx << ((c->sx + 0x64) & 31)) + (float)c->cx); W(v + 16) = bits((float)c->cy + c->fy * (float)(c->cy << ((c->sy + 0x64) & 31))); }
}
static void gl_wider(uint32_t *p) {      // and by a third of a pixel larger
    float x = 0, y = 0; for (int i = 0; i < 4; i++) x += F(p[i] + 12) * .25f, y += F(p[i] + 16) * .25f;
    for (int i = 0; i < 4; i++) { float dx = F(p[i] + 12) - x, dy = F(p[i] + 16) - y, l = fabsf(dx) + fabsf(dy); if (l < 1 || l > 5000) continue; l = 1 + .5f / l; W(p[i] + 12) = bits(x + dx * l); W(p[i] + 16) = bits(y + dy * l); }
}
static inline uint32_t gl_key(uint32_t tile) {      // all that a corner and its tile are made of
    uint32_t t0 = W(tile);
    return H(tile + 4) | (uint32_t)(H(tile + 8) >> 10) << 16 | (t0 & 1) << 22 | (uint32_t)((t0 & 0x200) && !(t0 & 0x100000)) << 23 | gl_class[B(tile + 12) & 15];
}
#define GL_SEA (1u << 24)
#define GL_WATER (2u << 24)
typedef struct { int h, l; } Corner;
static inline Corner gl_corner(uint32_t i) {
    uint32_t k = gl_t[i].seen; if (!(k & GL_SEA)) return (Corner){(int16_t)k, (int)(k >> 16 & 63) + 32};
    uint32_t pos = ((i >> 7) << 9 | (i & 127) << 1) * 8; int h = B(gl_sea + ((pos - gl_a + 0x4c) & 0xffff)) + B(gl_sea + ((pos + gl_a) & 0xffff)), l = (h >> 4) + 16; return (Corner){h >> 3, l > 32 ? 32 : l};
}
static inline uint32_t gl_right(uint32_t i) { return (i & 0x3f80) | ((i + 1) & 127); }
static inline uint32_t gl_down(uint32_t i) { return (i + 128) & 16383; }
static int gl_make(LandVertex *o, uint32_t i, const float *uv, int part) {      // 0: the whole tile, 1 and 2: one of its triangles, for the steep ones, as each has a distance of its own; the most light of its corners
    uint32_t e = gl_right(i), s = gl_down(i), se = gl_down(e), k = gl_t[i].seen; Corner c[4] = {gl_corner(i), gl_corner(e), gl_corner(s), gl_corner(se)};
    static const uint8_t way[2][4] = {{0, 2, 3, 1}, {1, 0, 2, 3}}; const uint8_t *w = way[k >> 22 & 1]; uint8_t q[4] = {w[0], w[1], w[2], w[3]}; int far_, mid, cx = 3, cy = 3, most = 0;      // cx, cy: the middle, in sixths of a tile
    if (!part) { far_ = ((k | gl_t[e].seen | gl_t[s].seen | gl_t[se].seen) >> 23) & 1; mid = (c[0].h + c[1].h + c[2].h + c[3].h) >> 2; }
    else {
        const uint32_t f[4] = {k, gl_t[e].seen, gl_t[s].seen, gl_t[se].seen}; if (part == 2) { q[0] = w[2]; q[1] = w[3]; q[2] = w[0]; } q[3] = q[2];
        far_ = ((f[q[0]] | f[q[1]] | f[q[2]]) >> 23) & 1; mid = (c[q[0]].h + c[q[1]].h + c[q[2]].h) / 3; cx = 2 * ((q[0] & 1) + (q[1] & 1) + (q[2] & 1)); cy = 2 * ((q[0] >> 1) + (q[1] >> 1) + (q[2] >> 1));
    }
    int16_t u[2] = {(int16_t)(uv[0] * 16384 + .5f), (int16_t)(uv[2] * 16384 + .5f)}, v[2] = {(int16_t)(uv[1] * 16384 + .5f), (int16_t)(uv[3] * 16384 + .5f)};
    for (int n = 0; n < 4; n++, o++) {
        int a = q[n], r = a & 1, d = a >> 1; if (c[a].l > most) most = c[a].l;
        o->x = (int16_t)((int)(i & 127) + r); o->y = (int16_t)((int)(i >> 7) + d); o->h = (int16_t)c[a].h; o->middle = (int16_t)mid; o->light = (uint8_t)c[a].l; o->right = (uint8_t)(6 * r - cx + 8); o->down = (uint8_t)(6 * d - cy + 8); o->far_ = (uint8_t)far_; o->u = u[r]; o->v = v[d];
    }
    gl_built++; gl_t[i].most = (uint8_t)most; return most;
}
static inline void gl_look(uint32_t i, uint32_t tile) {      // has this corner changed?
    uint32_t k = gl_key(tile); if (k == gl_t[i].seen) return;
    gl_seen_n++; gl_t[i].seen = k; if (!(k & GL_SEA) && (int16_t)k > gl_top[i >> 7]) gl_top[i >> 7] = (int16_t)k; uint32_t w = (i & 0x3f80) | ((i - 1) & 127), n = (i - 128) & 16383, nw = (w - 128) & 16383, t[4] = {i, w, n, nw};
    for (int q = 0; q < 4; q++) { gl_t[t[q]].formed = 0; if (gl_t[t[q]].made) gl_t[t[q]].made = 2; }      // those already in this picture's list are made at its end
}
static int gl_new = 50;
static void gl_ahead(void) {      // the whole map, three rows to a picture: how high a row is has to be known before it comes into the picture
    static uint32_t row; for (int n = 0; n < 3; n++, row = (row + 1) & 127) { uint32_t k = gl_seen_n; for (uint32_t x = 0; x < 128; x++) gl_look(row << 7 | x, tile_of(row << 9 | x << 1)); if (gl_seen_n - k > 64) gl_new = 50; }      // another map: nothing is known
    if (gl_new) gl_new--;
}
static float gl_uv[SHEETS_MOST * 225][2]; static float gl_size, gl_ua, gl_ub;
static int gl_picture(uint32_t i, uint32_t *cell) {      // the place of its texture: -1 none
    uint32_t how = B(DA(895da7)), step = how & 0x80 ? 32 : 16; if (how & 0x40) return -1;
    int s = SH(W(DA(9bcfc8)) + i * 2); if (s < 0 || !(B(W(DA(9bcfd8)) + (uint32_t)(s * 8) + 2) & 4)) return -1;
    GlTile *g = &gl_t[i]; if (g->made == 1 && g->tex == s && (uint16_t)(gl_now - g->shown) == 1 && ((gl_now + i) & 3)) { g->shown = gl_now; *cell = g->cell; return (g->cell - 1) / 225; }
    g->shown = gl_now; g->tex = (uint16_t)s;
    float uv[4]; int sh = d3d_cell(W(DA(749b60)) ? W(DA(a30720)) : W(DA(a30720) + (uint32_t)(s * 28)), uv); if (sh < 0) return -1;
    if (gl_x0) { gl_x0 = 0; gl_ua = 0; gl_ub = 1; if (!W(W(DA(afc2f4)) + 0x6d4)) { int in = W(DA(5d54c8)) != 0; float k = 1.0f / (float)step; gl_ua = F(in ? DA(5dd324) : DA(5dd328)) * k; gl_ub = F(in ? DA(5dd32c) : DA(5dd330)) * k + 1; } gl_size = uv[2]; }
    int c = sh * 225 + (int)(uv[1] * 512) / 34 * 15 + (int)(uv[0] * 512) / 34; gl_uv[c][0] = uv[0]; gl_uv[c][1] = uv[1]; *cell = (uint32_t)c + 1; return sh;
}
static void gl_place(uint32_t cell, float *uv) { float x = gl_uv[cell - 1][0], y = gl_uv[cell - 1][1]; uv[0] = gl_ua * gl_size + x; uv[2] = gl_ub * gl_size + x; uv[1] = gl_ua * gl_size + y; uv[3] = gl_ub * gl_size + y; }
static void gl_form(uint32_t i) {      // how high and how steep: only when a corner has changed
    uint32_t e = gl_right(i), s = gl_down(i), q[4] = {gl_t[i].seen, gl_t[e].seen, gl_t[s].seen, gl_t[gl_down(e)].seen}; int lo = 32767, hi = -32768, l2 = 32767, h2 = -32768, live = 0;
    for (int n = 0; n < 4; n++) { int a = (int16_t)q[n], b = a; if (!(q[n] >> 31)) a = 0, b = 3000; else if (q[n] & GL_SEA) a = 0, b = 64, live = 1; if (a < lo) lo = a; if (b > hi) hi = b; int c = q[n] & GL_SEA ? 32 : (a + b) >> 1; if (c < l2) l2 = c; if (c > h2) h2 = c; }
    GlTile *g = &gl_t[i]; g->sum = (int16_t)(lo + hi); g->range = (int16_t)(hi - lo); g->slope = (int16_t)(h2 - l2); g->live = (uint8_t)(h2 - l2 > 160 ? 2 : live); g->formed = 1;      // a corner not looked at yet: anything up to 3000
}
// 1: the GPU does it
static int gl_tile(uint32_t i, uint32_t tile, float X, float Y, float D) {      // the middle of the tile, on the ground of the sea
    uint32_t k = gl_t[i].seen; if (gl->n >= GL_MOST) { gl_lost++; return 0; }
    GlTile *g_ = &gl_t[i]; if (!g_->formed) gl_form(i);
    float h = (float)g_->sum * .5f, half_ = (float)g_->range * .5f + 8, d = D + gc.m7 * h, z = d - gc.near_, Yb = Y + gc.m4 * h - (X * X + z * z) * gc.bend, eD = gc.eD + fabsf(gc.m7) * half_, eY = gc.eY + fabsf(gc.m4) * half_ + 8;
    if (!DBG(2)) if (d < -eD || gc.kx * (X - gc.eX) > gc.right * (d + eD) || -gc.kx * (X + gc.eX) > gc.left * (d + eD) || -gc.ky * (Yb + eY) > (gc.low + 3) * (d + eD)) { GLC(1); return 1; }      // not in the picture
    if (!DBG(1)) if (d > 1000 && 2 * gc.bend * gc.m4 * (X * X + z * d) + gc.m4 * Yb + gc.m7 * d > (.16f + (float)g_->slope * (1.0f / 140)) * d + half_) { GLC(2); return 1; }      // behind the horizon: its back is towards us
    int kk = (int)((z * 3 + 86016) * (85.0f / 4096)); if (kk < 0) kk = 0; if (kk > 0xe00) kk = 0xe00;
    if (kk < gl_k0) gl_k0 = kk; if (kk > gl_k1) gl_k1 = kk;
    int water = (k & GL_WATER) != 0; if (!water && gl_nuse < GL_MOST) { int b = kk >> 7; gl_use[gl_nuse] = (uint16_t)i; gl_next[gl_nuse] = gl_head[b]; gl_head[b] = (uint16_t)gl_nuse++; }
    if ((W(tile) & 0x2001c80) || (!water && (B(tile + 2) & 4))) return 0;
    if (d < eD) return 0;      // a corner of it may be behind the eye: the game has a way of its own with such ones
    if (d > 0) {      // under the cursor, or nearly
        float ex = gc.kx * X - gc.tx * d, ey = gc.ky * Yb - gc.ty * d, rx = gc.kx * gc.eX + fabsf(gc.tx) * eD + 4 * d, ry = gc.ky * eY + fabsf(gc.ty) * eD + 4 * d;
        if (fabsf(ex) < rx && fabsf(ey) < ry) return 0;
    }
    uint32_t cell = 0; float uv[4]; int pic = 5; if (!water && (pic = gl_picture(i, &cell)) < 0) return 0;
    // The second core and the GPU may still be at the last picture and read this tile's corners: people wear the ground, so its texture moves to a new
    // place many times a second. Until no picture under way uses the old corners the new ones go to gl_live, as water does
#ifdef GLHAZ
    int haz_was = (uint16_t)(gl_now - g_->still); { static uint32_t t_; if (++t_ % 200000 == 0) fprintf(stderr, "[haz] written %lu, of them too early %lu; live now %d\n", (unsigned long)haz_[1], (unsigned long)haz_[0], gl_lives); }
#endif
    int live = g_->live, most, n = gl->n; if (!live && (g_->made != 1 || g_->cell != cell) && (uint16_t)(gl_now - g_->still) < 3) live = 1, g_->made = 2;      // 2: gl_picture is not to give the old place again
    if (live) { if (gl_lives > GL_MOST - 2 || n > GL_MOST - 2) return 0; gl->of[n] = (uint16_t)gl_lives++; } else gl->of[n] = (uint16_t)i, g_->still = gl_now;
    if (live) most = 64;
    else { if (gl_t[i].made != 1 || gl_t[i].cell != cell) { GLHAZ_(i) gl_place(cell, uv); gl_make(gl_still + i * 4, i, uv, 0); gl_t[i].made = 1; gl_t[i].cell = (uint16_t)cell; gpu_land_wet(gl_still + i * 4, 4 * sizeof(LandVertex)); } most = gl_t[i].most; }
    float far_ = z - 300 - (float)I(DA(89ce45)); int shine = !water && most > 32 && (far_ <= 0 || far_ * far_ * ((float)((uint32_t)B(DA(89ce41)) << 8) / 4294967296.0f) < (float)(most - 32));
    gl->what[n] = (uint16_t)((live ? 12 : 0) + pic * 2 + shine); if (live) gl_livei[gl_lives - 1] = (uint16_t)(live == 2 ? i | 1u << 14 : i), gl_livec[gl_lives - 1] = (uint16_t)cell;
    if (live == 2) { gl->of[++n] = (uint16_t)gl_lives; gl->what[n] = gl->what[n - 1]; gl_livei[gl_lives] = (uint16_t)(i | 2u << 14); gl_livec[gl_lives++] = (uint16_t)cell; }
    gl->n = n + 1; return 1;
}
static void gl_finish(void) {      // all corners have been looked at: what moves, and what changed while its neighbours came past
    LandVertex *o = gl_live + gl_side * 4 * GL_MOST; float uv[4]; struct GlFrame *g = gl; LandView *v = &g->view; Cam *c = &gl_cam;
    for (int n = 0; n < g->n && gl_lives < GL_MOST; n++) if (g->what[n] < 12 && gl_t[g->of[n]].made == 2) { uint32_t i = g->of[n]; gl_livei[gl_lives] = (uint16_t)i; gl_livec[gl_lives] = gl_t[i].cell; g->of[n] = (uint16_t)gl_lives++; g->what[n] = (uint16_t)(g->what[n] + 12); }
    for (int n = 0; n < gl_lives; n++, o += 4) { uint32_t i = gl_livei[n] & 16383u; if (gl_livec[n]) gl_place(gl_livec[n], uv); else { uv[0] = (float)(i & 7) * .125f; uv[1] = (float)(i >> 7 & 7) * .125f; uv[2] = uv[0] + .125f; uv[3] = uv[1] + .125f; } gl_make(o, i, uv, gl_livei[n] >> 14); }
    if (gl_lives) gpu_land_wet(gl_live + gl_side * 4 * GL_MOST, (uint32_t)gl_lives * 4 * sizeof(LandVertex));
    float x = (float)(int32_t)(W(DA(87ca80)) - 256u * (B(DA(87ca88)) >> 1)), y = (float)(int32_t)(W(DA(87ca7c)) - 256u * (B(DA(87ca8b)) >> 1)); while (x >= 0) x -= 32768; while (y >= 0) y -= 32768; while (x < -32768) x += 32768; while (y < -32768) y += 32768;
    *v = (LandView){{gc.m0, 0, gc.m2, gc.kx}, {gc.m3, gc.m4, gc.m5, gc.ky}, {gc.m6, gc.m7, gc.m8, gc.near_}, {x, y, 1.0f / 32768, 32768}, {(float)c->cx, (float)c->cy, (float)c->bend * (4 / 4294967296.0f), -(float)I(DA(89ce45))}, {(float)((uint32_t)B(DA(89ce41)) << 8) / 4294967296.0f, -32, 0, 0}};
    for (int n = 0; n < gl_lives; n++) if (!gl_livec[n]) { d3d_touch(DA(992f00)); break; }      // the second core does not load textures
    g->water = DA(992f00); gl_n = gl_shown = g->n; gl_sort = 1;
}
#ifdef GLDBG
static void gl_say(void) {
    static int t; { static uint32_t t1, t2; if (t == t1 + 1) { t2++; } } if (t++ % 90 > 1 || t > 700) return; const LandView *v = &gl->view; const float *f = (const float *)v; fprintf(stderr, "[gl] span %lu, out %lu, back %lu\n", (unsigned long)glc[0], (unsigned long)glc[1], (unsigned long)glc[2]); fprintf(stderr, "[gl] built %lu, old %lu, looked %lu; %d tiles, %d live, k %d..%d, flags %lx, list %g %g, light %ld gain %d\n", (unsigned long)gl_built, (unsigned long)gl_old, (unsigned long)gl_seen_n, gl->n, gl_lives, gl_k0, gl_k1, (unsigned long)gl_flags, list_ox, list_oy, (long)I(DA(89ce45)), B(DA(89ce41)));
    for (int i = 0; i < 6; i++, f += 4) fprintf(stderr, "[gl]   %g %g %g %g\n", f[0], f[1], f[2], f[3]);
    for (int n = 0; n < gl->n; n += gl->n / 6 + 1) { const LandVertex *o = (gl->what[n] < 12 ? gl_still : gl_live + gl_side * 4 * GL_MOST) + gl->of[n] * 4;
        for (int c = 0; c < 4; c += 3) { const LandVertex *q = o + c; float x = q->x * 256 + v->base[0], y = q->y * 256 + v->base[1]; x -= 32768 * floorf(x / 32768 + .5f); y -= 32768 * floorf(y / 32768 + .5f);
            float X = v->mx[0] * x + v->mx[2] * y, Y = v->my[0] * x + v->my[1] * q->h + v->my[2] * y, Z = v->mz[0] * x + v->mz[1] * q->h + v->mz[2] * y; Y -= (X * X + Z * Z) * v->mid[2]; float w = Z + v->mz[3];
            fprintf(stderr, "[gl]   what %d of %d: %d %d h %d mid %d l %d %d %d far %d uv %d %d -> %.1f %.1f w %.0f\n", gl->what[n], gl->of[n], q->x, q->y, q->h, q->middle, q->light, q->right, q->down, q->far_, q->u, q->v, v->mid[0] + v->mx[3] * X / w, v->mid[1] - v->my[3] * Y / w, w); } }
}
#else
#define gl_say()
#endif
static void gl_post(void) { if (DBG(5)) gl_n = 0; gl_out = NULL; if (gl_n) { gl_out = gl; gl_n = 0; gl_out->flags = gl_flags; gl_out->view.mid[0] += list_ox; gl_out->view.mid[1] += list_oy; gl_say(); } }
static void gl_draw(void) {      // on the second core
    struct GlFrame *g = gl_out; if (!g) return; gl_out = NULL; int side = (int)(g - gl_frame), at[GL_LISTS + 1] = {0}, put[GL_LISTS];
    uint16_t *ix = gl_ix + side * 6 * GL_MOST; for (int i = 0; i < g->n; i++) at[g->what[i] + 1]++;
    for (int i = 0; i < GL_LISTS; i++) { at[i + 1] += at[i]; put[i] = at[i]; }
    for (int i = 0; i < g->n; i++) { uint16_t *q = ix + 6 * put[g->what[i]]++; uint32_t b = g->of[i] * 4u; q[0] = q[5] = (uint16_t)b; q[1] = (uint16_t)(b + 1); q[2] = q[3] = (uint16_t)(b + 2); q[4] = (uint16_t)(b + 3); }
    gpu_land_wet(ix, (uint32_t)g->n * 12); int begun = 0;
    static const uint8_t order[GL_LISTS] = {22, 23, 10, 11, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21};
    for (int k = 0; k < GL_LISTS; k++) {
        int l = order[k], n = at[l + 1] - at[l], pic = l % 12 / 2; if (!n || (DBG(3) && l >= 12) || (DBG(4) && l < 12)) continue;
        if (pic == 5) d3d_batch(g->flags, g->water, 0); else d3d_batch_sheet(g->flags, pic);
        if (!begun) { begun = 1; gpu_land_begin(&g->view); }
        gpu_land_draw(l < 12 ? gl_still : gl_live + side * 4 * GL_MOST, ix + 6 * at[l], n * 6, l & 1);
    }
    if (begun) gpu_land_end();
    d3d_list_begin2();
}
// The part of a row that may be in the picture: a and b so that everything outside is outside for certain
static void gl_span(float x, float y, uint32_t row, int n, int *lo, int *hi) {      // the first pictures, and what grows in a row not seen yet: a little late
    int t1 = gl_top[row], t2 = gl_top[(row + 1) & 127]; if (t2 > t1) t1 = t2; float T = (float)(DBG(2) || gl_new || !((gl_now + row) & 15) ? 3000 : t1 + 80); float D = gc.m6 * x + gc.m8 * y + gc.near_, X = gc.m0 * x + gc.m2 * y, Y = gc.m3 * x + gc.m5 * y, dD = gc.m6 * 256, dX = gc.m0 * 256, dY = gc.m3 * 256;
    float eD = 256 * (fabsf(gc.m6) + fabsf(gc.m8)) + fabsf(gc.m7) * T, eX = 256 * (fabsf(gc.m0) + fabsf(gc.m2)), eY = 256 * (fabsf(gc.m3) + fabsf(gc.m5)) + fabsf(gc.m4) * T;
    *lo = 0; *hi = n - 1; gl_cut(dD, D + eD, lo, hi);
    gl_cut(gc.right * dD - gc.kx * dX, gc.right * (D + eD) - gc.kx * (X - eX), lo, hi); gl_cut(gc.left * dD + gc.kx * dX, gc.left * (D + eD) + gc.kx * (X + eX), lo, hi);
    gl_cut(gc.low * dD + gc.ky * dY, gc.low * (D + eD) + gc.ky * (Y + eY), lo, hi);
}
void land_tris(CPU *R, void (*orig)(CPU *)) { PROFILE(0xa2) FSTAGE(ST_TRIS)           // the triangles between two rows of vertices
    if (split_note_tiles()) { RET(0); return; }
    uint32_t p = W(DA(761088)); int s = SH(p), n = SH(p + 2) - s;
    uint32_t a = W(DA(75d4f8)) + (uint32_t)s * 32, b = W(DA(75d4fc)) + (uint32_t)s * 32, col = (uint8_t)((uint32_t)s * 2 + B(DA(87ca88))), x = ((uint32_t)s << 8) + W(DA(87ca80));
    uint32_t row = (uint8_t)(B(DA(87ca8b)) - 2), mode = B(DA(895da8)); W(DA(87ca54)) = (uint32_t)n; B(DA(87ca8a)) = (uint8_t)col; W(DA(87ca78)) = x;
    if (n > 0) {
        land_count[1] += (uint32_t)n;
        Pool P; pool_get(&P); int quick = lean_now && !(mode & 12); float mx = (float)SH(DA(87caa0)), my = (float)SH(DA(87caa2)); Edge e = edges(); uint32_t oa = 0, ob = 0; int from = 0, to = n - 1, fresh = 1;
        for (int i = 0; i < 2; i++) if (span[i].row == W(DA(75d4f8)) || span[i].row == W(DA(75d4fc))) { if (span[i].lo - s > from) from = span[i].lo - s; if (span[i].hi - s - 1 < to) to = span[i].hi - s - 1; }
        int lo = 0, hi = -1, step = 0; float gx = 0, gy = 0, gd = 0; uint32_t y = W(DA(87ca7c)) - 256, cy_ = (row >> 1) << 7;
        if (gl_on) { gl_span((float)(int32_t)x, (float)(int32_t)y, row >> 1, n, &lo, &hi); float x_ = (float)(int32_t)x + 128, y_ = (float)(int32_t)y + 128; gx = gc.m0 * x_ + gc.m2 * y_; gy = gc.m3 * x_ + gc.m5 * y_; gd = gc.m6 * x_ + gc.m8 * y_ + gc.near_; }
        for (; n > 0; n--, a += 32, b += 32, col = (col + 2) & 255, x += 256, step++) {
            uint32_t tile = tile_of(row << 8 | col), t0, r1 = 0, r2 = 0, oc, od, flat = mode & 8;   // a c above, b d below
            if (gl_on) {
                if (step >= lo - 1 && step <= hi + 1) gl_look(cy_ | col >> 1, tile);
                if (H(tile + 6)) { W(DA(87ca54)) = (uint32_t)n; B(DA(87ca8a)) = (uint8_t)col; W(DA(87ca78)) = x; pool_put(&P); int o_ = stage(ST_THINGS); guest_call(R, DA(46ec80), 1, tile); stage(o_); pool_get(&P); }
                if (step < lo || step > hi) continue;
                GLC(0);
                float s_ = (float)step * 256; if (gl_tile(cy_ | col >> 1, tile, gx + s_ * gc.m0, gy + s_ * gc.m3, gd + s_ * gc.m6)) continue;
                int gl_top_ = 0; uint32_t w0 = row << 8, w1 = (row + 2 & 0xff) << 8, c1 = (col + 2) & 255; gl_old++;
                land_point(&gl_cam, a, x, y, w0, col, gl_sea, gl_a, &gl_top_); land_point(&gl_cam, a + 32, x + 256, y, w0, c1, gl_sea, gl_a, &gl_top_); land_point(&gl_cam, b, x, y + 256, w1, col, gl_sea, gl_a, &gl_top_); land_point(&gl_cam, b + 32, x + 256, y + 256, w1, c1, gl_sea, gl_a, &gl_top_);
                { uint32_t p4[4] = {a, a + 32, b, b + 32}; gl_wider(p4); }
                oa = outside(e, a); ob = outside(e, b);
            }
            if (!gl_on && (step < from || step > to) && checking <= 0) {      // cannot be seen; what stands on it looks for itself
                if (H(tile + 6)) { W(DA(87ca54)) = (uint32_t)n; B(DA(87ca8a)) = (uint8_t)col; W(DA(87ca78)) = x; pool_put(&P); int o_ = stage(ST_THINGS); guest_call(R, DA(46ec80), 1, tile); stage(o_); pool_get(&P); }
                fresh = 1; continue;
            }
            if (fresh && !gl_on) { fresh = 0; oa = outside(e, a); ob = outside(e, b); }
            t0 = W(tile); oc = outside(e, a + 32); od = outside(e, b + 32);
            if (mode & 4) { W(DA(87ca4c))++; if (t0 & 8) W(DA(87ca50))++; }
            if (!gl_on && H(tile + 6)) { W(DA(87ca54)) = (uint32_t)n; B(DA(87ca8a)) = (uint8_t)col; W(DA(87ca78)) = x; pool_put(&P); int o_ = stage(ST_THINGS); guest_call(R, DA(46ec80), 1, tile); stage(o_); pool_get(&P); }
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
            if (checking > 0 && (r1 | r2) && (step < from || step > to) && span_wrong++ < 10) fprintf(stderr, "[check] a tile left out that can be seen: step %d of %d..%d\n", step, from, to);
            t0 = W(tile); uint32_t how = 0;
            if ((t0 & 0x2001c80) && (r1 | r2)) {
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


// ---------------- the landscape by the second core ----------------
// Points, triangles and textures of the ground on one side, the people and things on it on the other: the game makes them by turns, tile by
// tile, but they only share the list by distance. So the rows are noted (land_row, land_tris), the second core makes all of the ground into the
// end of the pool while the first one goes through what stands on it (land_go), and the ground is put into the lists when both are done
// (land_join). In one list the ground is then drawn before what stands on it. What needs code of the game (marks of buildings) or a new place
// in a sheet is left for the join.
#define SPLIT_ROWS 132
#define SPLIT_TRIS 2870
typedef struct { int32_t s, n; uint32_t x, y, w, col; int32_t ts, tn; uint32_t tx, tcol, trow; } SplitRow;      // points from s on, tiles above them from ts on
typedef struct { uint32_t r1, r2, tile, how; uint8_t row, col; uint32_t p[32]; } SplitLate;
static SplitRow split_row[SPLIT_ROWS]; static int split_rows, split_now, split_odd; static SplitLate split_late[192]; static int split_lates;
static int split_span[SPLIT_ROWS][3], split_span0[SPLIT_ROWS][3]; static uint16_t split_k[SPLIT_TRIS]; static struct { uint32_t r1, r2, tile; uint8_t row, col; } split_look[1024]; static int split_looks;
static struct { Cam c; Edge e; Pool p; uint32_t first, sea, a, notes, marks; float mx, my; } split; static uint32_t split_v[2][264 * 8] __attribute__((aligned(32)));
static inline uint32_t split_at(int which, int32_t i) { return (uint32_t)(uintptr_t)(split_v[which] + (i < 0 ? 0 : i > 262 ? 262 : i) * 8); }
static inline void note_in(uint32_t rec, uint32_t kind, uint32_t v, uint32_t col, uint32_t row, uint32_t corner) {
    uint32_t i = split.notes++, q = DA(76108c) + i * 8; H(rec + 0x42) = (uint16_t)i; B(rec + 0x44) = (uint8_t)kind;
    B(q) = (uint8_t)col; B(q + 1) = (uint8_t)row; H(q + 2) = (uint16_t)(int32_t)F(v + 12); H(q + 4) = (uint16_t)(int32_t)F(v + 16); B(q + 6) = (uint8_t)corner;
}
static inline void look_put(uint32_t r1, uint32_t r2, uint32_t l, uint32_t tex) {
    uint32_t k = l & ~(uint32_t)L_HOT; if (r1) { W(r1 + 0xe) = k | (l & L_HOT && hot(r1)); W(r1 + 0x12) = tex; } if (r2) { W(r2 + 0xe) = k | (l & L_HOT && hot(r2)); W(r2 + 0x12) = tex; }
}
static void split_work(void) {      // on the second core: no code of the game, no memory taken, no PROFILE
    const Cam *c = &split.c; const Edge e = split.e; Pool P = split.p; const float mx = split.mx, my = split.my; int was_lo = 0, was_hi = -1, tris = 0; uint32_t pts = 0, tiles = 0, both = 0;
    for (int q = 0; q < split_rows; q++) {
        const SplitRow *w = &split_row[q]; int lo = 0, hi = -1, me = q & 1;
        if (w->n > 0) {
            row_span(c, w->w >> 9, w->x, w->y, w->n, &lo, &hi); int top = 0; if (split_check > 0) split_span[q][0] = lo + w->s, split_span[q][1] = hi + w->s, split_span[q][2] = row_top[w->w >> 9]; uint32_t v = split_at(me, w->s + lo), x = w->x + (uint32_t)lo * 256, col = (w->col + 2 * (uint32_t)lo) & 255;
            for (int i = lo; i <= hi; i++, v += 32, x += 256, col = (col + 2) & 255) land_point(c, v, x, w->y, w->w, col, split.sea, split.a, &top);
            if (hi >= lo) { pts += (uint32_t)(hi - lo + 1); if (top > row_top[w->w >> 9]) row_top[w->w >> 9] = (int16_t)top; }
            lo += w->s; hi += w->s;
        }
        if (w->tn > 0) {
            int from = w->ts, to = w->ts + w->tn - 1; if (lo > from) from = lo; if (was_lo > from) from = was_lo; if (hi - 1 < to) to = hi - 1; if (was_hi - 1 < to) to = was_hi - 1; tiles += (uint32_t)w->tn;
            uint32_t a = split_at(!me, from), b = split_at(me, from), row = w->trow, col = (w->tcol + 2 * (uint32_t)(from - w->ts)) & 255, oa = 0, ob = 0; if (from <= to) oa = outside(e, a), ob = outside(e, b);
            for (int i = from; i <= to; i++, a += 32, b += 32, col = (col + 2) & 255) {
                uint32_t oc = outside(e, a + 32), od = outside(e, b + 32), r1 = 0, r2 = 0, k1 = 0, k2 = 0; if (oa & ob & oc & od) { oa = oc; ob = od; continue; }
                uint32_t tile = tile_of(row << 8 | col), t0 = W(tile); if (tris > SPLIT_TRIS - 2) break;
                if (!(t0 & 1)) {
                    if (!(oa & ob & od) && turn(a, b, b + 32) > 0) r1 = make_tri(&P, a, b, b + 32, 0, &k1);
                    if (!(od & oc & oa) && turn(b + 32, a + 32, a) > 0) r2 = make_tri(&P, b + 32, a + 32, a, 2, &k2);
                    if (r1) note_in(r1, 0, a + 32, col, row, 0);
                    if (r2) note_in(r2, 1, b, col, row, 2);
                } else {
                    if (!(oc & oa & ob) && turn(a + 32, a, b) > 0) r1 = make_tri(&P, a + 32, a, b, 3, &k1);
                    if (!(ob & od & oc) && turn(b, b + 32, a + 32) > 0) r2 = make_tri(&P, b, b + 32, a + 32, 1, &k2);
                    if (r1) note_in(r1, 2, b + 32, col, row, 1);
                    if (r2) note_in(r2, 3, a, col, row, 3);
                }
                oa = oc; ob = od; if (!(r1 | r2)) continue;
                if (r1) split_k[tris++] = (uint16_t)k1;
                if (r2) split_k[tris++] = (uint16_t)k2;
                both += (r1 != 0) + (r2 != 0);
                if (t0 & 0x2001c80) {
                    uint32_t how = 0; if (t0 & 0x880) { if (!split.marks) how = 1 | (t0 & 0x180); } else if ((t0 & 0x400) && (int)(B(tile + 11) & 15) - (int8_t)B(DA(89c6f0)) == 1) how = 1 | 0x400;
                    if (how) { if (split_lates < 192) { SplitLate *l = &split_late[split_lates++]; *l = (SplitLate){r1, r2, tile, how & ~1u, (uint8_t)row, (uint8_t)col, {0}}; memcpy(l->p, PTR(a), 64); memcpy(l->p + 16, PTR(b), 64); } else split_odd++; continue; }
                }
                float x0 = F(a + 12) - mx, x1 = F(b + 12) - mx, x2 = F(a + 44) - mx, x3 = F(b + 44) - mx, y0 = F(a + 16) - my, y1 = F(b + 16) - my, y2 = F(a + 48) - my, y3 = F(b + 48) - my;
                if ((spread(x0, x1, x2, 2) && (x3 > 2) == (x0 > 2) && (x3 < -2) == (x0 < -2)) || (spread(y0, y1, y2, 2) && (y3 > 2) == (y0 > 2) && (y3 < -2) == (y0 < -2))) {
                    uint32_t tex = 0, l = tile_look_(tile, row, col, &tex, 1);
                    if (l == LOOK_LATER) { if (split_looks < 1024) { split_look[split_looks].r1 = r1; split_look[split_looks].r2 = r2; split_look[split_looks].tile = tile; split_look[split_looks].row = (uint8_t)row; split_look[split_looks++].col = (uint8_t)col; } }
                    else if (l) look_put(r1, r2, l, tex);
                }
            }
        }
        was_lo = lo; was_hi = hi;
    }
    split.p = P; land_count[0] += pts; land_count[1] += tiles; land_count[2] += both;
}
// 1: the rows are noted from here on. Asked at the first row
static void split_begin(void) {
    split_now = 0; split_rows = 0; split_no = 0; static int off = -1; if (off < 0) { off = access("/3ds/populous/oneland.txt", F_OK) == 0; split_check = access("/3ds/populous/splitcheck.txt", F_OK) == 0; }
    if (off || !lean_now || gl_on || g_stereo || checking > 0 || (B(DA(895da8)) & 12) || !side_ready() || W(DA(75d504)) - W(DA(75d508)) < SPLIT_TRIS * 70 + 0x20000) return;
    split_now = split_check > 0 ? 2 : 1;
}
// The first row comes when nothing is noted yet: row_seen tells the pictures apart
static uint32_t split_seen;
static int split_note_row(void) {
    if (split_seen != row_now + 1) { split_seen = row_now + 1; split_begin(); }
    if (!split_now) return 0;
    if (split_rows >= SPLIT_ROWS) { split_odd++; return split_now == 1; }
    uint32_t p = W(DA(761088)); int s0 = SH(p), e0 = SH(p + 2), s1 = SH(p + 4), e1 = SH(p + 6), s, e; if (s0 && s1) { s = s0 < s1 ? s0 : s1; e = e0 > e1 ? e0 : e1; } else if (s0) { s = s0; e = e0; } else { s = s1; e = e1; }
    SplitRow *w = &split_row[split_rows++]; *w = (SplitRow){0}; if (split_now == 1) W(DA(87ca54)) = 0; if (e == s) return split_now == 1;
    uint32_t col = (uint8_t)((uint32_t)s * 2 + B(DA(87ca88))), end = B(DA(87ca8a)); if (e > 262) { e = 262; split_odd++; } w->s = s; w->n = e - s + 1; w->x = ((uint32_t)s << 8) + W(DA(87ca80)); w->y = W(DA(87ca7c)); w->col = col; w->w = (uint32_t)B(DA(87ca8b)) << 8; (void)end;
    return split_now == 1;
}
static int split_note_tiles(void) {
    if (!split_now) return 0;
    uint32_t p = W(DA(761088)); SplitRow *w = &split_row[split_rows - 1]; w->ts = SH(p); w->tn = SH(p + 2) - SH(p); w->tx = 0; w->tcol = (uint8_t)((uint32_t)w->ts * 2 + B(DA(87ca88))); w->trow = (uint8_t)(B(DA(87ca8b)) - 2); return split_now == 1;
}
static void split_compare(void);
int land_go(CPU *R, uint32_t esp, uint32_t esi) {      // all rows are noted
    if (!split_now) return 0;
    camera(&split.c); split.e = edges(); split.mx = (float)SH(DA(87caa0)); split.my = (float)SH(DA(87caa2)); split.sea = W(DA(5d45bc)); split.a = (W(DA(89d188)) & 0xff) * 257; split.notes = W(DA(87ca20)); split.marks = W(DA(684214));
    pool_get(&split.p); split.first = split.p.next = split.p.end - SPLIT_TRIS * 70; W(DA(75d504)) = split.first; split_lates = split_looks = 0;
    if (split_now == 2) { side_start(split_work); side_wait(); split_compare(); W(DA(75d504)) = split.p.end; split_now = 0; return 0; }
    side_start(split_work); int o = stage(ST_THINGS);
    for (int q = 1; q < split_rows; q++) { const SplitRow *w = &split_row[q]; uint32_t col = w->tcol; for (int i = 0; i < w->tn; i++, col = (col + 2) & 255) { uint32_t tile = tile_of(w->trow << 8 | col); if (!(tile & 63)) __builtin_prefetch(PTR(tile + 64)); if (H(tile + 6)) guest_call(R, DA(46ec80), 1, tile); } }
    stage(o); return 0;
}
void land_join(CPU *R) {
    if (split_now != 1) return;
    split_now = 0; int o = stage(ST_WAIT); side_wait(); stage(o); W(DA(75d504)) = split.first + SPLIT_TRIS * 70; W(DA(87ca20)) = split.notes; W(DA(87cbc4)) = split.p.far_; W(DA(87cbb8)) = split.p.near_;
    uint32_t n = (split.p.next - split.first) / 70, r = split.first; for (uint32_t i = 0; i < n; i++, r += 70) { __builtin_prefetch(PTR(r + 140)); uint32_t h = DA(75d50c) + split_k[i] * 4u; W(r + 2) = W(h); W(h) = r; }
    for (int i = 0; i < split_looks; i++) { uint32_t tex = 0, l = tile_look(split_look[i].tile, split_look[i].row, split_look[i].col, &tex); if (l) look_put(split_look[i].r1, split_look[i].r2, l, tex); }
    for (int i = 0; i < split_lates; i++) { SplitLate *l = &split_late[i]; uint32_t p = (uint32_t)(uintptr_t)l->p; guest_call(R, DA(474ba0), 6, l->tile, l->r1, l->r2, p, p + 64, l->how); }
}
void land_tiles(CPU *R, void (*orig)(CPU *)) { land_join(R); orig(R); }      // 4be330, the first to look at the ground's records
static void split_compare(void) {      // the same records as the old way, in the same order?
    static uint32_t same, diff, frames; uint32_t n = (split.p.next - split.first) / 70; if ((int)n != split_no) { if (diff++ < 20) { uint32_t i = 0; while ((int)i < split_no && i < n && W(split.first + i * 70 + 6) == W(split_old[i] + 6) && W(split.first + i * 70 + 10) == W(split_old[i] + 10)) i++; uint32_t q = DA(76108c) + H(split.first + i * 70 + 0x42) * 8, t = tile_of((uint32_t)B(q + 1) << 8 | B(q)); fprintf(stderr, "[split] %lu triangles, the old way %d; from %lu on: tile %x %x flags %lx, %g %g of %g %g, rows %d, pool %lu left\n", (unsigned long)n, split_no, (unsigned long)i, B(q), B(q + 1), (unsigned long)W(t), (double)F(split.first + i * 70 + 6), (double)F(split.first + i * 70 + 10), (double)flt((uint32_t)split.e.w), (double)flt((uint32_t)split.e.h), split_rows, (unsigned long)(split.p.end - W(DA(75d508))));
        if (diff < 3) for (int q = 25; q < 40; q++) fprintf(stderr, "[split] row %d: s %ld n %ld x %ld y %ld w %lx col %lx; ts %ld tn %ld tcol %lx trow %lx; span %d %d top %d\n", q, (long)split_row[q].s, (long)split_row[q].n, (long)split_row[q].x, (long)split_row[q].y, (unsigned long)split_row[q].w, (unsigned long)split_row[q].col, (long)split_row[q].ts, (long)split_row[q].tn, (unsigned long)split_row[q].tcol, (unsigned long)split_row[q].trow, split_span[q][0], split_span[q][1], split_span[q][2]);
        if (diff < 4) for (uint32_t j = i > 2 ? i - 2 : 0; j < i + 10; j++) for (int o = 0; o < 2; o++) { uint32_t r = o ? split_old[j] : split.first + j * 70, qq = DA(76108c) + H(r + 0x42) * 8; fprintf(stderr, "[split] %s %lu: tile %x %x kind %d %d; %g %g, %g %g, %g %g; light %ld\n", o ? "old" : "new", (unsigned long)j, B(qq), B(qq + 1), B(r + 0x44), B(r + 0x45), (double)F(r + 6), (double)F(r + 10), (double)F(r + 0x1a), (double)F(r + 0x1e), (double)F(r + 0x2e), (double)F(r + 0x32), (long)I(r + 0x16)); }
        } }
    else for (uint32_t i = 0; i < n; i++) {
        uint32_t a = split.first + i * 70, b = split_old[i], bad = 0; static const uint8_t at[] = {6, 10, 0x16, 0x1a, 0x1e, 0x2a, 0x2e, 0x32, 0x3e}; for (int j = 0; j < 9; j++) if (W(a + at[j]) != W(b + at[j])) bad = at[j];
        if (H(a + 0x44) != H(b + 0x44) || B(a)) bad = 0x44;
        if (!bad && W(a + 0xe) && W(b + 0xe)) { if ((W(a + 0xe) ^ W(b + 0xe)) & 31 || W(a + 0x12) != W(b + 0x12) || memcmp(PTR(W(a + 0xe) & ~31u), PTR(W(b + 0xe) & ~31u), 16)) bad = 0xe; } else if (!bad && (W(a + 0xe) != 0) != (W(b + 0xe) != 0)) bad = 0xf;
        if (bad) { if (diff++ < 20) fprintf(stderr, "[split] triangle %lu of %lu differs at %lx: %lx, old %lx\n", (unsigned long)i, (unsigned long)n, (unsigned long)bad, (unsigned long)W(a + (bad & ~1u)), (unsigned long)W(b + (bad & ~1u))); } else same++;
    }
    static int most_late; if (split_lates > most_late) most_late = split_lates; if (++frames % 300 == 0) fprintf(stderr, "[split] %lu pictures: %lu triangles alike, %lu not; late %d, looks %d, too many %d\n", (unsigned long)frames, (unsigned long)same, (unsigned long)diff, most_late, split_looks, split_odd);
}

// 4be330 keeps the textures of the tiles, 512 of them, in the order of their last use: from the nearest triangle to the farthest it
// puts each one's tile to the end of a chain and notes those without a texture. It read every record of the landscape and all 3585
// lists; the lists nearer than the first and farther than the last triangle are left out here.
#define FETCH(p) __builtin_prefetch(PTR(p))
static inline void tile_used(uint32_t T, uint32_t N, uint32_t cx, uint32_t cy, uint32_t *out, uint32_t *head, uint32_t *tail, int *left, int *missing) {
    uint32_t t = T + (cy * 128 + cx) * 2; int s = SH(t); if (s == -2) return;
    uint32_t n = N + (uint32_t)(s * 8); if (s != -1 && (B(n + 2) & 1)) return;                      // the other half of a tile already seen
    (*left)--;
    if (s == -1) { B(*out) = (uint8_t)cx; B(*out + 1) = (uint8_t)cy; *out += 2; (*missing)++; H(t) = 0xfffe; return; }
    B(n + 2) |= 1; if ((uint32_t)s == *tail) return;
    uint32_t prev = H(n + 4), nx = H(n + 6); H(N + (uint32_t)((int16_t)nx * 8) + 4) = (uint16_t)prev;
    if ((uint32_t)s == *head) *head = (uint32_t)(int32_t)(int16_t)nx; else H(N + (uint32_t)((int16_t)prev * 8) + 6) = (uint16_t)nx;
    H(N + *tail * 8 + 6) = (uint16_t)s; H(n + 4) = (uint16_t)*tail; H(n + 6) = 0xffff; *tail = (uint32_t)s;
}
uint32_t at_result; int tile_use(CPU *R, uint32_t esp, uint32_t esi) { PROFILE(0xb5)
    uint32_t T = W(DA(9bcfc8)), N = W(DA(9bcfd8)), out = W(DA(9bcda4)), head = W(DA(9bcfbc)), tail = W(DA(9bcfc0)), all = B(DA(895da8)) & 4, from = W(DA(87cbb8)), to = W(DA(87cbc4)); int left = 512, missing = 0; W(DA(5d45d4)) = 0;      // (the game's way by age paints with a function of its own)
    if (gl_on) {      // the tiles of the GPU have no records: the same with their own list
        if ((uint32_t)gl_k0 < from) from = (uint32_t)gl_k0; if ((uint32_t)gl_k1 > to) to = (uint32_t)gl_k1; W(DA(87cbb8)) = from; W(DA(87cbc4)) = to; gl_finish();
        for (int b = 0; b < 33 && left > 0; b++) for (int u = gl_head[b]; u != 0xffff && left > 0; u = gl_next[u]) { uint32_t i = gl_use[u]; tile_used(T, N, i & 127, i >> 7, &out, &head, &tail, &left, &missing); }
    }
    if (to > 0xe00) to = 0xe00;
    for (uint32_t h = DA(75d50c) + from * 4; from <= to && left > 0; from++, h += 4) for (uint32_t r = W(h), next; r && left > 0; r = next) {
        next = W(r + 2); if (B(r)) continue; if (next) FETCH(next);
        uint32_t q = DA(76108c) + H(r + 0x42) * 8u, c = B(q), w = B(q + 1);
        if (!all && (B(DA(5aa328) + (B(tile_of(w << 8 | c) + 12) & 15u) * 14) & 2)) continue;
        tile_used(T, N, c >> 1, w >> 1, &out, &head, &tail, &left, &missing);
    }
    W(DA(9bcfbc)) = head; W(DA(9bcfc0)) = tail; at_result = (uint32_t)missing; return 1;
}
// The picture of one tile, 16 x 16 numbers of colours (4beb98 to 4bedbc): the pattern of the ground, lighter and darker by the slope and
// the height, then the footprints on it. Up to 150 came in one picture when the view turned, each some 0.1 ms on the ordinary 3DS.
#ifndef TILE_CAP
#define TILE_CAP 48
#endif
static uint8_t paint_new[256]; static uint32_t tile_out, paint_same, paint_diff;
// A tile that has a picture and needs a newer one (a house levels the ground there: some 64 tiles, each turn) can wait a moment: a few in a picture, in turns.
// Those that wait are marked as done until the next picture. The ones without any picture come first, as before
#ifndef TILE_AGAIN
#define TILE_AGAIN 12
#endif
uint32_t tiles_first, tiles_again, tiles_later;
int tile_cap(CPU *R, uint32_t esp, uint32_t esi) {
    static uint16_t wait[512]; static int waits, from; if (W(esp + 0x18)) return 0;
    const int cap = had_turn ? TILE_CAP / 2 : TILE_CAP; had_turn = 0;      // a picture with a turn of the game takes long enough
    W(esp + 0x18) = (uint32_t)(150 - cap); uint32_t N = W(DA(9bcfd8)); for (int i = 0; i < waits; i++) B(N + wait[i] * 8u + 2) &= 0xfd;
    waits = 0; int first = 0, again = 0, next = from; for (int i = 0; i < 512; i++) first += (B(N + (uint32_t)i * 8 + 2) & 7) == 1;
    int most = first >= cap ? 0 : cap - first < TILE_AGAIN ? cap - first : TILE_AGAIN;
    for (int k = 0; k < 512; k++) { int i = (from + k) & 511; uint32_t f = N + (uint32_t)i * 8 + 2; if ((B(f) & 7) != 5) continue; if (again < most) { again++; next = i + 1; } else { B(f) |= 2; wait[waits++] = (uint16_t)i; } }
    from = next & 511; tiles_first += (uint32_t)first; tiles_again += (uint32_t)again; tiles_later += (uint32_t)waits; return 0;
}      // the rest with the next pictures: until then coarse tiles are shown
int tile_paint(CPU *R, uint32_t esp, uint32_t esi) { PROFILE(0xd5)
    uint8_t tx[17 * 17 + 1], *out = PTR(W(DA(5d45b4)) + (W(esp + 0x5c) << 8)), *d = checking > 0 ? paint_new : out; uint32_t cx = W(esp + 0x58), cy = W(esp + 0x54); const uint8_t *T = PTR(W(DA(5d45d0)));
    for (uint32_t y = 0; y < 17; y++) {
        const uint8_t *row = T + (((cy + (y >> 4)) & 7) << 13) + (y & 15) * 512, *a = row + ((cx & 7) << 5); uint8_t *o = tx + y * 17;
        for (int x = 0; x < 16; x++) o[x] = a[x * 2]; o[16] = row[((cx + 1) & 7) << 5];
    }
    const int16_t *K = (const int16_t *)(const void *)PTR(W(DA(5d45b8))); const uint8_t *L = PTR(W(DA(5d45c8))), *G = PTR(W(DA(5d45cc)));
    int32_t s0 = I(esp + 0x68), e0 = I(esp + 0x6c), g0 = I(esp + 0x70), ds = I(esp + 0x48), de = I(esp + 0x4c), dg = I(esp + 0x50);
    const int32_t s1 = I(esp + 0x84), e1 = I(esp + 0x88), g1 = I(esp + 0x8c), ds1 = I(esp + 0x90), de1 = I(esp + 0x94), dg1 = I(esp + 0x98);
    const int8_t *t = (const int8_t *)tx; uint8_t *q = d;
    for (int y = 0; y < 16; y++, t++) {
        int32_t s = s0, e = e0, g = g0;
        for (int x = 0; x < 16; x++, t++) {
            int32_t v = t[0], h = e >> 16, l = ((t[18] - v) >> 2) + (s >> 16); if (l & 0xff00) l = l < 0 ? 0 : l > 255 ? 255 : l;
            *q++ = G[L[((K[h] * v >> 2) & ~0xff) + h * 256 + l] + (g >> 18) * 128]; s += ds; e += de; g += dg;
        }
        s0 += s1; e0 += e1; g0 += g1; ds += ds1; de += de1; dg += dg1;
    }
    if (!(B(DA(895da6)) & 1)) {
        const uint8_t *F0 = PTR(DA(970ae0)); int32_t i = I(W(DA(9bcfd4)) + (cy * 128 + cx) * 10 + 4);
        if (i < 0) for (int k = 0; k < 256; k++) d[k] = F0[d[k]];
        else {
            uint8_t f[256]; memset(f, 0, sizeof f);
            do { uint32_t p = W(DA(9bcd90)) + (uint32_t)i * 8; uint8_t *c = &f[(H(p + 2) >> 5 & 15) * 16 + (H(p) >> 5 & 15)]; *c = (uint8_t)(*c + 3); if (*c > 12) *c = 12; i = I(p + 4); } while (i >= 0);
            for (int k = 0; k < 256; k++) d[k] = F0[f[k] * 256 + d[k]];
        }
    }
    if (checking > 0) { tile_out = (uint32_t)(uintptr_t)out; return 0; }
    return 1;
}
int tile_painted(CPU *R, uint32_t esp, uint32_t esi) {
    if (tile_out) { if (memcmp((void *)(uintptr_t)tile_out, paint_new, 256)) paint_diff++; else paint_same++; tile_out = 0; if ((paint_same + paint_diff) % 500 == 0) fprintf(stderr, "[check] tiles painted %lu alike, %lu not\n", (unsigned long)paint_same, (unsigned long)paint_diff); }
    return 0;
}
// 4673b0 goes through the 3585 lists from the farthest on: here to the next one with something in it
// A picture of a person or a thing into the list (47dc50 with 4f95a0 and 4608a0): (x, y, bank, number, colour, turned)
static void sprite_add_(CPU *R, void (*orig)(CPU *)) {
    uint32_t t = R->ecx, sp = R->esp, bank = W(sp + 12), id, m = W(sp + 24), r = W(t + 0x20002a); float x = F(sp + 4), y = F(sp + 8);
    if (W(DA(5d5704)) || !r) { orig(R); return; }
    uint32_t no = H(sp + 16), e = W(bank + 4) + no * 36, w = H(e), h = H(e + 2);
    if (!((float)I(t + 0x248052) > x) || !((float)I(t + 0x248056) > y) || (float)I(t + 0x24804a) > (float)w + x || (float)I(t + 0x24804e) > (float)h + y || t + 0x1ff82a < r) { RET(6); return; }
    uint32_t c = 0x11, f = 0, tint = 0xffffffffu;
    if (m & 8) { if (W(DA(5d5708)) != DA(974560)) { c = 0x12; f = 2; } else { c = 0x51; tint = W(DA(5d570c)) << 24 | 0xffffffu; } }
    else if (m & 0x10) { c = 0x51; tint = (0xffffffffu - W(DA(5d570c))) << 24 | 0xffffffu; }
    if (nblank && !W(e + 0x14) && is_blank(e)) { R->eax = 0x5a; RET(6); return; }
    uint32_t a = f ? DA(9a7920) : DA(993080), n;
    if (!(id = W(e + 0x1c)) || !(n = W(a + id * 4 + 0x2014))) { orig(R); return; }       // a picture not used for a while: the game makes its place
    W(n + 0x38) = W(a + 0x1443c);
    W(r) = VT_SPRITE; W(r + 4) = 0; W(r + 0xc) = c; W(r + 0x1c) = 0; W(r + 0x20) = f; W(r + 0x24) = bits(x + F(DA(a68f64))); W(r + 0x28) = bits(y + F(DA(a68f60))); W(r + 0x2c) = bank; H(r + 0x30) = (uint16_t)no; W(r + 0x32) = m;
    W(r + 0x3e) = W(r + 0x42) = 0xbf800000u; W(r + 0x46) = bits((float)w); W(r + 0x4a) = bits((float)h); W(r + 0x4e) = (tint & 0xff000000u) | (W(sp + 20) & 0xffffffu); W(r + 0x52) = 0; W(r + 0x56) = 0;
    if (W(e + 0x14)) ours++; H(t + 0x1c)++; W(t + 0x20002a) = r + 0x5a; R->eax = 0x5a; RET(6);
}
static void counted(CPU *R, void (*orig)(CPU *), void (*mine)(CPU *, void (*)(CPU *))) {
    uint32_t t = R->ecx, r = W(t + 0x20002a), n = H(t + 0x1c), o = ours; if (mine) mine(R, orig); else orig(R);
    if (H(t + 0x1c) == n + 1 && ours == o && W(r) == VT_SPRITE) {      // made by the game: will size_sprite be able to do it? If not (frames of tiled pictures) list_sort asks the game
        uint32_t e = W(W(r + 0x2c) + 4) + H(r + 0x30) * 36; if (!(W(r + 0x20) & 12) && (W(e + 0x14) || is_blank(e))) ours++; else if (nodd < 32) { odd_of[nodd++] = r; ours++; }
    }
}
void sprite_add(CPU *R, void (*orig)(CPU *)) { PROFILE(0xc7) counted(R, orig, sprite_add_); }
// A coarse tile the game makes a place for, while the view turns: the same record as in land_record
void coarse_tile(CPU *R, void (*orig)(CPU *)) { uint32_t t = R->ecx, r = W(t + 0x20002a), n = H(t + 0x1c); orig(R); if (r && H(t + 0x1c) == n + 1 && W(r) == VT_ATLASTRI) ours++; }
void sprite_other(CPU *R, void (*orig)(CPU *)) { counted(R, orig, NULL); }      // the same scaled, turned and so on
// The faces of objects and the land, one record after another without the way through the game's own loop (467411, POPTB_AT).
// What it leaves to the game: other kinds, a record that may be under the cursor, a texture not used yet in this picture.
static inline int face_fast(uint32_t rec) {
    static const uint8_t how[34] = {[1] = 0xff, [3] = 0x10, [4] = 0x12, [7] = 2, [8] = 2, [9] = 2, [22] = 0x40, [32] = 0x12};
    uint32_t style = B(rec + 0x45), id = B(rec + 0x44), fl = style < 34 ? how[style] : 0, r, t; if (H(rec + 0x42) == H(DA(87cace))) return 0; if (!style) return 1; if (fl == 0xff) return 0;
    if (face_key[id] != (fl | 0x100)) {
        uint32_t c = W(DA(5d250c) + id * 4), n = W(c + 0x24); if (!W(c + 4) || !n || W(n + 4) != W(DA(5adda4)) || nmat >= NMAT) return 0;
        int in = W(DA(5d54c8)) != 0; float px = F(c + 0x1c), a = F(in ? DA(5dd324) : DA(5dd328)) * px, d = F(in ? DA(5dd32c) : DA(5dd330)) * px - a, k = F(DA(58f47c));
        mat[pool * NMAT + nmat] = (Mat){W(c + 8), fl, F(c + 12) + a, F(c + 16) + a, (F(c + 20) + d) * k, (F(c + 24) + d) * k}; face_key[id] = fl | 0x100; face_mat[id] = (uint32_t)nmat++; want(W(c + 8));
    }
    if (!(r = new_tri(&t, VT_FACE, 0x20))) return 1;
    uint32_t c = W(rec + 0x16), i = face_mat[id]; H(rec) = (uint16_t)i; W(r + 0xc) = fl | 0x80 | (!(c & 0xff000000u) && (int32_t)c > 32 ? 8 : 0); W(r + 0x18) = mat[pool * NMAT + i].tex; W(r + 0x1c) = rec; W(r + 8) = !(c >> 24) || c >> 24 == 255; return 1;
}
int walk_node(CPU *R, uint32_t esp, uint32_t esi) { PROFILE(0xc8)
    uint32_t rec = W(esp + 0x14), was = 0; if (!lean_now || checking) return 0;
    for (; rec; was = rec, rec = W(rec + 2)) {
        uint32_t kind = B(rec); if (kind == 6) { uint32_t nx = W(rec + 2); if (nx) { AHEAD(nx); AHEAD(nx + 32); } if (!face_fast(rec)) break; }
        else if (kind == 0) { W(esp + 0x14) = rec; if (!land_record(R, esp, esi)) break; }
        else break;
    }
    if (rec) { W(esp + 0x14) = rec; return 0; }
    W(esp + 0x14) = was; return 1;       // its next is none: the list is done
}
int walk_next(CPU *R, uint32_t esp, uint32_t esi) {
    last_rec = 0; uint32_t p = W(esp + 0x150), n = W(esp + 0x30), k = n; while (k > 1 && !W(p)) {
        p -= 4; k--;
        while (k > 8 && (p & 31) == 28) {      // eight empty ones at a time, a whole line of the cache, with the lines after it on their way
            const uint32_t *q = (const uint32_t *)PTR(p - 28); AHEAD(p - 92);
            if (q[0] | q[1] | q[2] | q[3] | q[4] | q[5] | q[6] | q[7]) break;
            p -= 32; k -= 8;
        }
    }
    if (k != n) { W(esp + 0x150) = p; W(esp + 0x30) = k; }
    if ((g_stereo || gl_on) && nseg < NSEG) { segs[nseg].at = H(W(DA(5ce0bc)) + 0x1c); segs[nseg++].k = (uint16_t)((p - DA(75d50c)) / 4); }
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
static const uint16_t *light_v; static uint32_t light_of;
static int shade_find(uint32_t hdr, int32_t k, int turned, uint32_t mat_, int ang, int deformed, int keep) {
    light_v = NULL;    shade_new = shade_try = NULL; int n = SH(hdr + 2), nv = SH(hdr + 4); if (n <= 0 || nv <= 0 || deformed) return 0;
    Shade q; q.hdr = hdr; q.verts = W(hdr + 0x18); q.faces = W(hdr + 0x10); q.k = k; q.n = n; q.turned = turned != 0; q.ang = ang;
    q.sum = W(q.verts) + W(q.verts + (uint32_t)nv * 6 - 4) * 3 + W(q.faces + 0x28) * 5 + W(q.faces + (uint32_t)(n - 1) * 0x3c + 0x28) * 7;
    uint32_t h = hdr * 2654435761u ^ (uint32_t)k * 40503u ^ (uint32_t)ang * 0x9e3779b1u; for (int i = 0; i < 9; i++) { q.m[i] = turned ? I(mat_ + 4 * (uint32_t)i) : 0; h = (h ^ (uint32_t)q.m[i]) * 16777619u; }
    Shade *s = &shades[(h ^ h >> 15) & (NSHADE - 1)];
    if (s->ready && s->hdr == q.hdr && s->verts == q.verts && s->faces == q.faces && s->sum == q.sum && s->k == k && s->n == n && s->turned == q.turned && s->ang == ang && !memcmp(s->m, q.m, sizeof q.m)) {
        shade_hit++; if (checking > 0) { shade_try = s; return 0; }
        if (keep) { light_v = s->v; light_of = q.faces; return 1; }        // object_faces takes it from there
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
    uint32_t obj = W(esp + 0x80); return shade_find(W(esp + 0x14), I(esp + 0x18), (int)W(esp + 0x1c), esp + 0x58, SH(esp + 0x12), (B(obj + 0xc) & 4) && !(B(obj + 0x16) & 0x10), 1);
}
int face_light2(CPU *R, uint32_t esp, uint32_t esi) { PROFILE(0xb8)      // 471c40
    uint32_t obj = W(esp + 0x90); return shade_find(W(esp + 0x28), I(esp + 0x30), (int)W(esp + 0x1c), esp + 0x58, SH(esp + 0x24), B(obj + 0xc) & 4, 0);
}
int face_light_end(CPU *R, uint32_t esp, uint32_t esi) { shade_done(); return 0; }
static void corners_clear(void);
void level_start(CPU *R, void (*orig)(CPU *)) { shades_clear(); corners_clear(); rows_clear(); memset(look_of, 0, sizeof look_of); level.n = 0; memset(level.cell, 0, sizeof level.cell); paint_n = 0; memset(paint_on, 0, sizeof paint_on); nblank = 0; memset(balls, 0, sizeof balls); orig(R); }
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
// Where the points are in the picture, two to a line of the cache, and which corners each face has, four faces to a line: most faces look
// away or are outside, and for those neither the model nor the game's points of 32 bytes are read.
#define NSEEN 1024
typedef struct { float x, y; int32_t z; uint32_t out; } Seen;
static Seen seen[NSEEN] __attribute__((aligned(32)));
typedef struct { uint32_t hdr, faces, first; int n, room; uint16_t *ix; } Corners;
static Corners corners[256];
static void corners_clear(void) { for (int i = 0; i < 256; i++) corners[i].hdr = 0; seen_hdr = 0; }
static const uint16_t *corners_of(uint32_t hdr, uint32_t f, int n) {
    Corners *c = &corners[(hdr >> 2 ^ hdr >> 10) & 255]; if (c->hdr == hdr && c->faces == f && c->n == n && c->first == W(f + 0x28)) return c->ix;
    int nv = SH(hdr + 4); c->hdr = 0; if (nv > NSEEN) return NULL;
    if (c->room < n) { free(c->ix); c->ix = malloc((size_t)n * 8); c->room = c->ix ? n : 0; } if (!c->ix) return NULL;
    uint16_t *q = c->ix; uint32_t g = f; for (int i = 0; i < n; i++, g += 0x3c, q += 4) {
        int quad = B(g + 6) > 3; for (uint32_t k = 0; k < 4; k++) { int v = SH(g + 0x28 + 2 * k); if (k == 3 && !quad) v = 0xffff; else if (v < 0 || v >= nv) return NULL; q[k] = (uint16_t)v; }
    }
    c->hdr = hdr; c->faces = f; c->n = n; c->first = W(f + 0x28); return c->ix;
}
int object_view(CPU *R, uint32_t esp, uint32_t esi) { PROFILE(0xa8)       // through the camera
    Cam c; camera(&c); Edge e = edges(); uint32_t v = VERTS; int n = SH(W(esp + 0x44)); Seen *q = seen; seen_hdr = n <= NSEEN ? W(esp + 0x14) : 0;
    if (!seen_hdr) { for (; n > 0; n--, v += 32) transform(&c, v); return 1; }
    for (; n > 0; n--, v += 32, q++) { AHEAD(v + 64); transform(&c, v); q->x = F(v + 12); q->y = F(v + 16); q->z = I(v + 8); q->out = outside(e, v); }
    return 1;
}
// 475550: the frame around an object in the picture, for the mouse
static inline int32_t near_int(float f) {      // as fistp: to the nearest, the even one of two
    if (!(f < 2147483648.0f && f >= -2147483648.0f)) return INT32_MIN;
#ifdef __arm__
    int32_t i; __asm__("vcvtr.s32.f32 %0, %1" : "=t"(f) : "t"(f)); memcpy(&i, &f, 4); return i;
#else
    return (int32_t)__builtin_rintf(f);
#endif
}
static void frame_of(uint32_t obj, uint32_t hdr) {
    uint32_t r = W(DA(75d508)); if (W(DA(75d504)) <= r) return;
    int n = SH(hdr + 4); int32_t x0 = 0xfffffff, y0 = 0xfffffff, x1 = -1, y1 = -1, z = -1;
    if (n > 0) {
        float a = 1e30f, b = 1e30f, c = -1e30f, d = -1e30f; int32_t far_ = -1;
        if (seen_hdr == hdr) { for (const Seen *q = seen, *end = seen + n; q < end; q++) { float x = q->x, y = q->y; if (x < a) a = x; if (x > c) c = x; if (y < b) b = y; if (y > d) d = y; if (q->z > far_) far_ = q->z; } }
        else for (uint32_t v = VERTS, end = v + (uint32_t)n * 32; v < end; v += 32) { float x = F(v + 12), y = F(v + 16); if (x < a) a = x; if (x > c) c = x; if (y < b) b = y; if (y > d) d = y; if (I(v + 8) > far_) far_ = I(v + 8); }
        int32_t k = near_int(a); if (k < x0) x0 = k; k = near_int(b); if (k < y0) y0 = k; k = near_int(c); if (k > x1) x1 = k; k = near_int(d); if (k > y1) y1 = k; if (far_ > -(1 << 24) && far_ < 1 << 24) z = far_; else z = near_int((float)far_);
    }
    W(DA(75d508)) = r + 0x12; z = (int32_t)((uint32_t)z + 0x7000u); z = z < 0x40 ? 0 : z / 16; if (z > 0xe00) z = 0xe00;
    uint32_t h = DA(75d50c) + (uint32_t)z * 4; W(r + 2) = W(h); W(h) = r; B(r) = 0x15; H(r + 10) = (uint16_t)x0; H(r + 12) = (uint16_t)y0; H(r + 14) = (uint16_t)x1; H(r + 16) = (uint16_t)y1; W(r + 6) = obj;
}
uint32_t thing_ok, thing_bad;
static void thing_said(int bad, const char *what) { if (bad && thing_bad++ < 10) fprintf(stderr, "[check] %s: not alike\n", what); if (!bad && !(++thing_ok % 20000)) fprintf(stderr, "[check] things %lu alike, %lu not\n", (unsigned long)thing_ok, (unsigned long)thing_bad); }
void object_frame(CPU *R, void (*orig)(CPU *)) { PROFILE(0xc9)
    uint32_t r = W(DA(75d508)), obj = ARG(0), hdr = ARG(1), sp = R->esp;
    if (checking > 0 && W(DA(75d504)) > r) {
        uint8_t mine[18]; frame_of(obj, hdr); memcpy(mine, PTR(r), 18); uint32_t h = 0; for (uint32_t k = 0; k <= 0xe00; k++) if (W(DA(75d50c) + k * 4) == r) h = DA(75d50c) + k * 4;
        W(h) = W(r + 2); W(DA(75d508)) = r; orig(R); thing_said(memcmp(mine, PTR(r), 18) || W(h) != r, "frame of an object"); (void)sp; return;
    }
    frame_of(obj, hdr); RET(0);
}
// 46dbe0: one point through the camera, in whole numbers where transform() has fractions; and 46f080: people, trees and all that is one picture
static inline int32_t whole_div(int32_t a, int32_t b) { return (int32_t)((double)a / (double)b); }
static uint32_t point_view(int32_t p[3], float *px, float *py) {
    const uint32_t M = DA(74a354), v = W(DA(afc2f4)); int32_t x = p[0], y = p[1], z = p[2];
#define MM(o) I(M + o)
    int32_t X = (z * MM(0x08) + x * MM(0)) >> 14, Y = (z * MM(0x14) + y * MM(0x10) + x * MM(0x0c)) >> 14, Z = (z * MM(0x20) + y * MM(0x1c) + x * MM(0x18)) >> 14;
#undef MM
    int32_t d = 4 * (Z * Z + X * X), s = I(W(DA(74a350)) + 0x2a), cx = SH(DA(87caa4)), cy = SH(DA(87caa6)), sx = B(v + 0xcf8), sy = B(v + 0xcfc), a, b;
    Y -= (int16_t)(((int64_t)d * I(DA(87ca5c))) >> 32); p[0] = X; p[1] = Y; p[2] = Z;
    a = (s * X) >> ((16 - sx) & 31); b = (Y * s) >> ((16 - sy) & 31); int32_t dz = Z + I(DA(87ca64));
    if (dz > 0) { int32_t q = whole_div((int32_t)(1u << ((B(DA(87ca68)) + 16) & 31)), dz); a = (int32_t)(((int64_t)a * q) >> 16); b = (int32_t)(((int64_t)b * q) >> 16); }
    else { a = -(cx << ((sx + 0x64) & 31)); b = -(cy << ((sy + 0x64) & 31)); }
    *px = (float)((double)F(v + 0xd00) * a + cx); *py = (float)(cy - (double)F(v + 0xd04) * b);
    return bits(*px) > 0x80000000u ? 2 : !((float)SH(DA(87ca90)) > *px) ? 4 : bits(*py) > 0x80000000u ? 8 : !((float)SH(DA(87ca92)) > *py) ? 16 : 0;
}
static void point_mine(uint32_t v) { int32_t p[3] = {I(v), I(v + 4), I(v + 8)}; float x, y; uint32_t o = point_view(p, &x, &y); W(v) = (uint32_t)p[0]; W(v + 4) = (uint32_t)p[1]; W(v + 8) = (uint32_t)p[2]; W(v + 12) = bits(x); W(v + 16) = bits(y); if (o) W(v + 24) |= o; }
void point_transform(CPU *R, void (*orig)(CPU *)) { PROFILE(0xca)
    uint32_t v = ARG(0);
    if (checking > 0) { uint32_t was[7], mine[7]; memcpy(was, PTR(v), 28); point_mine(v); memcpy(mine, PTR(v), 28); memcpy(PTR(v), was, 28); orig(R); thing_said(memcmp(mine, PTR(v), 12) || mine[6] != W(v + 24) || fabsf(flt(mine[3]) - F(v + 12)) > 0.01f || fabsf(flt(mine[4]) - F(v + 16)) > 0.01f, "a point"); return; }
    point_mine(v); RET(0);
}
static int32_t turn_apart(uint16_t a, uint16_t b) { int32_t d = (int32_t)a - b, m = d < 0 ? -d : d; if (m & 0x8000) d = d > 0 ? m - 0x10000 : 0x10000 - m; return d >> 1; }      // the world is round
static void thing_mine(uint32_t o) {
    uint32_t r = W(DA(75d508)), cam = W(DA(74a350)); uint16_t mv[3], at[3]; for (uint32_t i = 0; i < 3; i++) { mv[i] = H(o + 0x43 + 2 * i); at[i] = (uint16_t)(H(o + 0x3d + 2 * i) - mv[i]); }
    if ((B(o + 0x15) & 1) && !(B(DA(89c661)) & 2)) {
        uint32_t dt = W(DA(897981)) - W(o + 0x18); int32_t q = I(DA(5ca850));
        if (dt && q) { dt *= W(DA(5ca84c)); for (int i = 0; i < 3; i++) if (mv[i]) at[i] = (uint16_t)(at[i] + whole_div((int32_t)((uint32_t)(int32_t)(int16_t)mv[i] * dt), q)); }
    }
    W(DA(75d508)) = r + 0xe; int32_t p[3] = {turn_apart(at[0], H(cam + 0x24)), SH(o + 0x1c) + (int16_t)at[2], turn_apart(at[1], H(cam + 0x26))}; float x, y; point_view(p, &x, &y);
    if (bits(y) > 0x80000000u || sprite_out(bits(x), bits(y), o)) return;
    int32_t k = p[2] + 0x7000 + (B(o + 0x15) & 4 ? (int8_t)B(o + 0x3b) * 16 : -0x12c); k = k < 0x40 ? 0 : k / 16; if (k > 0xe00) k = 0xe00;
    uint32_t h = DA(75d50c) + (uint32_t)k * 4; W(r + 2) = W(h); W(h) = r; B(r) = B(o + 0x35) & 0x40 ? 0x1a : B(DA(87cae6));
    H(r + 10) = (uint16_t)(int32_t)x; H(r + 12) = (uint16_t)(int32_t)y; W(r + 6) = o;
    if (B(o + 0x2a) == 6 && B(o + 0x2b) == 2) { H(o + 0x68) = (uint16_t)(int32_t)(x + (float)SH(DA(87ca8c))); H(o + 0x6a) = (uint16_t)(int32_t)(y + (float)SH(DA(87ca8e))); }
}
void thing_add(CPU *R, void (*orig)(CPU *)) { PROFILE(0xcb)
    uint32_t o = ARG(1), r = W(DA(75d508));
    if (checking > 0) {
        uint8_t mine[14], old[14]; memcpy(old, PTR(r), 14); memset(PTR(r), 0, 14); thing_mine(o); memcpy(mine, PTR(r), 14); if (mine[0]) for (uint32_t k = 0; k <= 0xe00; k++) if (W(DA(75d50c) + k * 4) == r) W(DA(75d50c) + k * 4) = W(r + 2);
        memset(PTR(r), 0, 14); W(DA(75d508)) = r; orig(R); int near_ = abs((int16_t)(mine[10] | mine[11] << 8) - SH(r + 10)) <= 1 && abs((int16_t)(mine[12] | mine[13] << 8) - SH(r + 12)) <= 1;
        if ((memcmp(mine, PTR(r), 10) || !near_) && thing_bad < 10) { fprintf(stderr, "[check] mine"); for (int i = 0; i < 14; i++) fprintf(stderr, " %02x", mine[i]); fprintf(stderr, ", the game's"); for (uint32_t i = 0; i < 14; i++) fprintf(stderr, " %02x", B(r + i)); fprintf(stderr, "\n"); }
        thing_said(memcmp(mine, PTR(r), 10) || !near_, "a thing"); return;
    }
    thing_mine(o); RET(0);
}
static int faces_quick(CPU *R, uint32_t esp) { PROFILE(0xd3)
    uint32_t hdr = W(esp + 0x14), obj = W(esp + 0x80), f0 = W(hdr + 0x10), id = W(esp + 0x48), marked = W(esp + 0x4c); int n = SH(hdr + 2), any = 0; if (n <= 0) return 0;
    const uint16_t *ix = corners_of(hdr, f0, n), *light = light_of == f0 ? light_v : NULL; if (!ix) return -1;
    int special = B(hdr) & 1; int32_t low = (int8_t)B(hdr + 6); uint32_t team = (uint32_t)(int32_t)(int8_t)(B(obj + 0x2a) == 2 && (B(obj + 0x9c) & 1) ? B(obj + 0xaa) : B(obj + 0x2f)), mark = B(DA(897987)) ? 0xffffffffu : 0xffc8c8c8u;
    static uint16_t list[513]; static const uint32_t way[2][3] = {{0, 1, 2}, {0, 2, 3}};
    for (int from = 0; from < n; ) {
        int m = 0, i = from, to = from + 256 < n ? from + 256 : n;
        for (const uint16_t *q = ix + 4 * from; i < to; i++, q += 4) {      // which are to be seen
            const Seen *a = &seen[q[0]], *b = &seen[q[1]], *c = &seen[q[2]]; uint32_t ac = a->out & c->out; float x = c->x - a->x, y = c->y - a->y; int was = m;
            if (!(ac & b->out) && (c->y - b->y) * (b->x - a->x) - (c->x - b->x) * (b->y - a->y) > 0) list[m++] = (uint16_t)(i * 2);
            if (q[3] != 0xffff) { const Seen *d = &seen[q[3]]; if (!(ac & d->out) && (d->y - c->y) * x - (d->x - c->x) * y > 0) list[m++] = (uint16_t)(i * 2 + 1); }
            if (m != was && was < 2) { uint32_t f = f0 + (uint32_t)i * 0x3c; AHEAD(f); AHEAD(f + 32); }
        }
        any |= m; for (int k = 0; k < m; k++) {
            if (k + 2 < m) { uint32_t g = f0 + (uint32_t)(list[k + 2] >> 1) * 0x3c; AHEAD(g); AHEAD(g + 32); }
            uint32_t no = list[k] >> 1, f = f0 + no * 0x3c; const uint32_t *w = way[list[k] & 1]; const uint16_t *q = ix + 4 * no;
            uint32_t col = marked ? mark : B(DA(89bc8e) + (uint32_t)(int32_t)(int16_t)(light ? light[no] : H(f))); int32_t bias = -(low + (int8_t)B(f + 0x3a));
            uint32_t v[4]; for (int j = 0; j < 4; j++) v[j] = VERTS + (uint32_t)(j == 3 && q[3] == 0xffff ? SH(f + 0x2e) : q[j]) * 32;
            if (special && (B(DA(5aa218) + (uint32_t)SH(f + 2)) & 1)) {      // in the colours of its tribe
                for (uint32_t j = 0; j < 4; j++) W(esp + 0x34 + 4 * j) = v[j];
                uint32_t sp = R->esp; R->esp = esp; guest_call(R, DA(471a80), 9, f, esp + 0x34, (uint32_t)bias, col, w[0], w[1], w[2], team, id); R->esp = sp;
            } else { uint32_t p[3] = {v[w[0]], v[w[1]], v[w[2]]}; add_face(f, p, bias, col, w, id); }
        }
        from = to;
    }
    return any != 0;
}
int object_faces(CPU *R, uint32_t esp, uint32_t esi) { PROFILE(0xa9)
    if (seen_hdr == W(esp + 0x14) && checking <= 0) { int k = faces_quick(R, esp); if (k >= 0) { if (!k) object_none++; object_cut_check = 0; light_v = NULL; return 1; } }
    static uint8_t *cmp; static uint32_t cmp_n; cmp_n = 0;
    if (checking > 0 && seen_hdr == W(esp + 0x14) && !(B(seen_hdr) & 1) && (cmp || (cmp = malloc(80000)))) {
        uint32_t r = W(DA(75d508)), lists = DA(75d50c); memcpy(cmp, PTR(lists), 0x3804); if (faces_quick(R, esp) >= 0) { cmp_n = W(DA(75d508)) - r; if (cmp_n > 60000) cmp_n = 0; memcpy(cmp + 0x4000, PTR(r), cmp_n); } else thing_said(1, "corners");
        memcpy(PTR(lists), cmp, 0x3804); W(DA(75d508)) = r;
    }
    uint32_t cmp_r = W(DA(75d508));
    if (light_v && light_of == W(W(esp + 0x14) + 0x10)) { uint32_t g = light_of; for (int k = 0; k < SH(W(esp + 0x14) + 2); k++, g += 0x3c) H(g) = light_v[k]; } light_v = NULL;
    uint32_t hdr = W(esp + 0x14), obj = W(esp + 0x80), f = W(hdr + 0x10), id = W(esp + 0x48), marked = W(esp + 0x4c); int special = B(hdr) & 1; Edge e = edges();
    uint32_t team = (uint32_t)(int32_t)(int8_t)(B(obj + 0x2a) == 2 && (B(obj + 0x9c) & 1) ? B(obj + 0xaa) : B(obj + 0x2f));
    int any = 0; static const uint32_t ix[2][3] = {{0, 1, 2}, {0, 2, 3}};
    for (int n = SH(hdr + 2); n > 0; n--, f += 0x3c) {
        AHEAD(f + 0x78); AHEAD(f + 0x98);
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
    if (cmp_n || (checking > 0 && cmp && !(B(hdr) & 1) && W(DA(75d508)) != cmp_r)) {
        int bad = W(DA(75d508)) - cmp_r != cmp_n; for (uint32_t k = 0; !bad && k < cmp_n; k += 0x46) bad = memcmp(cmp + 0x4000 + k + 1, PTR(cmp_r + k + 1), 0x41) || memcmp(cmp + 0x4000 + k + 0x42, PTR(cmp_r + k + 0x42), 4); thing_said(bad, "the faces of an object");
    }
    object_cut_check = 0; return 1;
}
#endif
