// DirectDraw on top of guest memory; the primary surface is presented via SDL.
#include "ddraw.h"

static uint32_t vt_dd1, vt_dd2, vt_surf, vt_pal, vt_clip;
static int mode_w = 640, mode_h = 480, mode_bpp = 8;
static Surf *primary;
uint32_t g_dd_obj;

static uint32_t default_pal[256];

// display palette: in real DirectDraw it is global hardware state in 8-bit mode
static uint32_t display_pal;

Surf *g_locked, *g_menu_surf; const Tiles *g_present_tiles;
#define ALL(t) memset(&(t), 0xff, sizeof(Tiles))
static void changed(Surf *d, int x, int y, int w, int h) {   // for surfaces of 640x480 only; others are always shown whole
    if (d->w == 640 && d->h == 480) { tiles_add(&d->dirty, x, y, w, h); if (d->primary) tiles_add(&d->alien, x, y, w, h); }
}

// The cursor of the menus. The game has a thread that puts the background back, keeps the new one and draws the arrow, all
// on the visible picture: each step showed (flicker), and a background kept while the screen was black stayed as a black
// box. Here the arrow never gets into the picture: it is laid over it only while that is being shown.
static struct { Surf *on; uint32_t save; int x, y, w, h, vis, sx, sy, sw, sh; uint32_t off_at, flip_at; uint8_t ck, pix[64 * 64], under[64 * 64]; int fresh; } arrow;
static int menu_screen(const Surf *s) { return s->primary && s->bpp == 8 && s->w == 640 && s->h == 480; }
static int arrow_blt(Surf *d, uint32_t dobj, int x, int y, Surf *s, uint32_t sobj, int sx, int sy, int w, int h, int key) {   // 1: nothing more to do
    if (w > 64 || h > 64 || w <= 0 || h <= 0) return 0;
    if (menu_screen(s) && !d->primary && !key) { arrow.save = dobj; if (arrow.on != s) { arrow.on = s; arrow.vis = arrow.sw = 0; } return 0; }
    if (!menu_screen(d) || arrow.on != d || !arrow.save) return 0;
    if (!key) { if (sobj != arrow.save) return 0; if (arrow.vis == 1) { arrow.vis = 2; arrow.off_at = now_ms(); } return 1; }
    if (s->bpp != 8 || sx < 0 || sy < 0 || sx + w > s->w || sy + h > s->h) return 0;
    for (int i = 0; i < h; i++) memcpy(arrow.pix + i * 64, PTR(s->mem + (uint32_t)((sy + i) * s->pitch + sx)), (size_t)w);
    arrow.x = x; arrow.y = y; arrow.w = w; arrow.h = h; arrow.ck = (uint8_t)s->ck_lo; arrow.vis = 1; arrow.fresh = 1;
    return 1;
}
static void arrow_put(Surf *s, int back) {
    for (int i = 0; i < arrow.h; i++) for (int k = 0, yy = arrow.y + i; k < arrow.w; k++) {
        int xx = arrow.x + k; if (xx < 0 || yy < 0 || xx >= 640 || yy >= 480) continue;
        uint8_t *p = PTR(s->mem + (uint32_t)(yy * s->pitch + xx)), c = arrow.pix[i * 64 + k];
        if (back) *p = arrow.under[i * 64 + k]; else { arrow.under[i * 64 + k] = *p; if (c != arrow.ck) *p = c; }
    }
}
static int arrow_show(Surf *s) {
    if (arrow.on != s) return 0;
    if (arrow.vis == 2 && now_ms() - arrow.off_at > 150) arrow.vis = 0;      // taken away and not drawn again: hidden
    int v = arrow.vis != 0;
    if (arrow.fresh || v != (arrow.sw != 0)) {
        if (arrow.sw) tiles_add(&s->dirty, arrow.sx, arrow.sy, arrow.sw, arrow.sh);
        arrow.sw = 0; if (v) { arrow.sx = arrow.x; arrow.sy = arrow.y; arrow.sw = arrow.w; arrow.sh = arrow.h; tiles_add(&s->dirty, arrow.x, arrow.y, arrow.w, arrow.h); }
        arrow.fresh = 0;
    }
    if (v) arrow_put(s, 0);
    return v;
}
static void present_surf(Surf *s) {
    if (!s) return;
    if (s->bpp == 16) { primary = s; if (!d3d_present(s)) plat_present(PTR(s->mem), s->w, s->h, s->pitch, NULL); return; }
    if (s->bpp != 8) return;
    primary = s;
    if (s->pal) display_pal = s->pal;
    Pal *p = display_pal ? com_native(display_pal) : NULL;
    int over = arrow_show(s);
    g_present_tiles = s->w == 640 && s->h == 480 ? &s->dirty : NULL;
    plat_present(PTR(s->mem), s->w, s->h, s->pitch, p ? p->rgb : default_pal);
    g_present_tiles = NULL; memset(&s->dirty, 0, sizeof s->dirty);
    if (over) arrow_put(s, 1);
}
static void present(void) { present_surf(primary); }
void ddraw_present(void) { present(); }

static void set_format(Surf *s, int bpp) {
#ifdef POPTB_D3D   // laid out as the GPU of the 3DS has it; the lowest bit stays free (port3ds/gpu3ds.c)
    static const uint32_t rgb565[4] = {0xf800, 0x07c0, 0x003e, 0};
#else
    static const uint32_t rgb565[4] = {0xf800, 0x07e0, 0x001f, 0};
#endif
    s->bpp = bpp;
    s->pf_flags = bpp == 8 ? 0x60 : 0x40;   // DDPF_RGB | DDPF_PALETTEINDEXED8, DDPF_RGB
    memcpy(s->mask, bpp == 16 ? rgb565 : (const uint32_t[4]){0}, sizeof s->mask);
}
static uint32_t new_surface(int w, int h, uint32_t caps) {
    Surf *s = calloc(1, sizeof *s);
    s->w = w; s->h = h; s->caps = caps; s->gen = 1;
    set_format(s, mode_bpp);
    s->pitch = (w * (s->bpp / 8) + 3) & ~3;
#ifdef POPTB_D3D
    static int nth;
    if (s->bpp == 16 && w == mode_w && h == mode_h && w <= 1024 && h <= 512 && (caps & 0x4000)) {
        void *gpu_display_mem(int k); s->pitch = w > 512 ? 2048 : 1024; s->mem = (uint32_t)((uint8_t *)gpu_display_mem(nth++) - MEM); s->fixed = 1;
        for (int i = 0; i < s->pitch * h; i += 4) wr32(s->mem + (uint32_t)i, 0x00010001);
    } else
#endif
    s->mem = gmalloc((uint32_t)(s->pitch * h + 64)); ALL(s->dirty); ALL(s->alien);
    s->obj = com_new("IDirectDrawSurface", vt_surf, 0, s);
    return s->obj;
}

static void fill_pixfmt(uint32_t p, const Surf *s) {
    memset(PTR(p), 0, 32);
    wr32(p, 32);
    wr32(p + 4, s->pf_flags); wr32(p + 12, s->bpp);
    for (int i = 0; i < 4; i++) wr32(p + 16 + 4 * i, s->mask[i]);
}
static void fill_desc(uint32_t d, Surf *s, uint32_t lp) {
    uint32_t size = rd32(d);
    if (size != 108 && size != 124) size = 108;
    memset(PTR(d), 0, size);
    wr32(d, size);
    wr32(d + 4, 0x100f | 0x800);   // CAPS|HEIGHT|WIDTH|PITCH|PIXELFORMAT|LPSURFACE
    wr32(d + 8, s->h); wr32(d + 12, s->w); wr32(d + 16, s->pitch);
    wr32(d + 36, lp);
    fill_pixfmt(d + 72, s);
    wr32(d + 104, s->caps);
}

// ---------------- IUnknown ----------------
void com_addref(CPU *R) { uint32_t o = ARG(0); wr32(o + 4, rd32(o + 4) + 1); R->eax = rd32(o + 4); R->esp += 8; }
void com_release(CPU *R) { uint32_t o = ARG(0); uint32_t c = rd32(o + 4); if (c) c--; wr32(o + 4, c); R->eax = c; R->esp += 8; }

// ---------------- IDirectDraw ----------------
COMFN(dd_QueryInterface, 2) {
    uint32_t iid = ARG(1), out = ARG(2);
    uint32_t d1 = rd32(iid);
    if (d1 == 0xB3A6F3E0 || d1 == 0x9c59509a || d1 == 0x6C14DB80) {   // IDirectDraw2 / 4 / IDirectDraw
        uint32_t o = com_new("IDirectDraw2", d1 == 0x6C14DB80 ? vt_dd1 : vt_dd2, 0, NULL);
        wr32(out, o);
        return 0;
    }
    if (d1 == 0x6AAE1EC1) { wr32(out, d3d_create()); return 0; }   // IDirect3D2
    WARN("IDirectDraw::QueryInterface unknown iid %08x", d1);
    wr32(out, 0);
    return 0x80004002;
}
COMFN(dd_SetCooperativeLevel, 2) { LOG("SetCooperativeLevel hwnd=%x flags=%x", ARG(1), ARG(2)); return 0; }
COMFN(dd_SetDisplayMode1, 3) { mode_w = ARG(1); mode_h = ARG(2); mode_bpp = ARG(3); fprintf(stderr, "SetDisplayMode %dx%dx%d\n", mode_w, mode_h, mode_bpp); return 0; }
COMFN(dd_SetDisplayMode2, 5) { mode_w = ARG(1); mode_h = ARG(2); mode_bpp = ARG(3); fprintf(stderr, "SetDisplayMode %dx%dx%d\n", mode_w, mode_h, mode_bpp); return 0; }
COMFN(dd_RestoreDisplayMode, 0) { return 0; }
COMFN(dd_WaitForVerticalBlank, 2) { return 0; }
COMFN(dd_FlipToGDISurface, 0) { return 0; }
COMFN(dd_Compact, 0) { return 0; }
COMFN(dd_GetMonitorFrequency, 1) { wr32(ARG(1), 60); return 0; }
COMFN(dd_GetVerticalBlankStatus, 1) { wr32(ARG(1), 1); return 0; }
COMFN(dd_GetScanLine, 1) { wr32(ARG(1), 0); return 0; }
COMFN(dd_GetAvailableVidMem, 3) { if (ARG(2)) wr32(ARG(2), 64 << 20); if (ARG(3)) wr32(ARG(3), 64 << 20); return 0; }
COMFN(dd_GetCaps, 2) {
    uint32_t c = ARG(1);
    for (int k = 0; k < 2; k++, c = ARG(2)) {
        if (!c) continue;
        uint32_t sz = rd32(c);
        if (sz < 8 || sz > 0x200) sz = 0x13c;
        memset(PTR(c), 0, sz); wr32(c, sz);
        wr32(c + 4, 0x00000040 | 0x00000400);   // DDCAPS_BLT | DDCAPS_PALETTE
        wr32(c + 0x3c, 64 << 20); wr32(c + 0x40, 64 << 20);
    }
    return 0;
}
COMFN(dd_GetDisplayMode, 1) {
    uint32_t d = ARG(1);
    Surf tmp = {.w = mode_w, .h = mode_h, .pitch = mode_w * mode_bpp / 8};
    set_format(&tmp, mode_bpp);
    fill_desc(d, &tmp, 0);
    wr32(d + 4, 0x100e);
    return 0;
}
COMFN(dd_EnumDisplayModes, 4) {
    uint32_t ctx = ARG(3), cb = ARG(4);
    static const int modes[][3] = {{640, 480, 8}, {800, 600, 8}, {1024, 768, 8}, {1280, 1024, 8},
        {640, 480, 16}, {800, 600, 16}, {1024, 768, 16}, {1280, 1024, 16},
#ifdef __3DS__
        {400, 240, 8}, {320, 240, 8}, {512, 307, 8},   // mission modes, see port3ds/gamepatch.c
        {400, 240, 16},
#endif
    };
    uint32_t d = gmalloc(124);
    for (int i = 0; i < (int)(sizeof modes / sizeof modes[0]); i++) {
        Surf tmp = {.w = modes[i][0], .h = modes[i][1], .pitch = modes[i][0] * modes[i][2] / 8};
        set_format(&tmp, modes[i][2]);
        wr32(d, 108);
        fill_desc(d, &tmp, 0);
        wr32(d + 4, 0x100e | 0x20000);   // + REFRESHRATE
        wr32(d + 24, 60);
        uint32_t r = guest_call(R, cb, 2, d, ctx);
        if (!r) break;
    }
    gfree(d);
    return 0;
}
COMFN(dd_CreatePalette, 4) {
    uint32_t ent = ARG(2), out = ARG(3);
    Pal *p = calloc(1, sizeof *p);
    p->obj = com_new("IDirectDrawPalette", vt_pal, 0, p);
    if (ent) {
        memcpy(p->raw, PTR(ent), 1024);
        for (int i = 0; i < 256; i++) p->rgb[i] = (p->raw[i * 4] << 16) | (p->raw[i * 4 + 1] << 8) | p->raw[i * 4 + 2];
    }
    wr32(out, p->obj);
    return 0;
}
COMFN(dd_CreateClipper, 3) { wr32(ARG(2), com_new("IDirectDrawClipper", vt_clip, 0, NULL)); return 0; }
COMFN(dd_CreateSurface, 3) {
    uint32_t d = ARG(1), out = ARG(2);
    uint32_t fl = rd32(d + 4), caps = rd32(d + 104);
    int w = (fl & 4) ? (int)rd32(d + 12) : mode_w, h = (fl & 2) ? (int)rd32(d + 8) : mode_h;
    if (caps & 0x200) {   // PRIMARYSURFACE
        w = mode_w; h = mode_h;
        uint32_t o = new_surface(w, h, caps | 0x20 | 0x4000);
        Surf *s = com_native(o);
        s->primary = 1;
        primary = s;
        int nback = (fl & 0x20) ? (int)rd32(d + 20) : 0;
        if (nback > 0) {
            uint32_t b = new_surface(w, h, (caps & ~0x200u & ~0x20u) | 0x4 | 0x4000);
            s->back = b;
        }
        LOG("CreateSurface primary %dx%d back=%d", w, h, nback);
        wr32(out, o);
        return 0;
    }
    if ((fl & 0x1000) && (rd32(d + 76) & 4)) return 0x88760091;   // DDPF_FOURCC (the PowerVR probe): DDERR_INVALIDPIXELFORMAT
    uint32_t o = new_surface(w, h, caps ? caps : 0x40);
    Surf *s = com_native(o);
    if (fl & 0x1000) {   // explicit pixel format
        uint32_t bits = rd32(d + 72 + 12);
        if (bits && bits != (uint32_t)s->bpp) { s->bpp = (int)bits; s->pitch = (w * s->bpp / 8 + 3) & ~3; gfree(s->mem); s->mem = gmalloc((uint32_t)(s->pitch * h + 64)); }
        if (bits) { s->pf_flags = rd32(d + 76); for (int i = 0; i < 4; i++) s->mask[i] = rd32(d + 88 + 4 * i); }
    }
    LOG("CreateSurface %dx%d caps=%x fl=%x pf=%x/%u %x %x %x %x mips=%u", w, h, caps, fl, rd32(d + 76), rd32(d + 84), rd32(d + 88), rd32(d + 92), rd32(d + 96), rd32(d + 100), rd32(d + 24));
    wr32(out, o);
    return 0;
}
COMFN(dd_DuplicateSurface, 2) { return 0x80004001; }
COMFN(dd_GetFourCCCodes, 2) { if (ARG(1)) wr32(ARG(1), 0); return 0; }
COMFN(dd_GetGDISurface, 1) { wr32(ARG(1), primary ? primary->obj : 0); return primary ? 0 : 0x80004005; }
COMFN(dd_Initialize, 1) { return 0; }
COMFN(dd_EnumSurfaces, 4) { return 0; }
COMFN(dd_TestCooperativeLevel, 0) { return 0; }
COMFN(dd_RestoreAllSurfaces, 0) { return 0; }
COMFN(dd_GetDeviceIdentifier, 2) {   // DDDEVICEIDENTIFIER: a generic NVIDIA RIVA TNT2
    uint32_t d = ARG(1);
    memset(PTR(d), 0, 1064);
    strcpy(gstr(d), "nv4_disp.dll");
    strcpy(gstr(d + 512), "NVIDIA RIVA TNT2");
    wr32(d + 1032, 0x10de); wr32(d + 1036, 0x0028);
    return 0;
}

// ---------------- IDirectDrawSurface ----------------
static Surf *S(uint32_t o) { return com_native(o); }

// the last reference: the pixels go at once, the small structure after a while (com_bury)
void surf_release(uint32_t o) {
    uint32_t c = rd32(o + 4); if (c) c--; wr32(o + 4, c); if (c) return;
    Surf *s = S(o); if (!s || s->primary || s->fixed || !s->mem) return;
#ifdef POPTB_D3D
    void gpu_tex_free(void *t); void gpu_cell_free(void *c, void *owner); gpu_cell_free(s->cell, s); s->cell = NULL; gpu_tex_free(s->gtex); s->gtex = NULL; gfree(s->mem); s->mem = 0; s->w = s->h = 0;
    if (s == g_locked || s == g_menu_surf) return;
    d3d_forget(o); com_bury(o);
#endif
}
COMFN(s_Release, 0) { surf_release(THIS); return rd32(THIS + 4); }
COMFN(s_QueryInterface, 2) {
    if (rd32(ARG(1)) == 0x93281502) { wr32(THIS + 4, rd32(THIS + 4) + 1); wr32(ARG(2), d3d_texture_of(THIS)); return 0; }   // IDirect3DTexture2
    wr32(ARG(2), THIS); wr32(THIS + 4, rd32(THIS + 4) + 1); return 0;
}
COMFN(s_GetAttachedSurface, 2) {
    Surf *s = S(THIS);
    if (s->back) { wr32(ARG(2), s->back); return 0; }
    // primary without a declared back buffer: create one on demand
    if (s->primary) { s->back = new_surface(s->w, s->h, 0x4 | 0x4000); wr32(ARG(2), s->back); return 0; }
    wr32(ARG(2), 0);
    return 0x887600ff;   // DDERR_NOTFOUND
}
COMFN(s_AddAttachedSurface, 1) { Surf *s = S(THIS); s->back = ARG(1); return 0; }
COMFN(s_DeleteAttachedSurface, 2) { return 0; }
COMFN(s_GetCaps, 1) { wr32(ARG(1), S(THIS)->caps); return 0; }
COMFN(s_GetSurfaceDesc, 1) { Surf *s = S(THIS); fill_desc(ARG(1), s, s->mem); return 0; }
COMFN(s_GetPixelFormat, 1) { fill_pixfmt(ARG(1), S(THIS)); return 0; }
COMFN(s_Lock, 4) {
    Surf *s = S(THIS);
#ifdef __3DS__
    { void gpu_pix_ready(void); if (s->fixed) gpu_pix_ready(); }      // the second core may still take the last but one picture's from there
#endif
    if (rt_verbose > 1) LOG("Lock %x %dx%d primary=%d", THIS, s->w, s->h, s->primary);
    uint32_t rc = ARG(1), d = ARG(2);
    uint32_t lp = s->mem;
    if (rc) lp += rd32(rc + 4) * s->pitch + rd32(rc) * (s->bpp / 8);
    fill_desc(d, s, lp);
    s->locked = 1; s->locks++; g_locked = s;
    return 0;
}
COMFN(s_Unlock, 1) {
    Surf *s = S(THIS);
    s->locked = 0;
    s->gen++;
    if (g_menu_surf == s && !s->locks) for (int i = 0; i < 30; i++) s->dirty.row[i] |= g_menu_tiles.row[i];   // drawn by menu.c
    else { ALL(s->dirty); ALL(s->alien); }
    if (s->primary) present_surf(s);
    return 0;
}
// the hidden 640x480 picture becomes visible: only what changed is copied
static void copy_changed(Surf *d, Surf *s) {
    static Surf *from; if (from != s) { ALL(s->dirty); from = s; }
    Tiles t; int tx, ty, tw, th;
    for (int i = 0; i < 30; i++) { t.row[i] = (s->dirty.row[i] | d->alien.row[i]) & ((1ull << 40) - 1); d->dirty.row[i] |= t.row[i]; }
    memset(&s->dirty, 0, sizeof s->dirty); memset(&d->alien, 0, sizeof d->alien);
    while (tiles_next(&t, &tx, &ty, &tw, &th))
        for (int r = ty; r < ty + th; r++) memcpy(PTR(d->mem + (uint32_t)(r * d->pitch + tx)), PTR(s->mem + (uint32_t)(r * s->pitch + tx)), (size_t)tw);
}
int g_flip;      // a whole picture is being shown, not a change to the visible one
COMFN(s_Flip, 2) {
    Surf *s = S(THIS);
    if (rt_verbose > 1) {
        Surf *b = s->back ? S(s->back) : NULL;
        int nz = 0; if (b) for (int i = 0; i < b->pitch * b->h; i++) nz += MEM[b->mem + i] != 0;
        LOG("[%u] Flip %x primary=%d back=%x nonzero=%d pal=%x bpp=%d w=%d", now_ms() % 100000, THIS, s->primary, s->back, nz, s->pal, s->bpp, s->w);
    }
    if (s->back) {
        Surf *b = S(s->back);
        if (s->primary && s->bpp == 8 && s->w == 640 && s->h == 480 && b->w == 640 && b->h == 480) { arrow.flip_at = now_ms(); copy_changed(s, b); s->gen++; present_surf(s); return 0; }   // the menus: menu.c
        uint32_t t = s->mem; s->mem = b->mem; b->mem = t; ALL(s->dirty); ALL(s->alien); ALL(b->dirty); b->locks++;
    }
    if (s->primary) { g_flip = 1; present_surf(s); g_flip = 0; }
    return 0;
}
COMFN(s_IsLost, 0) { return 0; }
COMFN(s_Restore, 0) { return 0; }
COMFN(s_SetPalette, 1) {
    Surf *s = S(THIS);
    s->gen++;
    s->pal = ARG(1);
    if (s->back) S(s->back)->pal = ARG(1);
    if (s->primary) display_pal = ARG(1);
    return 0;
}
COMFN(s_GetPalette, 1) { Surf *s = S(THIS); wr32(ARG(1), s->pal); return s->pal ? 0 : 0x88760083; }
COMFN(s_SetClipper, 1) { return 0; }
COMFN(s_GetClipper, 1) { wr32(ARG(1), 0); return 0x88760094; }
COMFN(s_SetColorKey, 2) {
    Surf *s = S(THIS);
    if (ARG(2)) { s->ck_lo = rd32(ARG(2)); s->ck_hi = rd32(ARG(2) + 4); s->has_ck = 1; }
    else s->has_ck = 0;
    return 0;
}
COMFN(s_GetColorKey, 2) { Surf *s = S(THIS); wr32(ARG(2), s->ck_lo); wr32(ARG(2) + 4, s->ck_hi); return s->has_ck ? 0 : 0x88760078; }
COMFN(s_GetBltStatus, 1) { return 0; }
COMFN(s_GetFlipStatus, 1) { return 0; }
COMFN(s_GetDC, 1) { wr32(ARG(1), 0xdc00 + (THIS & 0xff)); return 0; }
COMFN(s_ReleaseDC, 1) { Surf *s = S(THIS); ALL(s->dirty); ALL(s->alien); if (s->primary) present_surf(s); return 0; }
COMFN(s_PageLock, 1) { return 0; }
COMFN(s_PageUnlock, 1) { return 0; }
COMFN(s_GetDDInterface, 1) { wr32(ARG(1), g_dd_obj); return 0; }

static int blit16_same;   // the last blit16 found every pixel already there: the texture need not be sent again
static void blit16(Surf *d, int dx, int dy, int dw, int dh, Surf *s, int sx, int sy, int sw, int sh, int key, uint32_t ck) {
    blit16_same = 0;
    if (dw == sw && dh == sh) {   // no scaling: clip once, then whole rows
        if (dx < 0) { sx -= dx; dw += dx; dx = 0; }
        if (sx < 0) { dx -= sx; dw += sx; sx = 0; }
        if (dy < 0) { sy -= dy; dh += dy; dy = 0; }
        if (sy < 0) { dy -= sy; dh += sy; sy = 0; }
        if (dw > d->w - dx) dw = d->w - dx;
        if (dw > s->w - sx) dw = s->w - sx;
        if (dh > d->h - dy) dh = d->h - dy;
        if (dh > s->h - sy) dh = s->h - sy;
        if (dw <= 0 || dh <= 0) { blit16_same = 1; return; }
        int same = !key && s != d;
        for (int y = 0; y < dh; y++) {
            uint16_t *dp = (uint16_t *)PTR(d->mem + (dy + y) * d->pitch) + dx;
            const uint16_t *sp = (const uint16_t *)PTR(s->mem + (sy + y) * s->pitch) + sx;
            if (!key) {
                if (same && !memcmp(dp, sp, dw * 2)) continue;
                same = 0; memmove(dp, sp, dw * 2);
            } else for (int x = 0; x < dw; x++) { uint16_t c = sp[x]; if (c != (uint16_t)ck) dp[x] = c; }
        }
        blit16_same = same;
        return;
    }
    for (int y = 0; y < dh; y++) {
        int yy = dy + y; if (yy < 0 || yy >= d->h) continue;
        int ys = sy + (int)((int64_t)y * sh / dh); if (ys < 0 || ys >= s->h) continue;
        for (int x = 0; x < dw; x++) {
            int xx = dx + x; if (xx < 0 || xx >= d->w) continue;
            int xs = sx + (int)((int64_t)x * sw / dw); if (xs < 0 || xs >= s->w) continue;
            uint32_t c = rd16(s->mem + ys * s->pitch + xs * 2);
            if (key && c == (ck & 0xffff)) continue;
            wr16(d->mem + yy * d->pitch + xx * 2, c);
        }
    }
}
static void blit(Surf *d, int dx, int dy, int dw, int dh, Surf *s, int sx, int sy, int sw, int sh, int key, uint32_t ck) {
    if (d->bpp == 16 && s->bpp == 16) { blit16(d, dx, dy, dw, dh, s, sx, sy, sw, sh, key, ck); return; }
    if (d->bpp != 8 || s->bpp != 8) return;
    for (int y = 0; y < dh; y++) {
        int yy = dy + y; if (yy < 0 || yy >= d->h) continue;
        int ys = sy + (int)((int64_t)y * sh / dh); if (ys < 0 || ys >= s->h) continue;
        uint8_t *dp = PTR(d->mem + yy * d->pitch);
        uint8_t *sp = PTR(s->mem + ys * s->pitch);
        if (!key && dw == sw && dx >= 0 && dx + dw <= d->w && sx >= 0 && sx + sw <= s->w) { memmove(dp + dx, sp + sx, dw); continue; }
        for (int x = 0; x < dw; x++) {
            int xx = dx + x; if (xx < 0 || xx >= d->w) continue;
            int xs = sx + (int)((int64_t)x * sw / dw); if (xs < 0 || xs >= s->w) continue;
            uint8_t c = sp[xs];
            if (key && c == (uint8_t)ck) continue;
            dp[xx] = c;
        }
    }
}
static void rect_of(uint32_t rc, Surf *s, int *x, int *y, int *w, int *h) {
    if (!rc) { *x = 0; *y = 0; *w = s->w; *h = s->h; return; }
    *x = (int)rd32(rc); *y = (int)rd32(rc + 4); *w = (int)rd32(rc + 8) - *x; *h = (int)rd32(rc + 12) - *y;
}
COMFN(s_Blt, 5) {
    Surf *d = S(THIS); int same = 0;
    if (rt_verbose > 1) LOG("Blt %x <- %x flags=%x primary=%d", THIS, ARG(2), ARG(4), d->primary);
    uint32_t drc = ARG(1), so = ARG(2), src = ARG(3), fl = ARG(4), fx = ARG(5);
    int dx, dy, dw, dh; rect_of(drc, d, &dx, &dy, &dw, &dh);
    if ((fl & 0x400) && d->bpp == 16) {
        uint32_t c = rd32(fx + 80) & 0xffff;
        int x0 = dx < 0 ? 0 : dx, x1 = dx + dw > d->w ? d->w : dx + dw;
        for (int y = dy < 0 ? 0 : dy; y < dy + dh && y < d->h; y++) {
            uint16_t *p = (uint16_t *)PTR(d->mem + y * d->pitch) + x0; int n = x1 - x0;
            if (n > 0 && ((uintptr_t)p & 2)) *p++ = (uint16_t)c, n--;
            uint32_t *q = (uint32_t *)p, cc = c * 0x10001u;
            for (; n >= 8; n -= 8, q += 4) q[0] = cc, q[1] = cc, q[2] = cc, q[3] = cc;
            for (p = (uint16_t *)q; n > 0; n--) *p++ = (uint16_t)c;
        }
    } else if (fl & 0x400) {   // COLORFILL
        uint8_t c = (uint8_t)rd32(fx + 80);
        for (int y = dy; y < dy + dh; y++) if (y >= 0 && y < d->h) {
            int x0 = dx < 0 ? 0 : dx, x1 = dx + dw > d->w ? d->w : dx + dw;
            if (x1 > x0) memset(PTR(d->mem + y * d->pitch + x0), c, x1 - x0);
        }
    } else if (so) {
        Surf *s = S(so);
        int sx, sy, sw, sh; rect_of(src, s, &sx, &sy, &sw, &sh);
        int key = 0; uint32_t ck = 0;
        if (fl & 0x8000) { key = s->has_ck; ck = s->ck_lo; }
        if (fl & 0x10000) { key = 1; ck = rd32(fx + 92); }
        blit(d, dx, dy, dw, dh, s, sx, sy, sw, sh, key, ck);
        same = d->bpp == 16 && s->bpp == 16 && blit16_same;
    }
    changed(d, dx, dy, dw, dh);
    if (!(same && !d->primary)) d->gen++;
    if (d->primary) present_surf(d);
    return 0;
}
COMFN(s_BltFast, 5) {
    Surf *d = S(THIS);
    if (rt_verbose > 1) LOG("BltFast %x <- %x primary=%d", THIS, ARG(3), d->primary);
    int x = (int)ARG(1), y = (int)ARG(2);
    Surf *s = S(ARG(3));
    int sx, sy, sw, sh; rect_of(ARG(4), s, &sx, &sy, &sw, &sh);
    int key = (ARG(5) & 1) && s->has_ck;
    if (arrow_blt(d, THIS, x, y, s, ARG(3), sx, sy, sw, sh, key)) { if (key && now_ms() - arrow.flip_at > 60) present_surf(d); return 0; }   // else the next picture brings it
    if (d->primary && !key && !x && !y && !sx && !sy && sw == 640 && sh == 480 && d->w == 640 && d->h == 480 && s->w == 640 && s->h == 480 && d->bpp == 8 && s->bpp == 8) {
        copy_changed(d, s);
    } else { blit(d, x, y, sw, sh, s, sx, sy, sw, sh, key, s->ck_lo); changed(d, x, y, sw, sh); }
    d->gen++;
    if (d->primary) present_surf(d);
    return 0;
}
COMFN(s_EnumAttachedSurfaces, 2) {
    Surf *s = S(THIS);
    if (s->back) {
        uint32_t d = gmalloc(124); wr32(d, 108);
        fill_desc(d, S(s->back), 0);
        guest_call(R, ARG(2), 3, s->back, d, ARG(1));
        gfree(d);
    }
    return 0;
}
COMFN(s_Initialize, 2) { return 0x88760005; }
COMFN(s_SetSurfaceDesc, 2) {
    Surf *s = S(THIS); uint32_t d = ARG(1);
    if (rd32(d + 4) & 0x800) s->mem = rd32(d + 36);
    if (rd32(d + 4) & 4) s->w = (int)rd32(d + 12);
    if (rd32(d + 4) & 2) s->h = (int)rd32(d + 8);
    if (rd32(d + 4) & 8) s->pitch = (int)rd32(d + 16);
    return 0;
}

// ---------------- IDirectDrawPalette ----------------
COMFN(p_GetCaps, 1) { wr32(ARG(1), 0x4 | 0x40); return 0; }
COMFN(p_GetEntries, 4) {
    Pal *p = com_native(THIS);
    uint32_t st = ARG(2), n = ARG(3), out = ARG(4);
    if (st + n > 256) n = 256 - st;
    memcpy(PTR(out), p->raw + st * 4, n * 4);
    return 0;
}
COMFN(p_SetEntries, 4) {
    Pal *p = com_native(THIS);
    if (rt_verbose > 1) LOG("Palette SetEntries %x start=%u n=%u", THIS, ARG(2), ARG(3));
    uint32_t st = ARG(2), n = ARG(3), in = ARG(4);
    if (st + n > 256) n = 256 - st;
    memcpy(p->raw + st * 4, PTR(in), n * 4);
    for (uint32_t i = st; i < st + n; i++) p->rgb[i] = (p->raw[i * 4] << 16) | (p->raw[i * 4 + 1] << 8) | p->raw[i * 4 + 2];
    if (display_pal == THIS) present();
    return 0;
}
COMFN(p_Initialize, 3) { return 0; }

// ---------------- IDirectDrawClipper ----------------
COMFN(c_SetHWnd, 2) { return 0; }
COMFN(c_GetHWnd, 1) { wr32(ARG(1), g_hwnd); return 0; }
COMFN(c_GetClipList, 3) { return 0x80004001; }
COMFN(c_SetClipList, 2) { return 0; }
COMFN(c_IsClipListChanged, 1) { wr32(ARG(1), 0); return 0; }
COMFN(c_Initialize, 2) { return 0; }

static void build_vtables(void) {
    static const char *ddm[] = {"QueryInterface", "AddRef", "Release", "Compact", "CreateClipper", "CreatePalette",
        "CreateSurface", "DuplicateSurface", "EnumDisplayModes", "EnumSurfaces", "FlipToGDISurface", "GetCaps",
        "GetDisplayMode", "GetFourCCCodes", "GetGDISurface", "GetMonitorFrequency", "GetScanLine",
        "GetVerticalBlankStatus", "Initialize", "RestoreDisplayMode", "SetCooperativeLevel", "SetDisplayMode",
        "WaitForVerticalBlank", "GetAvailableVidMem", "GetSurfaceFromDC", "RestoreAllSurfaces",
        "TestCooperativeLevel", "GetDeviceIdentifier"};
    native_fn ddf[] = {dd_QueryInterface, com_addref, com_release, dd_Compact, dd_CreateClipper, dd_CreatePalette,
        dd_CreateSurface, dd_DuplicateSurface, dd_EnumDisplayModes, dd_EnumSurfaces, dd_FlipToGDISurface, dd_GetCaps,
        dd_GetDisplayMode, dd_GetFourCCCodes, dd_GetGDISurface, dd_GetMonitorFrequency, dd_GetScanLine,
        dd_GetVerticalBlankStatus, dd_Initialize, dd_RestoreDisplayMode, dd_SetCooperativeLevel, dd_SetDisplayMode1,
        dd_WaitForVerticalBlank, dd_GetAvailableVidMem, NULL, dd_RestoreAllSurfaces, dd_TestCooperativeLevel,
        dd_GetDeviceIdentifier};
    vt_dd1 = com_vtbl("IDirectDraw", ddm, 23, ddf);
    ddf[21] = dd_SetDisplayMode2;
    vt_dd2 = com_vtbl("IDirectDraw2", ddm, 28, ddf);
    static const char *sm[] = {"QueryInterface", "AddRef", "Release", "AddAttachedSurface", "AddOverlayDirtyRect",
        "Blt", "BltBatch", "BltFast", "DeleteAttachedSurface", "EnumAttachedSurfaces", "EnumOverlayZOrders", "Flip",
        "GetAttachedSurface", "GetBltStatus", "GetCaps", "GetClipper", "GetColorKey", "GetDC", "GetFlipStatus",
        "GetOverlayPosition", "GetPalette", "GetPixelFormat", "GetSurfaceDesc", "Initialize", "IsLost", "Lock",
        "ReleaseDC", "Restore", "SetClipper", "SetColorKey", "SetOverlayPosition", "SetPalette", "Unlock",
        "UpdateOverlay", "UpdateOverlayDisplay", "UpdateOverlayZOrder", "GetDDInterface", "PageLock", "PageUnlock",
        "SetSurfaceDesc"};
    native_fn sf[] = {s_QueryInterface, com_addref, s_Release, s_AddAttachedSurface, NULL,
        s_Blt, NULL, s_BltFast, s_DeleteAttachedSurface, s_EnumAttachedSurfaces, NULL, s_Flip,
        s_GetAttachedSurface, s_GetBltStatus, s_GetCaps, s_GetClipper, s_GetColorKey, s_GetDC, s_GetFlipStatus,
        NULL, s_GetPalette, s_GetPixelFormat, s_GetSurfaceDesc, s_Initialize, s_IsLost, s_Lock,
        s_ReleaseDC, s_Restore, s_SetClipper, s_SetColorKey, NULL, s_SetPalette, s_Unlock,
        NULL, NULL, NULL, s_GetDDInterface, s_PageLock, s_PageUnlock, s_SetSurfaceDesc};
    vt_surf = com_vtbl("IDirectDrawSurface", sm, 40, sf);
    static const char *pm[] = {"QueryInterface", "AddRef", "Release", "GetCaps", "GetEntries", "Initialize", "SetEntries"};
    native_fn pf[] = {s_QueryInterface, com_addref, com_release, p_GetCaps, p_GetEntries, p_Initialize, p_SetEntries};
    vt_pal = com_vtbl("IDirectDrawPalette", pm, 7, pf);
    static const char *cm[] = {"QueryInterface", "AddRef", "Release", "GetClipList", "GetHWnd", "Initialize",
        "IsClipListChanged", "SetClipList", "SetHWnd"};
    native_fn cf[] = {s_QueryInterface, com_addref, com_release, c_GetClipList, c_GetHWnd, c_Initialize,
        c_IsClipListChanged, c_SetClipList, c_SetHWnd};
    vt_clip = com_vtbl("IDirectDrawClipper", cm, 9, cf);
    for (int i = 0; i < 256; i++) default_pal[i] = (uint32_t)(i * 0x010101);
}

SHIM(DirectDrawCreate, 3) {
    if (!vt_dd1) build_vtables();
    g_dd_obj = com_new("IDirectDraw", vt_dd1, 0, NULL);
    wr32(ARG(1), g_dd_obj);
    LOG("DirectDrawCreate -> %x", g_dd_obj);
    return 0;
}
SHIM(DirectDrawEnumerateA, 2) {
    uint32_t name = gstrdup("Primary Display Driver"), drv = gstrdup("display");
    guest_call(R, ARG(0), 4, 0, name, drv, ARG(1));
    return 0;
}
