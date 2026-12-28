// Direct3D 5 (IDirect3D2 / IDirect3DDevice2) for the D3DPopTB.exe build.
#include "ddraw.h"
#include "gpu.h"
#ifdef POPTB_D3D
#include "gpu3ds.h"
void surf_release(uint32_t o);
#endif

static uint32_t vt_d3d, vt_dev, vt_vp, vt_tex, vt_mat;
static uint32_t d3d_obj;
static void build_vtables(void);

COMFN(d3d_QueryInterface, 2) { wr32(ARG(2), THIS); wr32(THIS + 4, rd32(THIS + 4) + 1); return 0; }

// D3DDEVICEDESC (DirectX 6 size 0xfc) of a typical 1998 HAL card: TL vertices, z-buffer, all blend modes
static void fill_hal_desc(uint32_t d, uint32_t size) {
    memset(PTR(d), 0, size);
    wr32(d, size);
    wr32(d + 0x04, 0x7ff);                 // D3DDD_* all fields valid
    wr32(d + 0x08, 2);                     // D3DCOLOR_RGB
    wr32(d + 0x0c, 0x80ef1);               // FLOATTLVERTEX | *SYSTEMMEMORY | TEXTUREVIDEOMEMORY | DRAWPRIMTLVERTEX | CANRENDERAFTERFLIP | HWRASTERIZATION
    wr32(d + 0x10, 8); wr32(d + 0x14, 1);  // transform caps: CLIP
    wr32(d + 0x18, 1);
    wr32(d + 0x1c, 16);
    for (uint32_t pc = d + 0x2c; pc <= d + 0x64; pc += 0x38) {
        wr32(pc + 0x00, 0x38);
        wr32(pc + 0x04, 0x72);             // MASKZ | CULLNONE | CULLCW | CULLCCW
        wr32(pc + 0x08, 0x1b1);            // DITHER | ZTEST | SUBPIXEL | FOGVERTEX | FOGTABLE
        wr32(pc + 0x0c, 0xff);             // all z compare functions
        wr32(pc + 0x10, 0x1fff); wr32(pc + 0x14, 0x1fff);
        wr32(pc + 0x18, 0xff);
        wr32(pc + 0x1c, 0xfffff);          // flat/gouraud colour, specular, alpha, fog
        wr32(pc + 0x20, 0x8f);             // PERSPECTIVE | POW2 | ALPHA | TRANSPARENCY | ALPHAPALETTE
        wr32(pc + 0x24, 0x3f);             // NEAREST..LINEARMIPLINEAR
        wr32(pc + 0x28, 0xff);             // DECAL..ADD
        wr32(pc + 0x2c, 0x7);              // WRAP | MIRROR | CLAMP
    }
    wr32(d + 0x9c, 0x500);                 // render: DDBD_16 | DDBD_32
    wr32(d + 0xa0, 0x700);                 // z: DDBD_16 | DDBD_24 | DDBD_32
    wr32(d + 0xa8, 65535);
    if (size < 0xcc) return;
    wr32(d + 0xac, 1); wr32(d + 0xb0, 1); wr32(d + 0xb4, 2048); wr32(d + 0xb8, 2048);
}
static const uint8_t HAL_GUID[16] = {0xe0, 0x3d, 0xe6, 0x84, 0xaa, 0x46, 0xcf, 0x11, 0x81, 0x6f, 0x00, 0x00, 0xc0, 0x20, 0x15, 0x6e};

COMFN(d3d_FindDevice, 2) {
    uint32_t res = ARG(2);
    uint32_t size = rd32(res);
    uint32_t dsz = (size - 0x14) / 2;
    memset(PTR(res + 4), 0, size - 4);
    memcpy(PTR(res + 4), HAL_GUID, 16);
    fill_hal_desc(res + 0x14, dsz);
    wr32(res + 0x14 + dsz, dsz);           // software description left empty: hardware only
    LOG("IDirect3D2::FindDevice flags=%x -> HAL", rd32(ARG(1) + 4));
    return 0;
}

typedef struct Device { uint32_t obj, target, viewport; uint32_t rs[256]; int in_scene; } Device;
// D3D5 render-state defaults for the states the draw path reads
static const uint8_t rs_defaults[][2] = {{3, 1}, {9, 2}, {14, 1}, {17, 1}, {18, 1}, {19, 2}, {20, 1}, {21, 2},
    {22, 3}, {23, 4}, {25, 8}, {29, 1}};
typedef struct Viewport { uint32_t obj; int x, y, w, h; float minz, maxz; uint32_t background; } Viewport;
typedef struct Material { uint32_t obj; float diffuse[4]; } Material;
typedef struct Texture { uint32_t obj, surf; } Texture;
static Device *dev;

COMFN(d3d_CreateDevice, 3) {
    Device *d = calloc(1, sizeof *d);
    d->obj = com_new("IDirect3DDevice2", vt_dev, 0, d);
    d->target = ARG(2);
    for (size_t i = 0; i < sizeof rs_defaults / sizeof rs_defaults[0]; i++) d->rs[rs_defaults[i][0]] = rs_defaults[i][1];
    dev = d;
    LOG("IDirect3D2::CreateDevice target=%x -> %x", d->target, d->obj);
    wr32(ARG(3), d->obj);
    return 0;
}
COMFN(d3d_CreateViewport, 2) {
    Viewport *v = calloc(1, sizeof *v);
    v->obj = com_new("IDirect3DViewport2", vt_vp, 0, v);
    wr32(ARG(1), v->obj);
    return 0;
}
COMFN(d3d_CreateMaterial, 2) {
    Material *m = calloc(1, sizeof *m);
    m->obj = com_new("IDirect3DMaterial2", vt_mat, 0, m);
    wr32(ARG(1), m->obj);
    return 0;
}

COMFN(dev_GetCaps, 2) { fill_hal_desc(ARG(1), rd32(ARG(1))); if (ARG(2)) { uint32_t n = rd32(ARG(2)); memset(PTR(ARG(2)), 0, n); wr32(ARG(2), n); } return 0; }
COMFN(dev_AddViewport, 1) { return 0; }
COMFN(dev_DeleteViewport, 1) { return 0; }
COMFN(dev_SetCurrentViewport, 1) { dev->viewport = ARG(1); return 0; }
COMFN(dev_GetCurrentViewport, 1) { wr32(ARG(1), dev->viewport); return dev->viewport ? 0 : 0x88760000 + 0x3e8; }
COMFN(dev_GetDirect3D, 1) { wr32(ARG(1), d3d_create()); return 0; }
COMFN(dev_SetRenderTarget, 2) { dev->target = ARG(1); return 0; }
COMFN(dev_GetRenderTarget, 1) { wr32(ARG(1), dev->target); return 0; }
// The CPU draws 2D over the 3D image after EndScene, so every scene is read back into the guest render target.
// shadow keeps what was written there: at Flip, pixels that still match it show the high-resolution image.
static uint16_t *shadow;
static uint32_t shadow_mem;
static int shadow_w, shadow_h;

COMFN(dev_BeginScene, 0) {
    Surf *t = com_native(dev->target);
    dev->in_scene = 1;
    gpu_begin_scene(t->w, t->h, (const uint16_t *)PTR(t->mem), t->pitch);
    return 0;
}
#ifdef POPTB_D3D
// 3DS: nothing is read back. What the CPU draws from here on lies over the scene; KEY16 marks the empty places.
COMFN(dev_EndScene, 0) {
    Surf *t = com_native(dev->target); dev->in_scene = 0;
    gpu_end_scene(NULL, 0); uint32_t *p = (uint32_t *)PTR(t->mem); int n = t->pitch * t->h / 16;
#ifdef __arm__
    if (t->w == 400) for (int y = t->h; y--; p += (t->pitch - 800) / 4) {       // 25 times 32 bytes a row; the rest of it is never shown
        register uint32_t a __asm__("r4") = KEY16 | KEY16 << 16, b __asm__("r5") = a, c __asm__("r6") = a, d __asm__("r8") = a; int k = 25; n = 0;
        __asm__ volatile("1: stmia %0!, {r4, r5, r6, r8}\n stmia %0!, {r4, r5, r6, r8}\n subs %1, %1, #1\n bne 1b" : "+r"(p), "+r"(k) : "r"(a), "r"(b), "r"(c), "r"(d) : "cc", "memory"); }
    if (n >= 2) { register uint32_t a __asm__("r4") = KEY16 | KEY16 << 16, b __asm__("r5") = a, c __asm__("r6") = a, d __asm__("r8") = a; int k = n / 2; n &= 1;   // 32 bytes at a time
        __asm__ volatile("1: stmia %0!, {r4, r5, r6, r8}\n stmia %0!, {r4, r5, r6, r8}\n subs %1, %1, #1\n bne 1b" : "+r"(p), "+r"(k) : "r"(a), "r"(b), "r"(c), "r"(d) : "cc", "memory"); }
#endif
    for (; n--; p += 4) p[0] = p[1] = p[2] = p[3] = KEY16 | KEY16 << 16;
    return 0;
}
int d3d_present(const Surf *s) { void plat_present_gpu(uint16_t *pix, int w, int h, int pitch); if (!s->fixed) return 0; plat_present_gpu((uint16_t *)PTR(s->mem), s->w, s->h, s->pitch); return 1; }
#else
COMFN(dev_EndScene, 0) {
    Surf *t = com_native(dev->target);
    dev->in_scene = 0;
    gpu_end_scene((uint16_t *)PTR(t->mem), t->pitch);
    if (shadow_w != t->w || shadow_h != t->h) {
        free(shadow);
        shadow = malloc((size_t)t->w * t->h * 2);
        shadow_w = t->w; shadow_h = t->h;
    }
    for (int y = 0; y < t->h; y++) memcpy(shadow + (size_t)y * t->w, PTR(t->mem + y * t->pitch), (size_t)t->w * 2);
    shadow_mem = t->mem;
    t->gen++;
    return 0;
}

int d3d_present(const Surf *s) {
    if (!shadow || s->mem != shadow_mem || s->w != shadow_w || s->h != shadow_h) return 0;
    static uint8_t *mask;
    static size_t mask_n;
    size_t n = (size_t)s->w * s->h;
    if (mask_n < n) { free(mask); mask = malloc(n); mask_n = n; }
    for (int y = 0; y < s->h; y++) {
        const uint16_t *g = (const uint16_t *)PTR(s->mem + y * s->pitch), *r = shadow + (size_t)y * s->w;
        for (int x = 0; x < s->w; x++) mask[(size_t)y * s->w + x] = g[x] != r[x];
    }
    plat_present_hybrid((const uint16_t *)PTR(s->mem), s->w, s->h, s->pitch, mask);
    return 1;
}
#endif
COMFN(dev_GetRenderState, 2) { wr32(ARG(2), dev->rs[ARG(1) & 255]); return 0; }
COMFN(dev_SetRenderState, 2) {
    uint32_t st = ARG(1), v = ARG(2);
    if (rt_verbose > 1 && dev->rs[st & 255] != v) LOG("SetRenderState %u = %x", st, v);
    dev->rs[st & 255] = v;
    return 0;
}
COMFN(dev_GetLightState, 2) { wr32(ARG(2), 0); return 0; }
COMFN(dev_SetLightState, 2) { return 0; }
// Converts a texture surface to RGBA8 (R in the low byte) from its pixel format masks or palette.
static uint32_t channel(uint32_t v, uint32_t mask) {
    if (!mask) return 255;
    int sh = __builtin_ctz(mask);
    uint32_t max = mask >> sh;
    return (((v & mask) >> sh) * 255 + max / 2) / max;
}
#ifdef POPTB_D3D
static void upload_texture(Surf *s) {
    s->tex_gen = s->gen; if (!s->mem) return;
    int f = s->bpp != 16 ? -1 : s->mask[1] == 0x07e0 ? TEX_565 : s->mask[1] == 0x03e0 ? TEX_1555 : s->mask[1] == 0x00f0 ? TEX_4444 : -1;
    static int said; if (f < 0) { if (!said++) fprintf(stderr, "[gpu] texture of %d bits, mask %lx\n", s->bpp, (unsigned long)s->mask[1]); return; }
    s->gtex = gpu_tex(s->gtex, s->w, s->h, f, (const uint16_t *)PTR(s->mem), s->pitch);
#ifdef SORTLOG
    if (!s->gtex) { static int said; if (said++ < 6) fprintf(stderr, "[sort] nothing came of a texture %d x %d, kind %d, on the second core %d\n", s->w, s->h, f, gpu_on_worker()); }
#endif
    if (!s->gtex) s->tex_gen = s->gen - 1;      // no memory just now (a level is being read): it was white for good then, so again with the next picture
}
#else
static void upload_texture(Surf *s) {
    uint32_t *rgba = malloc((size_t)s->w * s->h * 4);
    Pal *p = s->bpp == 8 && s->pal ? com_native(s->pal) : NULL;
    for (int y = 0; y < s->h; y++) {
        uint32_t row = s->mem + y * s->pitch, *d = rgba + (size_t)y * s->w;
        for (int x = 0; x < s->w; x++) {
            if (s->bpp == 8) {
                uint32_t c = p ? p->rgb[rd8(row + x)] : rd8(row + x) * 0x010101u;
                d[x] = 0xff000000u | (c & 0xff) << 16 | (c & 0xff00) | (c >> 16 & 0xff);
                continue;
            }
            uint32_t v = s->bpp == 16 ? rd16(row + 2 * x) : rd32(row + 4 * x);
            d[x] = channel(v, s->mask[0]) | channel(v, s->mask[1]) << 8 | channel(v, s->mask[2]) << 16 | channel(v, s->mask[3]) << 24;
        }
    }
    const uint32_t *levels[1] = {rgba};
    gpu_texture_upload(s->obj, s->w, s->h, 1, levels);
    free(rgba);
    s->tex_gen = s->gen;
}

#endif
static int prim_of(uint32_t type) { return type == 1 ? GPU_POINTS : type == 4 ? GPU_TRIANGLES : -1; }
static void state_of(GpuState *out, int prim, const uint32_t *rs) {
    Surf *tex = rs[1] ? com_native(rs[1]) : NULL;
#ifdef POPTB_D3D
    if (tex && tex->tex_gen != tex->gen) { if (gpu_on_worker()) gpu_odd[2]++; else upload_texture(tex); }     // the game is a picture ahead: that change is for the next one
#else
    if (tex && tex->tex_gen != tex->gen) upload_texture(tex);
#endif
    memset(out, 0, sizeof *out); *out = (GpuState){
#ifdef POPTB_D3D
        .tex = tex ? (uint32_t)(uintptr_t)tex->gtex : 0,
#else
        .tex = tex ? tex->obj : 0,
#endif
        .prim = (uint8_t)prim,
        .zenable = rs[7] != 0, .zwrite = rs[14] != 0, .zfunc = rs[23],
        .blend = rs[27] != 0, .srcblend = rs[19], .dstblend = rs[20],
        .alphatest = rs[15] != 0, .alphafunc = rs[25], .alpharef = rs[24] & 255,
        .mapblend = rs[21], .specular = rs[29] != 0, .flat = rs[9] == 1,
        .mag_linear = rs[17] == 2, .min_linear = rs[18] == 2 || rs[18] >= 5,
        .clamp = rs[3] == 3, .cull = rs[22],
    };
}
#ifdef POPTB_D3D
// The tip under the cursor of the planets' map (FUN_0047ea90 of D3DPopTB.exe): its letters go into the list of little pictures like
// all others. Here is noted which ones they were, and draw() makes them as big as the name of the mission.
static struct { int x, y, nx, ny; } tip[96]; static int tips;
void planet_tip(CPU *R, void (*orig)(CPU *)) {
    uint32_t n0 = rd32(0x819c294u); orig(R); uint32_t n1 = rd32(0x819c294u); tips = 0;
    if (n1 <= n0 || n1 - n0 > 96) return;
    int lo = 9999, hi = -9999; for (uint32_t i = n0; i < n1; i++) { int x = (int)rd32(0x825b5c8u + 20 * i); if (x < lo) lo = x; if (x > hi) hi = x; }
    int w = (int)((float)(hi + 8 - lo) * 1.6f), left = (lo + hi + 8 - w) / 2; if (left > 634 - w) left = 634 - w; if (left < 4) left = 4;
    for (uint32_t i = n0; i < n1; i++) {
        int x = (int)rd32(0x825b5c8u + 20 * i), y = (int)rd32(0x825b5ccu + 20 * i);
        tip[tips].x = x; tip[tips].y = y; tip[tips].nx = left + (int)((float)(x - lo) * 1.6f + .5f); tip[tips++].ny = y > 390 ? 398 : (y - 12) & ~1;       // clear of the bar
    }
}
#endif
static void draw(uint32_t type, uint32_t vtype, uint32_t verts, uint32_t nv, uint32_t idx, uint32_t ni) {
    int prim = prim_of(type);
    if (prim < 0 || vtype != 3) {
        static int warned;
        if (!warned++) WARN("Direct3D: unsupported primitive %u / vertex type %u", type, vtype);
        return;
    }
    GpuState st; state_of(&st, prim, dev->rs);
#ifdef POPTB_D3D
    // The cards of 1998 had 16 bits of depth: two depths closer than 1/65536 were one, and the later drawing won. With the 24 bits
    // here the balls of the missions (z 0.00001) went behind the bar of the planets' map (z 0).
    if (verts - 0x7c00000u >= 0x59e300u && verts - 0x7c00000u < 0x59e380u) st.mag_linear = st.min_linear = st.clamp = 1;       // the bar
    if (nv <= 4) {
        GpuVertex q[4]; memcpy(q, PTR(verts), nv * sizeof *q); int near = 0;
        for (uint32_t i = 0; i < nv; i++) if (q[i].z > 0 && q[i].z < 1.0f / 65536) { q[i].z = 0; near = 1; }
        // The planets' map is 640x480 on a screen of 400x240 points: with every other point left out its letters could not be read.
        // Their little pictures are drawn point for point: a texel is 1.6 across and 2 down.
        uint32_t v0 = verts - 0x7c00000u; float w = q[2].x - q[0].x, h = q[2].y - q[0].y;
        if (tips && nv == 4 && v0 == 0x59c298u) for (int k = 0; k < tips; k++) if (q[0].x == (float)tip[k].x && q[0].y == (float)tip[k].y) {
            float x0 = q[0].x, y0 = q[0].y; for (int i = 0; i < 4; i++) { q[i].x = (float)tip[k].nx + (q[i].x - x0) * 1.6f; q[i].y = (float)tip[k].ny + (q[i].y - y0) * 2; }
            tip[k] = tip[--tips]; gpu_draw(&st, q, 4, idx ? (const uint16_t *)PTR(idx) : NULL, (int)ni); return;
        }
        if (near && nv == 4 && v0 == 0x59c298u) {
            float x0 = q[0].x, y0 = q[0].y, nx = x0, ny = y0; int on = 0;
            if (y0 == 400 && h < 24) { nx = 320 + (x0 - 320) * 1.6f; ny = 418 - 2 * 19; on = 1; }       // the name of the mission, centred by the game
            else if (y0 > 420 && w <= 21 && h <= 21 && !(x0 > 400 && x0 < 450)) {    // a ball; the middle of what can be seen of it goes to the middle of its hole. Not those in columns: no room
                float cx = w == 10 ? 4.5f : w / 2, cy = w == 10 ? 5 : w == 13 ? 6.5f : 9.5f, down = w == 10 ? 2 : 1;
                nx = 1.6f * (float)(int)((x0 + cx - cx * 1.6f) / 1.6f + .5f); ny = 2 * (float)(int)((y0 + cy - down - cy * 2) / 2 + .5f); on = 1;
            }
            if (on) for (int i = 0; i < 4; i++) { q[i].x = nx + (q[i].x - x0) * 1.6f; q[i].y = ny + (q[i].y - y0) * 2; }
            else st.mag_linear = st.min_linear = 1;
        }
        if (near) { gpu_draw(&st, q, (int)nv, idx ? (const uint16_t *)PTR(idx) : NULL, (int)ni); return; }
    }
#endif
    gpu_draw(&st, (const GpuVertex *)PTR(verts), (int)nv, idx ? (const uint16_t *)PTR(idx) : NULL, (int)ni);
}
#ifdef POPTB_D3D
// drawlist.c: the flags of the game's own list -> render states, as FUN_0047d6f0 of D3DPopTB.exe sets them
static uint32_t list_rs[256];       // the second core draws the list, the game goes on with its own states
static void list_state(uint32_t *rs, uint32_t f, uint32_t tex) {
    uint32_t cfg = rd32(0x86fc2f4u);
    rs[15] = (f & 2) != 0; rs[24] = f & 2 ? 0x7f : 0; rs[41] = (f & 4) != 0; rs[9] = f & 0x10 ? 1 : 2; rs[29] = (f & 8) != 0;
    if (rd32(cfg + 0x640) != 1) rs[17] = rs[18] = f & 0x20 ? 1 : 2;
    if (rd32(cfg + 0xd08)) rs[21] = f & 0x40 ? 4 : 2;
    rs[3] = f & 0x80 ? 1 : 3; rs[20] = f & 0x200 ? 2 : 6; rs[1] = tex ? rd32(tex + 0x40) : 0;
}
static uint32_t last_f = ~0u; static void d3d_batch_reset(void) { last_f = ~0u; }
int gpu_retex(void *t);
// A tile of the landscape: its texture's place in the common sheets. -1: it stays a texture of its own
int gpu_cell_known(void *cell, void *owner);
int d3d_cell_known(uint32_t tex) { uint32_t h = tex ? rd32(tex + 0x40) : 0; Surf *s = h ? com_native(h) : NULL; return s && s->mem && s->cell_gen == s->gen && gpu_cell_known(s->cell, s); }      // d3d_cell would change nothing
int d3d_cell(uint32_t tex, float *uv) {
    uint32_t h = tex ? rd32(tex + 0x40) : 0; Surf *s = h ? com_native(h) : NULL; if (!s || !s->mem) return -1;
    int f = s->bpp != 16 ? -1 : s->mask[1] == 0x07e0 ? TEX_565 : s->mask[1] == 0x03e0 ? TEX_1555 : s->mask[1] == 0x00f0 ? TEX_4444 : -1; if (f < 0) return -1;
    int n = gpu_cell(&s->cell, s, s->cell_gen != s->gen, s->w, s->h, f, (const uint16_t *)PTR(s->mem), s->pitch, uv); if (n >= 0) s->cell_gen = s->gen; return n;
}
void d3d_batch_sheet(uint32_t f, int n) { list_state(list_rs, f, 0); list_rs[27] = 0; list_rs[14] = 1; GpuState st; state_of(&st, GPU_TRIANGLES, list_rs); d3d_batch_reset(); gpu_sheet(n, &st); }
// translucent 2: a picture with holes, no half tones: blended for its edges, but it writes its depth, so the order does not matter
void d3d_batch(uint32_t f, uint32_t tex, int translucent) {
    uint32_t k = f << 2 | (uint32_t)translucent;
    if (k == last_f && tex) { uint32_t h = rd32(tex + 0x40); Surf *s = h ? com_native(h) : NULL; if (s && s->tex_gen == s->gen && gpu_retex(s->gtex)) { list_rs[1] = h; return; } }
    last_f = k;
    list_state(list_rs, f, tex); list_rs[27] = translucent != 0; list_rs[14] = translucent != 1; uint32_t func = list_rs[25];
    if (translucent == 2) { if (!list_rs[15]) list_rs[24] = 0x50; list_rs[15] = 1; list_rs[25] = 5; }
    GpuState st; state_of(&st, GPU_TRIANGLES, list_rs); gpu_batch(&st); list_rs[25] = func;
}
void d3d_forget(uint32_t surf) { if (dev && dev->rs[1] == surf) dev->rs[1] = 0; if (list_rs[1] == surf) list_rs[1] = 0; }
void d3d_list_begin2(void) { last_f = ~0u; }
static uint32_t list_kept[2][256];      // the states of a list that waits for the second core while it still draws the one before
void d3d_list_keep(int k) { memcpy(list_kept[k], dev->rs, sizeof list_rs); list_state(dev->rs, 0, 0); dev->rs[27] = dev->rs[14] = 0; }
void d3d_list_use(int k) { last_f = ~0u; memcpy(list_rs, list_kept[k], sizeof list_rs); }
void d3d_list_begin(void) { last_f = ~0u; memcpy(list_rs, dev->rs, sizeof list_rs); list_state(dev->rs, 0, 0); dev->rs[27] = dev->rs[14] = 0; }
// A texture's memory for the hand-written loops: what Lock and Unlock come to, without the way there. 0: not one of 16 bits
uint8_t *d3d_pixels(uint32_t surf, int *pitch, int *w, int *h, uint32_t *alpha) {
    Surf *s = surf ? com_native(surf) : NULL; if (!s || !s->mem || s->bpp != 16 || s->primary || s->fixed || !(s->caps & 0x1000)) return NULL;
    *pitch = s->pitch; *w = s->w; *h = s->h; *alpha = s->mask[3]; s->gen++; return (uint8_t *)PTR(s->mem);
}
#ifdef ATLASLOG
void d3d_alpha_of(uint32_t tex, uint32_t *o) {     // none, a little, half, a lot, all; the size; the mask
    uint32_t h = rd32(tex + 0x40); Surf *s = h ? com_native(h) : NULL; memset(o, 0, 32); if (!s || s->bpp != 16) return; uint32_t m = s->mask[3]; o[5] = (uint32_t)s->w; o[6] = m; if (!m) return;
    for (int y = 0; y < s->h; y++) for (int x = 0; x < s->w; x++) { uint32_t v = *(uint16_t *)PTR(s->mem + y * s->pitch + 2 * x) & m, a = v * 15 / m; o[!a ? 0 : a < 6 ? 1 : a < 11 ? 2 : a < 15 ? 3 : 4]++; }
}
#endif
#if defined(BENCH) || defined(SORTLOG)
int d3d_fresh(uint32_t tex) {
    uint32_t h = rd32(tex + 0x40); Surf *s = h ? com_native(h) : NULL; int ok = s && s->tex_gen == s->gen && s->gtex; static int said;
    if (!ok && said++ < 12) fprintf(stderr, "[sort] texture %lx not ready: surface %lx, %d x %d, change %lu, made of %lu, memory %lx, GPU %p\n", (unsigned long)tex, (unsigned long)h, s ? s->w : 0, s ? s->h : 0, s ? (unsigned long)s->gen : 0, s ? (unsigned long)s->tex_gen : 0, s ? (unsigned long)s->mem : 0, s ? (void *)s->gtex : NULL);
    return ok;
}
#endif
void d3d_touch(uint32_t tex) { uint32_t h = rd32(tex + 0x40); Surf *s = h ? com_native(h) : NULL; if (s && s->tex_gen != s->gen) upload_texture(s); }
#endif
COMFN(dev_DrawPrimitive, 5) { draw(ARG(1), ARG(2), ARG(3), ARG(4), 0, 0); return 0; }
COMFN(dev_DrawIndexedPrimitive, 7) { draw(ARG(1), ARG(2), ARG(3), ARG(4), ARG(5), ARG(6)); return 0; }

// DDSURFACEDESC.ddpfPixelFormat for each texture format offered to the game
typedef struct TexFormat { uint32_t flags, bits, r, g, b, a; } TexFormat;
static const TexFormat tex_formats[] = {
    {0x40, 16, 0xf800, 0x07e0, 0x001f, 0},          // RGB565
    {0x41, 16, 0x7c00, 0x03e0, 0x001f, 0x8000},     // ARGB1555
    {0x41, 16, 0x0f00, 0x00f0, 0x000f, 0xf000},     // ARGB4444
    {0x60, 8, 0, 0, 0, 0},                          // 8-bit palettized
};
COMFN(dev_EnumTextureFormats, 2) {
    uint32_t d = gmalloc(108);
    for (size_t i = 0; i < sizeof tex_formats / sizeof tex_formats[0]; i++) {
        const TexFormat *f = &tex_formats[i];
        memset(PTR(d), 0, 108);
        wr32(d, 108); wr32(d + 4, 0x1000);
        uint32_t pf = d + 72;
        wr32(pf, 32); wr32(pf + 4, f->flags); wr32(pf + 12, f->bits);
        wr32(pf + 16, f->r); wr32(pf + 20, f->g); wr32(pf + 24, f->b); wr32(pf + 28, f->a);
        if (!guest_call(R, ARG(1), 2, d, ARG(2))) break;
    }
    gfree(d);
    return 0;
}

COMFN(vp_SetViewport2, 1) {
    Viewport *v = com_native(THIS); uint32_t d = ARG(1);
    v->x = (int)rd32(d + 4); v->y = (int)rd32(d + 8); v->w = (int)rd32(d + 12); v->h = (int)rd32(d + 16);
    v->minz = rdf32(d + 36); v->maxz = rdf32(d + 40);
    LOG("Viewport %d,%d %dx%d z %g..%g", v->x, v->y, v->w, v->h, v->minz, v->maxz);
    return 0;
}
COMFN(vp_SetViewport, 1) {
    Viewport *v = com_native(THIS); uint32_t d = ARG(1);
    v->x = (int)rd32(d + 4); v->y = (int)rd32(d + 8); v->w = (int)rd32(d + 12); v->h = (int)rd32(d + 16);
    v->minz = rdf32(d + 40); v->maxz = rdf32(d + 44);
    LOG("Viewport1 %d,%d %dx%d", v->x, v->y, v->w, v->h);
    return 0;
}
COMFN(vp_SetBackground, 1) { ((Viewport *)com_native(THIS))->background = ARG(1); return 0; }
static uint8_t unorm8(float f) { return f <= 0 ? 0 : f >= 1 ? 255 : (uint8_t)(f * 255 + 0.5f); }
COMFN(vp_Clear, 3) {
    Viewport *v = com_native(THIS);
    Material *m = v->background ? com_native(v->background) : NULL;
    uint32_t argb = m ? (uint32_t)unorm8(m->diffuse[3]) << 24 | unorm8(m->diffuse[0]) << 16 | unorm8(m->diffuse[1]) << 8 | unorm8(m->diffuse[2]) : 0;
    for (uint32_t i = 0, r = ARG(2); i < ARG(1); i++, r += 16) {
        int x1 = (int)rd32(r), y1 = (int)rd32(r + 4), x2 = (int)rd32(r + 8), y2 = (int)rd32(r + 12);
        gpu_clear(x1, y1, x2 - x1, y2 - y1, ARG(3), argb, 1.0f);
    }
    return 0;
}
COMFN(vp_Initialize, 1) { return 0; }

// Every landscape makes a thousand materials and lets them go again: they were never given back, 80 KB with each level or saved game
static void mat_release(CPU *R) {
    uint32_t o = ARG(0), c = rd32(o + 4); if (c == 1) { wr32(o + 4, 0); com_bury(o); c = 0; } else { if (c) c--; wr32(o + 4, c); }
    R->eax = c; R->esp += 8;
}
COMFN(mat_SetMaterial, 1) { Material *m = com_native(THIS); memcpy(m->diffuse, PTR(ARG(1) + 4), 16); return 0; }
COMFN(mat_GetHandle, 2) { wr32(ARG(2), THIS); return 0; }

COMFN(tex_GetHandle, 2) { Texture *t = com_native(THIS); wr32(ARG(2), t->surf); return 0; }
COMFN(tex_PaletteChanged, 2) { return 0; }
COMFN(tex_Load, 1) {
    Texture *t = com_native(THIS), *src = com_native(ARG(1));
    Surf *d = com_native(t->surf), *s = com_native(src->surf);
    for (int y = 0; y < d->h && y < s->h; y++) memcpy(PTR(d->mem + y * d->pitch), PTR(s->mem + y * s->pitch), d->pitch < s->pitch ? d->pitch : s->pitch);
    if (s->pal) d->pal = s->pal;
    d->gen++;
    return 0;
}

static void tex_release(CPU *R) {
    uint32_t o = ARG(0), c = rd32(o + 4);
#ifdef POPTB_D3D
    if (c == 1) { surf_release(((Texture *)com_native(o))->surf); wr32(o + 4, 0); com_bury(o); R->eax = 0; R->esp += 8; return; }
#endif
    if (c) c--; wr32(o + 4, c); R->eax = c; R->esp += 8;
}
// IDirectDrawSurface::QueryInterface(IID_IDirect3DTexture2): the texture interface of a surface
uint32_t d3d_texture_of(uint32_t surf) {
    if (!vt_d3d) build_vtables();
    Texture *t = calloc(1, sizeof *t);
    t->surf = surf;
    t->obj = com_new("IDirect3DTexture2", vt_tex, 0, t);
    return t->obj;
}

static void build_vtables(void) {
    static const char *d3dm[] = {"QueryInterface", "AddRef", "Release", "EnumDevices", "CreateLight",
        "CreateMaterial", "CreateViewport", "FindDevice", "CreateDevice"};
    native_fn d3df[] = {d3d_QueryInterface, com_addref, com_release, NULL, NULL, d3d_CreateMaterial, d3d_CreateViewport, d3d_FindDevice, d3d_CreateDevice};
    vt_d3d = com_vtbl("IDirect3D2", d3dm, 9, d3df);
    static const char *devm[] = {"QueryInterface", "AddRef", "Release", "GetCaps", "SwapTextureHandles",
        "GetStats", "AddViewport", "DeleteViewport", "NextViewport", "EnumTextureFormats", "BeginScene",
        "EndScene", "GetDirect3D", "SetCurrentViewport", "GetCurrentViewport", "SetRenderTarget",
        "GetRenderTarget", "Begin", "BeginIndexed", "Vertex", "Index", "End", "GetRenderState",
        "SetRenderState", "GetLightState", "SetLightState", "SetTransform", "GetTransform",
        "MultiplyTransform", "DrawPrimitive", "DrawIndexedPrimitive", "SetClipStatus", "GetClipStatus"};
    native_fn devf[33] = {d3d_QueryInterface, com_addref, com_release, dev_GetCaps, NULL, NULL, dev_AddViewport,
        dev_DeleteViewport, NULL, dev_EnumTextureFormats, dev_BeginScene, dev_EndScene, dev_GetDirect3D,
        dev_SetCurrentViewport, dev_GetCurrentViewport, dev_SetRenderTarget, dev_GetRenderTarget, NULL, NULL, NULL,
        NULL, NULL, dev_GetRenderState, dev_SetRenderState, dev_GetLightState, dev_SetLightState, NULL, NULL, NULL,
        dev_DrawPrimitive, dev_DrawIndexedPrimitive};
    vt_dev = com_vtbl("IDirect3DDevice2", devm, 33, devf);
    static const char *vpm[] = {"QueryInterface", "AddRef", "Release", "Initialize", "GetViewport",
        "SetViewport", "TransformVertices", "LightElements", "SetBackground", "GetBackground",
        "SetBackgroundDepth", "GetBackgroundDepth", "Clear", "AddLight", "DeleteLight", "NextLight",
        "GetViewport2", "SetViewport2"};
    native_fn vpf[18] = {d3d_QueryInterface, com_addref, com_release, vp_Initialize, NULL, vp_SetViewport, NULL, NULL,
        vp_SetBackground, NULL, NULL, NULL, vp_Clear, NULL, NULL, NULL, NULL, vp_SetViewport2};
    vt_vp = com_vtbl("IDirect3DViewport2", vpm, 18, vpf);
    static const char *texm[] = {"QueryInterface", "AddRef", "Release", "GetHandle", "PaletteChanged", "Load"};
    native_fn texf[6] = {d3d_QueryInterface, com_addref, tex_release, tex_GetHandle, tex_PaletteChanged, tex_Load};
    vt_tex = com_vtbl("IDirect3DTexture2", texm, 6, texf);
    static const char *matm[] = {"QueryInterface", "AddRef", "Release", "SetMaterial", "GetMaterial", "GetHandle"};
    native_fn matf[6] = {d3d_QueryInterface, com_addref, mat_release, mat_SetMaterial, NULL, mat_GetHandle};
    vt_mat = com_vtbl("IDirect3DMaterial2", matm, 6, matf);
}

uint32_t d3d_create(void) {
    if (!vt_d3d) build_vtables();
    if (!d3d_obj) d3d_obj = com_new("IDirect3D2", vt_d3d, 0, NULL);
    wr32(d3d_obj + 4, rd32(d3d_obj + 4) + 1);
    return d3d_obj;
}
