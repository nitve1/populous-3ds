#pragma once
#include <stdint.h>
#define GPU_TRIANGLES PRIM_TRIANGLES   // libctru has the same name for something else
#define GPU_POINTS PRIM_POINTS
#include "../runtime/gpu.h"
#undef GPU_TRIANGLES
#undef GPU_POINTS
enum { TEX_565, TEX_1555, TEX_4444 };
enum { ST_REST, ST_TURN, ST_PREPARE, ST_LAND, ST_OBJECTS, ST_2D, ST_SORT, ST_HAND, ST_WAIT, ST_SHOW, ST_ROWS, ST_TRIS, ST_THINGS, ST_N }; int stage(int k);      // plat3ds.c: the main core's time
int gpu_cell(void **cell, void *owner, int changed, int w, int h, int fmt, const uint16_t *src, int pitch, float *uv);   // a small texture in a common sheet: which sheet, -1 none
void gpu_cell_free(void *cell, void *owner); void gpu_cell_frame(void); int gpu_sheet(int n, const GpuState *s);
void *gpu_tex(void *old, int w, int h, int fmt, const uint16_t *src, int pitch);   // makes or renews a texture
void gpu_tex_free(void *t);
void *gpu_display_mem(int k);                       // the two pictures of the 16-bit screen modes, for the overlay
int gpu_batch(const GpuState *s);                   // state for what gpu_room gives next; 0 = nothing can be drawn
int gpu_room(int nv, int ni, GpuVertex **v, uint16_t **ix);   // memory of the GPU to be filled in: number of the first vertex, -1 = full
int gpu_overlay(const uint16_t *pix, int w, int h);   // over the scene, shows the frame
extern int g_stereo; int gpu_stereo(void);          // 3D: the slider is up, so the vertices need their distances
void gpu_suspend(void);                             // gives the GPU to somebody else
void gpu_report(uint32_t frames);
void gpu_arena(int half, int used); int gpu_on_worker(void); extern uint32_t gpu_odd[4];
void gpu_sync(void);                                // waits for the second core: before anything of the GPU is touched
void gpu_list_done(void);                           // waits until the last list handed over is drawn
void gpu_picture_done(void);                        // waits until the last picture is put together
int gpu_post_next(void (*f)(void *), void *arg);    // the same, and the last list may still wait or be drawn
int gpu_post_list(void (*f)(void *), void *arg);    // draws a list on the second core; 0 = there is none, do it here
#define KEY16 1                                     // nothing drawn here: the lowest bit, which the game leaves 0

// The landscape made by the GPU itself (land.v.pica): corners of tiles, 16 bytes each, that lie in memory for the whole map
typedef struct { int16_t x, y, h, middle; uint8_t light, right, down, far_; int16_t u, v; } LandVertex;
typedef struct { float mx[4], my[4], mz[4], base[4], mid[4], fog[4]; } LandView;      // the rows of land.v.pica
void *gpu_land_mem(uint32_t bytes); void gpu_land_wet(const void *p, uint32_t n);
void gpu_land_begin(const LandView *v); void gpu_land_draw(const LandVertex *from, const uint16_t *ix, int n, int shine); void gpu_land_end(void);
