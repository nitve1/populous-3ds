// DirectDraw surfaces and palettes shared with the Direct3D implementation.
#pragma once
#include "rt.h"

#define COMFN(name, nargs) \
    static uint32_t name##_i(CPU *R); \
    static void name(CPU *R) { R->eax = name##_i(R); R->esp += 4 + 4 * ((nargs) + 1); } \
    static uint32_t name##_i(CPU *R)
#define THIS ARG(0)

typedef struct Pal { uint32_t obj; uint32_t rgb[256]; uint8_t raw[1024]; } Pal;
typedef struct { uint64_t row[30]; } Tiles;   // 640x480 in tiles of 16x16, bit x of row y
typedef struct Surf {
    uint32_t obj;
    int w, h, pitch, bpp;
    uint32_t mem, caps;
    uint32_t pf_flags, mask[4];   // DDPIXELFORMAT flags and R, G, B, A masks
    uint32_t gen;                 // bumped whenever the pixels or palette may have changed
    uint32_t tex_gen;             // gen of the copy uploaded to the GPU
    int primary;
    void *cell; uint32_t cell_gen;      // on the 3DS: its place in a sheet of small textures (gpu3ds.c)
    void *gtex; int fixed;        // on the 3DS: the texture on the GPU; mem is not from gmalloc
    uint32_t back;      // attached back buffer surface
    uint32_t pal;
    uint32_t ck_lo, ck_hi; int has_ck;
    int locked, locks;  // locks: how often since runtime/menu.c drew here
    Tiles dirty;        // changed since it was last copied or shown
    Tiles alien;        // of the visible surface: changed by something else than the copy of the hidden one
} Surf;
extern Surf *g_locked, *g_menu_surf;
extern Tiles g_menu_tiles;
extern const Tiles *g_present_tiles;   // what changed in the picture given to plat_present; NULL: unknown
void tiles_add(Tiles *t, int x, int y, int w, int h);
int tiles_next(Tiles *t, int *x, int *y, int *w, int *h);

void com_addref(CPU *R);
void com_release(CPU *R);
uint32_t d3d_create(void);
void com_bury(uint32_t o);
void d3d_forget(uint32_t surf);
uint32_t d3d_texture_of(uint32_t surf);
int d3d_present(const Surf *s);   // shows a Direct3D frame; 0 if s is not one
