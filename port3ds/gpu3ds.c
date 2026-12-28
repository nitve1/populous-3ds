// The "3D card" of D3DPopTB.exe: Direct3D 5 calls (runtime/d3d.c) on the PICA200. Vertices are copied as they are, draws that
// share all their state become one. What the game draws by CPU over the scene (texts, cursor) goes on top as one texture,
// converted by the display transfer engine: its pixels are written as R5G5B5 with the last bit 0, and 1 marks "nothing here".
#include <3ds.h>
#include <citro3d.h>
#include <unistd.h>
#include "../runtime/rt.h"
#include "gpu3ds.h"
#include "tl_shbin.h"

#define NV 24576
#define NI 49152
#define DISP_BYTES (1024 * 512 * 2)
typedef struct Tex { C3D_Tex t; int alpha, w, h, shown; struct Tex *next; } Tex;
static int on, in_frame, drawn, ss = 1; static C3D_RenderTarget *rt;
static DVLB_s *dvlb; static shaderProgram_s prog, landprog; static int land_u[6]; static int u_proj, u_shine, u_eye;
static GpuVertex *vb; static uint16_t *ib; static int nv, ni, first;
// The second core stood still for 8 ms in every picture of a battle until the GPU was through with the last one (console, 2026-12-28). Now it makes
// the next one meanwhile (ahead): the commands go to the other half of the buffer, vertices and indices behind or before those still in use, and
// frame_real() waits at the end of the picture, or sooner when there is no room. Textures: gpu_tex and gpu_cell never write to one in use.
static int ahead, target_waits, v0, i0, lim_v = NV, lim_i = NI, busy_v0, busy_v1, busy_i0, busy_i1, cmd_half; static uint32_t aheads, ahead_short; static void frame_real(void);
extern u8 __C3D_Context[]; static u32 *cmd_base; static u32 cmd_size;      // citro3d's own notes: the buffer for commands and its words are at 20 and 24
#define CMD_BUF (*(u32 **)(void *)(__C3D_Context + 20))
#define CMD_WORDS (*(u32 *)(void *)(__C3D_Context + 24))
static C3D_Tex over; static uint8_t *disp; static int over_ok;
static int sw = 400, sh = 240; static uint32_t clear_col; static u32 vb_base;
// Waiting to be freed until the GPU is done with them. A list of 512 was too short for the end of a battle: 92 textures were lost for good,
// and the second battle had no memory left for its pictures (console, 2026-12-28)
static Tex *dead, *dead2, *dead3; static void bury(Tex **l) { for (Tex *t = *l, *n; t; t = n) { n = t->next; C3D_TexDelete(&t->t); free(t); } *l = NULL; }
static struct { uint32_t draws, batches, verts, idx, uploads, texels, wait, lost, sync; } st_;
typedef struct { GpuState s; } Key; static Key cur; static int have_cur;
static struct { GpuState s; uint32_t n; } kinds[48]; static int nkinds;

// ---------------- the second core ----------------
// In a mission everything for the GPU goes through a queue to a thread on the second core: it fills the vertex buffer from the
// game's sorted list and puts the picture together while the game is a whole picture ahead. When the queue is empty the calls
// are done at once, by the caller (menus, planets). citro3d belongs to whoever runs a job.
int slow_on(void); void slow(uint32_t us);
enum { J_BEGIN, J_CLEAR, J_DRAW, J_LIST, J_OVERLAY };
typedef struct { int kind, a, b, c, d; uint32_t e, g; float z; const void *p; const uint16_t *q; void (*f)(void *); GpuState s; } Job;
#define NJ 64
#define PV 1024
#define PI_ 3072
static Job job[NJ]; static volatile uint32_t posted, done; static LightSemaphore work_sem; static LightEvent idle; static int worker_state;
static __thread int on_worker;
static uint32_t tm[6];                                          // us: target, copy, transfer, flush, end, draws
#define TM(k) (tm[k] += (uint32_t)((svcGetSystemTick() - tt) / 268), tt = svcGetSystemTick())
static uint32_t mark, mark0, us_list, us_rest;                       // mark: the jobs up to the last picture's end
static GpuVertex *pool_v; static uint16_t *pool_i; static int pv, pi_, side, scene, listed;
static void do_job(const Job *j);
extern volatile int g_leaving; static u32 core_share;
static void worker(void *a) {
    (void)a; on_worker = 1;
    for (;;) {
        LightSemaphore_Acquire(&work_sem, 1); __sync_synchronize(); if (g_leaving && posted == done) { worker_state = -2; threadExit(0); }
        const Job *j = &job[done % NJ]; uint64_t t = svcGetSystemTick(); if (slow_on()) slow(j->kind == J_LIST ? 9000 : j->kind == J_OVERLAY ? 12000 : 700); do_job(j);
        *(j->kind == J_LIST ? &us_list : &us_rest) += (uint32_t)((svcGetSystemTick() - t) / 268);
        __atomic_add_fetch(&done, 1, __ATOMIC_SEQ_CST); LightEvent_Signal(&idle);
    }
}
static int have_worker(void) {
    if (!worker_state) {
        worker_state = -1; Result r = APT_SetAppCpuTimeLimit(80); if (R_FAILED(r)) r = APT_SetAppCpuTimeLimit(30);
        LightSemaphore_Init(&work_sem, 0, 256); LightEvent_Init(&idle, RESET_STICKY);
        pool_v = malloc(2 * PV * sizeof *pool_v); pool_i = malloc(2 * PI_ * 2);
        if (pool_v && pool_i && access("/3ds/populous/onecore.txt", F_OK) != 0 && R_SUCCEEDED(r) && threadCreate(worker, NULL, 16 * 1024, 0x28, 1, true)) worker_state = 1;
        u32 lim = 0; APT_GetAppCpuTimeLimit(&lim); if (worker_state > 0) core_share = lim; fprintf(stderr, "[gpu] second core: %s, %lu%%\n", worker_state > 0 ? "used" : "not used", (unsigned long)lim);
    }
    return worker_state > 0;
}
// The sums of the music (runtime/mp2.c) also go to the second core, a little more important than the picture there: a frame of it
// takes 2 ms, and a tenth of the first core's time is the game's again. The sound's thread waits without the lock.
static LightSemaphore aside_go; static LightEvent aside_done; static int aside_on; static volatile int aside_busy; static void (*aside_f)(void *); static void *aside_a;
static void aside(void *a) { (void)a; for (;;) { LightSemaphore_Acquire(&aside_go, 1); if (g_leaving) { LightEvent_Signal(&aside_done); threadExit(0); } aside_f(aside_a); __sync_synchronize(); LightEvent_Signal(&aside_done); } }
uint64_t g_aside_t;     // the sound's thread waited so long without the lock
void run_aside(void (*f)(void *), void *a) {
    if (worker_state > 0 && !aside_on) { aside_on = -1; LightSemaphore_Init(&aside_go, 0, 4); LightEvent_Init(&aside_done, RESET_ONESHOT); if (access("/3ds/populous/onecore.txt", F_OK) && threadCreate(aside, NULL, 16 * 1024, 0x27, 1, true)) aside_on = 1; fprintf(stderr, "[snd] music on the second core: %d\n", aside_on); }
    if (worker_state <= 0 || aside_on <= 0 || aside_busy || g_leaving) { f(a); return; }      // the lock is held here, so nobody else is between these lines
    aside_busy = 1; aside_f = f; aside_a = a; uint64_t t = svcGetSystemTick(); gil_unlock(); LightSemaphore_Release(&aside_go, 1); LightEvent_Wait(&aside_done); gil_lock(); aside_busy = 0; g_aside_t += svcGetSystemTick() - t;
}
// A piece of the picture that the first core has the second one do beside its own work (the landscape, drawlist.c): before the last picture is
// drawn on, as this one waits for it. What it takes and how long the first core waited for it: for the log.
static LightSemaphore side_go; static LightEvent side_done; static int side_on; static volatile int side_busy; static void (*side_f)(void); uint32_t side_us, side_wait_us, side_late;
static void side_main(void *a) { (void)a; on_worker = 1; for (;;) { LightSemaphore_Acquire(&side_go, 1); if (g_leaving) { side_busy = 0; LightEvent_Signal(&side_done); threadExit(0); } uint64_t t = svcGetSystemTick(); side_f(); side_us += (uint32_t)((svcGetSystemTick() - t) / 268); __sync_synchronize(); side_busy = 0; LightEvent_Signal(&side_done); } }
int side_ready(void) {
    if (worker_state > 0 && !side_on) { side_on = -1; LightSemaphore_Init(&side_go, 0, 4); LightEvent_Init(&side_done, RESET_STICKY); if (access("/3ds/populous/oneland.txt", F_OK) && threadCreate(side_main, NULL, 16 * 1024, 0x27, 1, true)) side_on = 1; fprintf(stderr, "[land] on the second core: %d\n", side_on); }
    return worker_state > 0 && side_on > 0 && !g_leaving;
}
void side_start(void (*f)(void)) { side_f = f; side_busy = 1; LightEvent_Clear(&side_done); __sync_synchronize(); LightSemaphore_Release(&side_go, 1); }
void side_wait(void) {
    if (side_busy) { side_late++; uint64_t t = svcGetSystemTick(); gil_unlock(); LightEvent_Wait(&side_done); gil_lock(); side_wait_us += (uint32_t)((svcGetSystemTick() - t) / 268); }
    __sync_synchronize();
}
static void wait_for(uint32_t n) {
    if ((int32_t)(done - n) >= 0) return;
    uint64_t t = svcGetSystemTick(); gil_unlock();
    while ((int32_t)(done - n) < 0) { LightEvent_Clear(&idle); if ((int32_t)(done - n) < 0) LightEvent_Wait(&idle); }
    LightEvent_Signal(&idle);   // somebody else may be waiting too
    gil_lock(); st_.sync += (uint32_t)((svcGetSystemTick() - t) / 268); __sync_synchronize();
}
void gpu_sync(void) { while (posted != done && !on_worker) wait_for(posted); }      // others may post while this one waits
static int queued(void) { return posted != done && !on_worker; }
static Job *new_job(int kind) { if (posted - done >= NJ - 1) wait_for(posted - NJ / 2); Job *j = &job[posted % NJ]; memset(j, 0, sizeof *j); j->kind = kind; return j; }
static void post(void) { __sync_synchronize(); __atomic_add_fetch(&posted, 1, __ATOMIC_SEQ_CST); LightSemaphore_Release(&work_sem, 1); }
static uint32_t last_list, arena_job[4]; uint32_t gpu_odd[4];    // seen: the last list still being drawn, its memory still in use, a texture changed, guest code wanted
void gpu_picture_done(void) { if ((int32_t)(done - mark) >= 0 && (int32_t)(done - last_list) < 0) gpu_odd[0]++; wait_for(mark); wait_for(last_list); }
void gpu_arena(int k, int used) { if (used) arena_job[k & 3] = last_list; else if ((int32_t)(done - arena_job[k & 3]) < 0) { int o = stage(ST_WAIT); wait_for(arena_job[k & 3]); stage(o); } }
int gpu_on_worker(void) { return on_worker; }
int gpu_worker_ready(void) { return have_worker(); }
int gpu_post_list(void (*f)(void *), void *arg) {
    if (!scene || !have_worker()) return 0;
    wait_for(mark);                                           // one picture ahead, not two
    bury(&dead3); dead3 = dead2; dead2 = dead; dead = NULL;   // the GPU is done with those
    listed = 1; Job *j = new_job(J_LIST); j->f = f; j->p = arg; post(); last_list = posted; return 1;
}
// Two pictures ahead: the first core waited 3 to 5 ms in each picture for the list before to be drawn, and then had the game's turn to do, 15 ms of it, for
// which it needs nothing of the second core. So the list is only noted, and the wait comes where the memory of the picture before the last is used again
// (gpu_arena) or drawn on (behind), after the turn
uint32_t gpu_two;
void gpu_list_done(void) { if ((int32_t)(done - last_list) >= 0) return; int o = stage(ST_WAIT); wait_for(last_list); stage(o); }
static void behind(void) { if ((int32_t)(done - mark0) >= 0) return; int o = stage(ST_WAIT); wait_for(mark0); stage(o); }
void gpu_pix_ready(void) { if (!on_worker) behind(); }
int gpu_post_next(void (*f)(void *), void *arg) {
    static int off = -1; if (off < 0) off = access("/3ds/populous/notwo.txt", F_OK) == 0;
    if (off || !scene || !have_worker()) return 0;
    behind(); if ((int32_t)(done - last_list) < 0) gpu_two++;
    bury(&dead3); dead3 = dead2; dead2 = dead; dead = NULL;      // one picture more until nobody uses them
    listed = 1; Job *j = new_job(J_LIST); j->f = f; j->p = arg; post(); last_list = posted; return 1;
}

void *gpu_display_mem(int k) { if (!disp) disp = linearMemAlign(DISP_BYTES * 2, 128); if (!disp) rt_fatal("no memory for the screen"); return disp + (k & 1) * DISP_BYTES; }

// core_share: our part of the second core. The HOME menu lives there: with 80 % kept by us it crawls, so it gets them back while it is open
static void on_apt(APT_HookType h, void *p) {
    (void)p; if (h == APTHOOK_ONSUSPEND || h == APTHOOK_ONSLEEP) gpu_sync();
    void light_apt(int away); if (h == APTHOOK_ONSUSPEND || h == APTHOOK_ONSLEEP || h == APTHOOK_ONEXIT) light_apt(1); if (h == APTHOOK_ONRESTORE || h == APTHOOK_ONWAKEUP) light_apt(0);
    extern volatile int g_away; if (h == APTHOOK_ONSUSPEND) g_away = 1; if (h == APTHOOK_ONRESTORE) g_away = 0;      // the card is the HOME menu's
    void fx_away(int back); if (h == APTHOOK_ONSUSPEND || h == APTHOOK_ONRESTORE) fx_away(h == APTHOOK_ONRESTORE);
    if (core_share && h == APTHOOK_ONSUSPEND) { Result r = APT_SetAppCpuTimeLimit(5); fprintf(stderr, "[apt] HOME: second core given back, %lx\n", (unsigned long)r); }
    if (core_share && h == APTHOOK_ONRESTORE) { Result r = APT_SetAppCpuTimeLimit(core_share); fprintf(stderr, "[apt] back in the game, %lx\n", (unsigned long)r); }
}   // the system takes the GPU away
// citro3d keeps the pointer to the last program, also over C3D_Fini, and reads it at the next bind. So whoever frees a program binds
// this one first: it is never freed, and as its code is a copy of its own the next bind of ours loads the shader again.
void gpu_bind_spare(void) {
    static DVLB_s *b; static shaderProgram_s p;
    if (!b) { b = DVLB_ParseFile((u32 *)(uintptr_t)tl_shbin, tl_shbin_size); shaderProgramInit(&p); shaderProgramSetVsh(&p, &b->DVLE[0]); }
    C3D_BindProgram(&p);
}
// A film has the GPU to itself. The game's cursor thread runs on meanwhile and must not start the card again under it:
// taken with the GIL held, and only when no other thread is in the middle of a picture
int g_film, g_film_hits;
static void init(void) {
    if (on) return;
    if (!C3D_Init(0x80000)) rt_fatal("no GPU, film %d, %lu KB free", g_film, (unsigned long)linearSpaceFree() >> 10);
    cmd_base = CMD_WORDS == 0x80000 / 4 && linearGetSize(CMD_BUF) >= 0x80000 && access("/3ds/populous/noahead.txt", F_OK) ? CMD_BUF : NULL; cmd_size = CMD_WORDS; cmd_half = 0; busy_v0 = busy_v1 = busy_i0 = busy_i1 = 0;
    static int told; if (!told++) fprintf(stderr, "[gpu] pictures ahead of the GPU: %d\n", cmd_base != NULL);
    gpu_bind_spare();
    static aptHookCookie ck; static int hooked; if (hooked) aptUnhook(&ck); hooked = 1; aptHook(&ck, on_apt, NULL);   // after citro3d's own, so called before it
    ss = access("/3ds/populous/aa.txt", F_OK) == 0 ? 2 : 1;
    rt = C3D_RenderTargetCreate(240 * ss, 400 * ss, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
    if (!rt) rt_fatal("no video memory");
    C3D_RenderTargetSetOutput(rt, GFX_TOP, GFX_LEFT, GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) | GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) |
        GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB565) | GX_TRANSFER_SCALING(ss == 2 ? GX_TRANSFER_SCALE_XY : GX_TRANSFER_SCALE_NO));
    if (!dvlb) { dvlb = DVLB_ParseFile((u32 *)(uintptr_t)tl_shbin, tl_shbin_size); shaderProgramInit(&prog); shaderProgramSetVsh(&prog, &dvlb->DVLE[0]);
        u_proj = shaderInstanceGetUniformLocation(prog.vertexShader, "projection"); u_shine = shaderInstanceGetUniformLocation(prog.vertexShader, "shine"); u_eye = shaderInstanceGetUniformLocation(prog.vertexShader, "eye");
        shaderProgramInit(&landprog); shaderProgramSetVsh(&landprog, &dvlb->DVLE[1]); static const char *const n[6] = {"mx", "my", "mz", "base", "mid", "fog"};
        for (int i = 0; i < 6; i++) land_u[i] = shaderInstanceGetUniformLocation(landprog.vertexShader, n[i]);
        if (shaderInstanceGetUniformLocation(landprog.vertexShader, "projection") != u_proj || shaderInstanceGetUniformLocation(landprog.vertexShader, "shine") != u_shine) rt_fatal("the two shaders do not match"); }
    // one block: indices, the copy of the 2D picture, vertices; so one call flushes all of it. Each is a request to the system, and slow
    if (!vb) { ib = linearMemAlign(NI * 2 + NV * sizeof *vb, 128); if (ib) vb = (GpuVertex *)(void *)(ib + NI); }
    if (!over_ok) { over_ok = C3D_TexInit(&over, 1024, 512, GPU_RGBA5551); C3D_TexSetFilter(&over, GPU_LINEAR, GPU_LINEAR); }
    if (!vb || !ib || !over_ok) rt_fatal("no memory for the GPU, %lu KB free", (unsigned long)linearSpaceFree() >> 10);
    on = 1;
}
static C3D_RenderTarget *rt400, *rt800;
// ---------------- 3D ----------------
// The picture of the second eye is the same list of commands once more, with another target and another "eye" for the shader (tl.v.pica): the
// first core does nothing for it but note the distances (drawlist.c), the second copies some 30 KB. The GPU draws everything twice.
#define EYE_MOST 16.0f       // how far apart the sky is for the two eyes with the slider all the way up, in pixels
int g_stereo; static C3D_RenderTarget *rtR; static float eye_now; static u32 eye_from; static int eye_bad; static uint32_t eye_pics;
static float slider(void) {
    static int force = -1; static float f; if (force < 0) { force = 0; FILE *q = fopen("/3ds/populous/3d.txt", "r"); if (q) { force = fscanf(q, "%f", &f) == 1; fclose(q); } }
    float s = force ? f : osGet3DSliderState(); return s < 0.05f || s > 1 ? 0 : s;
}
int gpu_stereo(void) { return !eye_bad && slider() > 0; }
static void eye_write(float x) {       // past citro3d, which would put it among the commands that are repeated
    union { float f; u32 u; } v = {x}; u32 p[4] = {0, 0, 0, v.u};       // w, z, y, x
    GPUCMD_AddWrite(GPUREG_VSH_FLOATUNIFORM_CONFIG, 0x80000000u | (u32)u_eye); GPUCMD_AddWrites(GPUREG_VSH_FLOATUNIFORM_DATA, p, 4);
}
static void eye_second(void) {
    u32 *b, size, at; GPUCMD_GetBuffer(&b, &size, &at); u32 n = at - eye_from, end = at;
    if (at < eye_from || end + n + 64 > size) { static int said; if (!said++) fprintf(stderr, "[3d] no room for the second eye: %lu words\n", (unsigned long)n); return; }
    GPUCMD_AddWrite(GPUREG_FRAMEBUFFER_FLUSH, 1); GPUCMD_AddWrite(GPUREG_EARLYDEPTH_CLEAR, 1); eye_write(eye_now / 2);
    GPUCMD_GetBuffer(&b, &size, &at); memcpy(b + at, b + eye_from, n * 4);
    u32 c0 = osConvertVirtToPhys(rt->frameBuf.colorBuf) >> 3, c1 = osConvertVirtToPhys(rtR->frameBuf.colorBuf) >> 3, d0 = osConvertVirtToPhys(rt->frameBuf.depthBuf) >> 3, d1 = osConvertVirtToPhys(rtR->frameBuf.depthBuf) >> 3; int done_ = 0;
    for (u32 i = 0; i < n && i < 400 && done_ != 3; i++) { if (!(done_ & 1) && b[at + i] == c0) { b[at + i] = c1; done_ |= 1; } else if (!(done_ & 2) && b[at + i] == d0) { b[at + i] = d1; done_ |= 2; } }
    if (done_ != 3) { eye_bad = 1; fprintf(stderr, "[3d] the target was not found in the commands (%d): 3D is off\n", done_); return; }
    GPUCMD_SetBufferOffset(at + n); if (!eye_pics++) fprintf(stderr, "[3d] on: %lu words for an eye, %lu KB of VRAM left\n", (unsigned long)n, (unsigned long)vramSpaceFree() >> 10);
}
void gpu_suspend(void) {
    if (g_leaving && aside_on > 0) LightSemaphore_Release(&aside_go, 1);      // its thread ends too
    if (g_leaving && worker_state > 0) { if (gspHasGpuRight()) gpu_sync(); LightSemaphore_Release(&work_sem, 1); for (int i = 0; i < 50 && worker_state > 0; i++) svcSleepThread(10000000); fprintf(stderr, "quit: second core %s\n", worker_state == -2 ? "free" : "still busy"); }
    if (g_leaving && !gspHasGpuRight()) return;     // closed from the HOME menu: the GPU is gone, waiting for it would never end
    gpu_sync();
    if (!on) return;
    frame_real(); if (in_frame) { C3D_FrameEnd(0); in_frame = 0; }
    C3D_FrameSync(); C3D_FrameBegin(0); C3D_FrameEnd(0); if (gfxIs3D()) gfxSet3D(false); if (rtR) C3D_RenderTargetDelete(rtR); rtR = NULL; if (rt800) C3D_RenderTargetDelete(rt800); C3D_RenderTargetDelete(rt400 ? rt400 : rt); rt400 = rt800 = rt = NULL; if (cmd_base) { CMD_BUF = cmd_base; CMD_WORDS = cmd_size; } C3D_Fini(); on = 0;
}

// ---------------- textures ----------------
static uint8_t mort[8][8];
// Every flush of the cache is a request to a system process on the second core, where it stands in line behind our own worker: 0.3 ms each on the
// ordinary 3DS, and a new tile of the landscape made six of them (1.8 ms a tile, 6 to 10 tiles in a picture when the view moves: most of the late
// pictures). Nothing is drawn before the end of a picture, so they are noted here and the second core does them all together (wet_flush).
// Noted after writing: whatever is written during a flush is noted again.
#define WET 48
static struct { uint32_t a, b; } wet[WET]; static int nwet; static LightLock wet_lk = 1; static uint32_t wet_n, wet_calls, wet_bytes, wet_us, end_us;
static void wet_note(const void *p, uint32_t n) {
    uint32_t a = (uint32_t)(uintptr_t)p & ~31u, b = ((uint32_t)(uintptr_t)p + n + 31) & ~31u; int best = -1; uint32_t cost = ~0u;
    __sync_synchronize(); LightLock_Lock(&wet_lk); wet_n++;
    for (int i = 0; i < nwet; i++) { uint32_t lo = a < wet[i].a ? a : wet[i].a, hi = b > wet[i].b ? b : wet[i].b, more = hi - lo - (wet[i].b - wet[i].a); if (more < cost) { cost = more; best = i; } }
    if (best >= 0 && (cost < 65536 || nwet == WET)) { if (a < wet[best].a) wet[best].a = a; if (b > wet[best].b) wet[best].b = b; } else { wet[nwet].a = a; wet[nwet++].b = b; }
    LightLock_Unlock(&wet_lk);
}
static void wet_flush(void) {
    static __typeof__(wet[0]) w[WET]; LightLock_Lock(&wet_lk); int n = nwet; memcpy(w, wet, (size_t)n * sizeof *w); nwet = 0; LightLock_Unlock(&wet_lk);
    for (int i = 0; i < n; i++) GSPGPU_FlushDataCache((void *)(uintptr_t)w[i].a, w[i].b - w[i].a); wet_calls += (uint32_t)n;
    for (int i = 0; i < n; i++) wet_bytes += w[i].b - w[i].a;
}
static void tex_kill(void *p) { Tex *t = p; if (t) { t->next = dead; dead = t; } }
void gpu_tex_free(void *p) { if (p) { gpu_sync(); tex_kill(p); } }
void *gpu_tex(void *old, int w, int h, int fmt, const uint16_t *src, int pitch) {
    Tex *t = old; int W = 8, H = 8; while (W < w) W *= 2; while (H < h) H *= 2;
    if (!mort[1][1]) for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) mort[y][x] = (uint8_t)((x & 1) | (y & 1) << 1 | (x & 2) << 1 | (y & 2) << 2 | (x & 4) << 2 | (y & 4) << 3);
    static const GPU_TEXCOLOR gf[] = {GPU_RGB565, GPU_RGBA5551, GPU_RGBA4};
    // never write to one the GPU may be drawing with (a real one is a picture behind; emulators are not): a new one takes its place
    if (!t || t->w != w || t->h != h || t->t.fmt != gf[fmt] || t->shown) {
        tex_kill(t); t = calloc(1, sizeof *t); if (!t) { static int said; uint32_t heap_left(void); if (said++ < 4) fprintf(stderr, "[gpu] no memory for the notes of a texture, heap %lu KB free\n", (unsigned long)heap_left() >> 10); return NULL; }
        if (!C3D_TexInit(&t->t, (u16)W, (u16)H, gf[fmt])) { static int said; if (said++ < 4) fprintf(stderr, "[gpu] no memory for a %dx%d texture, linear %lu KB free\n", W, H, (unsigned long)linearSpaceFree() >> 10); free(t); return NULL; }
        t->w = w; t->h = h; t->alpha = fmt != TEX_565;
        if (W != w || H != h) fprintf(stderr, "[gpu] odd texture %dx%d\n", w, h);
    }
    uint16_t *d = t->t.data;
    for (int by = 0; by < H; by += 8) for (int bx = 0; bx < W; bx += 8, d += 64) for (int y = 0; y < 8; y++) {   // the memory starts at v = 1
        int sy = by + y; const uint16_t *s = (const uint16_t *)(const void *)((const uint8_t *)src + (sy < h ? sy : sy % h) * pitch); const uint8_t *m = mort[y];
        if (bx + 8 > w) { for (int x = 0; x < 8; x++) { uint32_t c = s[(bx + x) % w]; d[m[x]] = (uint16_t)(fmt == TEX_565 ? c : fmt == TEX_1555 ? c << 1 | c >> 15 : c << 4 | c >> 12); } continue; }
        s += bx;
        if (fmt == TEX_565) for (int x = 0; x < 8; x++) d[m[x]] = s[x];
        else if (fmt == TEX_1555) for (int x = 0; x < 8; x++) d[m[x]] = (uint16_t)(s[x] << 1 | s[x] >> 15);
        else for (int x = 0; x < 8; x++) d[m[x]] = (uint16_t)(s[x] << 4 | s[x] >> 12);
    }
    wet_note(t->t.data, t->t.size); st_.uploads++; st_.texels += (uint32_t)(W * H);
    return t;
}

// Every tile of the landscape has a texture of its own, 32x32, and each was a draw of its own: 600 in a picture. Here they lie side by
// side in sheets of 512x512, and a whole landscape is a few draws. A place is not written again while a picture may still show it.
// Around each goes a line of its own outermost points, as the filter looks half a point beyond the edge: as if it were clamped.
#define SHEETS 5
#define PER 225     // 15 x 15 places of 34 x 34
typedef struct { void *owner; uint32_t stamp; } Cell;
static Tex *sheet[SHEETS]; static Cell *cells; static int nsheet, hand; static uint32_t cell_now = 16, cell_new, cell_none;
void gpu_cell_frame(void) { cell_now++; }
void gpu_cell_free(void *c_, void *owner) { Cell *c = c_; if (c && c->owner == owner) c->owner = NULL; }
int gpu_cell_known(void *cell, void *owner) { Cell *c = cell; return c && c->owner == owner; }      // it has its place: gpu_cell only looks it up
int gpu_cell(void **cell, void *owner, int changed, int w, int h, int fmt, const uint16_t *src, int pitch, float *uv) {
    static const GPU_TEXCOLOR gf[] = {GPU_RGB565, GPU_RGBA5551, GPU_RGBA4}; static int fmt0 = -1;
    Cell *c = *cell; if (c && c->owner != owner) c = NULL;
    if (!c || changed) {
        if (w > 32 || h > 32 || (w & 7) || (h & 7) || (fmt0 >= 0 && fmt != fmt0)) return -1;
        if (!cells && !(cells = calloc(SHEETS * PER, sizeof *cells))) return -1;
        if (c) { c->owner = NULL; c = NULL; }
        for (int n = nsheet * PER; n--; ) { if (++hand >= nsheet * PER) hand = 0; Cell *k = &cells[hand]; if (cell_now - k->stamp > 60 || (!k->owner && cell_now - k->stamp > 5)) { c = k; break; } }
        if (!c && nsheet < SHEETS && linearSpaceFree() > (nsheet < 3 ? 1200 : 2600) * 1024) {      // the game has 512 tiles at most, three sheets hold 675
            Tex *t = calloc(1, sizeof *t); if (!t || !C3D_TexInit(&t->t, 512, 512, gf[fmt])) { free(t); cell_none++; return -1; }
            t->w = t->h = 512; t->alpha = fmt != TEX_565; fmt0 = fmt; hand = nsheet * PER; sheet[nsheet++] = t; c = &cells[hand]; fprintf(stderr, "[gpu] sheet %d for small textures\n", nsheet);
        }
        if (!c) for (int n = nsheet * PER; n--; ) { if (++hand >= nsheet * PER) hand = 0; if (cell_now - cells[hand].stamp > 5) { c = &cells[hand]; break; } }
        if (!c) { cell_none++; return -1; }
        c->owner = owner; *cell = c; int k = (int)(c - cells), x0 = k % PER % 15 * 34, y0 = k % PER / 15 * 34; uint16_t *base = sheet[k / PER]->t.data;
        if (!mort[1][1]) for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) mort[y][x] = (uint8_t)((x & 1) | (y & 1) << 1 | (x & 2) << 1 | (y & 2) << 2 | (x & 4) << 2 | (y & 4) << 3);
        uint16_t at[34]; for (int x = 0; x < w + 2; x++) at[x] = (uint16_t)(((x0 + x) >> 3) * 64 + mort[0][(x0 + x) & 7]);
        for (int y = 0; y < h + 2; y++) {
            const uint16_t *s = (const uint16_t *)(const void *)((const uint8_t *)src + (y < 1 ? 0 : y > h ? h - 1 : y - 1) * pitch); uint16_t *d = base + ((y0 + y) >> 3) * 4096 + mort[(y0 + y) & 7][0]; const uint16_t *o = at + 1;
#define ROW(conv) { uint32_t v = s[0]; d[at[0]] = (uint16_t)(conv); for (int x = 0; x < w; x++) { v = s[x]; d[o[x]] = (uint16_t)(conv); } d[o[w]] = (uint16_t)(conv); }
            if (fmt == TEX_565) ROW(v) else if (fmt == TEX_1555) ROW(v << 1 | v >> 15) else ROW(v << 4 | v >> 12)
#undef ROW
        }
        wet_note(base + (y0 >> 3) * 4096 + (x0 >> 3) * 64, (u32)(((y0 + h + 1) >> 3) - (y0 >> 3)) * 8192 + (u32)(((x0 + w + 1) >> 3) - (x0 >> 3) + 1) * 128);
        cell_new++; st_.uploads++; st_.texels += (uint32_t)(w * h);
    }
    c->stamp = cell_now; int k = (int)(c - cells); uv[0] = (float)(k % PER % 15 * 34 + 1) / 512; uv[1] = (float)(k % PER / 15 * 34 + 1) / 512; uv[2] = (float)w / 512; uv[3] = (float)h / 512; return k / PER;
}

// ---------------- drawing ----------------
static const uint8_t cmp[9] = {GPU_ALWAYS, GPU_NEVER, GPU_LESS, GPU_EQUAL, GPU_LEQUAL, GPU_GREATER, GPU_NOTEQUAL, GPU_GEQUAL, GPU_ALWAYS};
static const uint8_t fac[12] = {GPU_ONE, GPU_ZERO, GPU_ONE, GPU_SRC_COLOR, GPU_ONE_MINUS_SRC_COLOR, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_DST_ALPHA, GPU_ONE_MINUS_DST_ALPHA, GPU_DST_COLOR, GPU_ONE_MINUS_DST_COLOR, GPU_SRC_ALPHA_SATURATE};
// The 640x480 screens (planets) in the 800x240 mode, as the menu has it: at 400 across the small letters were not readable
int plat_wide_ok(void); int gpu_wide(int w) { return w == 640 && ss == 1 && plat_wide_ok(); }
static void output(C3D_RenderTarget *t) {
    C3D_RenderTargetSetOutput(t, GFX_TOP, GFX_LEFT, GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) | GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) |
        GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB565) | GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO));
}
static void points_own(void) {      // the vertices of the game: on the screen already
    C3D_AttrInfo *a = C3D_GetAttrInfo(); AttrInfo_Init(a); AttrInfo_AddLoader(a, 0, GPU_FLOAT, 4); AttrInfo_AddLoader(a, 1, GPU_UNSIGNED_BYTE, 4); AttrInfo_AddLoader(a, 2, GPU_UNSIGNED_BYTE, 4); AttrInfo_AddLoader(a, 3, GPU_FLOAT, 2);
    C3D_BufInfo *b = C3D_GetBufInfo(); BufInfo_Init(b); BufInfo_Add(b, vb, sizeof *vb, 4, 0x3210); vb_base = b->base_paddr;
}
static void start_target(void) {
    if (drawn) return;
    drawn = 1;
    int big = gpu_wide(sw); if (big || !rt400) frame_real();
    if (!rt400) rt400 = rt;
    if (big && !rt800) { rt800 = C3D_RenderTargetCreate(240, 800, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8); if (!rt800) rt_fatal("no video memory for 800 columns"); }
    if (rt != (big ? rt800 : rt400)) { rt = big ? rt800 : rt400; output(rt); }
    eye_now = on_worker && !big && ss == 1 && g_stereo && !eye_bad ? slider() * EYE_MOST : 0;
    if (eye_now > 0) frame_real();
    if (eye_now > 0 && !rtR) {
        rtR = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8); if (!rtR) { eye_bad = 1; eye_now = 0; fprintf(stderr, "[3d] no video memory\n"); }
        else C3D_RenderTargetSetOutput(rtR, GFX_TOP, GFX_RIGHT, GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) | GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB565) | GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO));
    }
    if (ahead) target_waits = 1; else C3D_RenderTargetClear(rt, C3D_CLEAR_ALL, clear_col, 0x00FFFFFF);
    if (eye_now > 0) { C3D_RenderTargetClear(rtR, C3D_CLEAR_ALL, clear_col, 0x00FFFFFF); C3D_FrameDrawOn(rtR); }      // named as one that is drawn on, so the end of the frame brings it to the screen
    eye_write(-eye_now / 2); { u32 *b_, z_; GPUCMD_GetBuffer(&b_, &z_, &eye_from); }
    if (ahead) { C3D_SetFrameBuf(&rt->frameBuf); C3D_SetViewport(0, 0, rt->frameBuf.width, rt->frameBuf.height); } else C3D_FrameDrawOn(rt);
    C3D_BindProgram(&prog);
    C3D_Mtx m; Mtx_OrthoTilt(&m, 0, (float)sw, (float)sh, 0, 0, 1, true); C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, u_proj, &m); C3D_BoolUnifSet(GPU_VERTEX_SHADER, u_shine, false);
    points_own();
    C3D_DepthMap(true, 1.0f, 1.0f); C3D_CullFace(GPU_CULL_NONE); have_cur = 0;
    for (int i = 1; i < 6; i++) C3D_TexEnvInit(C3D_GetTexEnv(i));
}
static void env(int mode, int alpha) {
    C3D_TexEnv *e = C3D_GetTexEnv(0); C3D_TexEnvInit(e);
    GPU_TEVSRC T = GPU_TEXTURE0, D = GPU_PRIMARY_COLOR;
    switch (mode) {
    case 0: C3D_TexEnvSrc(e, C3D_Both, D, D, D); C3D_TexEnvFunc(e, C3D_Both, GPU_REPLACE); break;                 // no texture
    case 1: case 5: case 7: C3D_TexEnvSrc(e, C3D_Both, T, T, T); C3D_TexEnvFunc(e, C3D_Both, GPU_REPLACE); break;    // DECAL, COPY
    case 4: C3D_TexEnvSrc(e, C3D_Both, T, D, D); C3D_TexEnvFunc(e, C3D_Both, GPU_MODULATE); break;                 // MODULATEALPHA
    case 3: C3D_TexEnvSrc(e, C3D_RGB, T, D, T); C3D_TexEnvOpRgb(e, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_ALPHA); C3D_TexEnvFunc(e, C3D_RGB, GPU_INTERPOLATE);
        C3D_TexEnvSrc(e, C3D_Alpha, D, D, D); C3D_TexEnvFunc(e, C3D_Alpha, GPU_REPLACE); break;                    // DECALALPHA
    case 8: C3D_TexEnvSrc(e, C3D_RGB, T, D, D); C3D_TexEnvFunc(e, C3D_RGB, GPU_ADD); C3D_TexEnvSrc(e, C3D_Alpha, D, D, D); C3D_TexEnvFunc(e, C3D_Alpha, GPU_REPLACE); break;
    default: C3D_TexEnvSrc(e, C3D_RGB, T, D, D); C3D_TexEnvFunc(e, C3D_RGB, GPU_MODULATE);                         // MODULATE: alpha of the texture if it has one
        if (alpha) C3D_TexEnvSrc(e, C3D_Alpha, T, T, T); else C3D_TexEnvSrc(e, C3D_Alpha, D, D, D);
        C3D_TexEnvFunc(e, C3D_Alpha, GPU_REPLACE);
    }
}
static void blend(const GpuState *s) {
    int a = s->srcblend, b = s->dstblend; if (a == 12) a = 5, b = 6; else if (a == 13) a = 6, b = 5; if (a > 11) a = 2; if (b > 11) b = 1;
    if (s->blend) C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, fac[a], fac[b], fac[a], fac[b]); else C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
}
// bench.txt: what costs the GPU its time? Every 5 seconds of a mission something else is left out (gpu_report counts on)
static int var; static uint32_t gpu_sum, gpu_n; static const char *const var_name[] = {"all", "no textures", "no blending", "no depth", "no 2D", "no scene", "no filter"};
// ---- a batch that differs from the last one in its texture only (nine of ten): citro3d looks through all its state for it and makes
// the same 44 words, call by call. They are written here at once. The first ones of every run are made by citro3d and compared.
static Tex *pend; static int odd_state = 1, quick, quick_bad, same_n;      // pend: a texture citro3d has not been told of
static void quick_words(u32 *w, Tex *t, int n, const uint16_t *ix, u32 base) {
    int k = 0;
    if (t) { w[0] = t->t.border; w[1] = 0x804f0081; w[2] = t->t.dim; w[3] = t->t.param; w[4] = t->t.lodParam; w[5] = osConvertVirtToPhys(t->t.data) >> 3; w[6] = t->t.fmt; w[7] = 0x000f008e; w[8] = 0x11001; w[9] = 0xb0080; w[10] = 0x10000; w[11] = 0x40080; w[12] = 1; w[13] = 0xf008b; k = 14; }
    static const u32 q[30] = {0x300, 0x2025e, 1, 0xf025f, 0, 0xf0227, 0, 0xf0228, 0, 0xf022a, 0x100, 0x20229, 0x100, 0x20253, 0, 0x10245, 1, 0xf022f, 1, 0x10245, 0, 0x20229, 0, 0x20253, 1, 0xf0231, 0, 0x8025e, 0, 0x8025e};
    memcpy(w + k, q, sizeof q); w[k + 4] = (osConvertVirtToPhys(ix) - base) | 0x80000000u; w[k + 6] = (u32)n;
}
static void draw_batch(int n, const uint16_t *ix) {
    if (quick > 0 && !odd_state) {
        u32 *b, size, at; GPUCMD_GetBuffer(&b, &size, &at); quick_words(b + at, pend, n, ix, vb_base); GPUCMD_SetBufferOffset(at + (pend ? 44 : 30)); pend = NULL; return;
    }
    int cmp_ = !quick_bad && !odd_state; u32 *b, size, at, end, w[44]; int len = pend ? 44 : 30;
    if (pend) C3D_TexBind(0, &pend->t);
    GPUCMD_GetBuffer(&b, &size, &at); C3D_DrawElements(GPU_TRIANGLES, n, C3D_UNSIGNED_SHORT, ix); GPUCMD_GetBuffer(&b, &size, &end);
    if (cmp_) {
        quick_words(w, pend, n, ix, vb_base); if ((int)(end - at) == len && !memcmp(b + at, w, (size_t)len * 4)) same_n++; else { quick_bad = 1; for (u32 i = at; i < end && i < at + 60; i += 2) fprintf(stderr, "[gpu] word %08lx %08lx\n", (unsigned long)b[i + 1], (unsigned long)b[i]); }
        if (quick_bad || same_n == 100) { quick = !quick_bad && access("/3ds/populous/noquick.txt", F_OK) != 0; quick_bad = 1; fprintf(stderr, "[gpu] short batches: %s, %d alike, %lu words\n", quick ? "used" : "not used", same_n, (unsigned long)(end - at)); }
    }
    pend = NULL; odd_state = 0;
}
static void apply(const GpuState *s_) {
    GpuState v_ = *s_; const GpuState *s = &v_; if (var == 1) v_.tex = 0; if (var == 2) v_.blend = 0; if (var == 3) v_.zenable = 0; if (var == 6) v_.mag_linear = v_.min_linear = 0;
    const GpuState *o = have_cur ? &cur.s : NULL; Tex *t = (Tex *)(uintptr_t)s->tex, *ot = o ? (Tex *)(uintptr_t)o->tex : NULL;
    odd_state = 1; if (pend) { C3D_TexBind(0, &pend->t); pend = NULL; }
    if (!o || o->zenable != s->zenable || o->zwrite != s->zwrite || o->zfunc != s->zfunc) C3D_DepthTest(s->zenable, s->zenable ? cmp[s->zfunc > 8 ? 8 : s->zfunc] : GPU_ALWAYS, s->zenable && s->zwrite ? GPU_WRITE_ALL : GPU_WRITE_COLOR);
    if (!o || o->blend != s->blend || o->srcblend != s->srcblend || o->dstblend != s->dstblend) blend(s);
    if (!o || o->alphatest != s->alphatest || o->alphafunc != s->alphafunc || o->alpharef != s->alpharef) C3D_AlphaTest(s->alphatest, cmp[s->alphafunc > 8 ? 8 : s->alphafunc], s->alpharef);
    if (!o || o->mapblend != s->mapblend || !t != !ot || (t && ot && t->alpha != ot->alpha)) env(t ? s->mapblend ? s->mapblend : 2 : 0, t && t->alpha);
    if (t && (t != ot || o->clamp != s->clamp || o->mag_linear != s->mag_linear || o->min_linear != s->min_linear)) {
        C3D_TexSetFilter(&t->t, s->mag_linear ? GPU_LINEAR : GPU_NEAREST, s->min_linear ? GPU_LINEAR : GPU_NEAREST);
        C3D_TexSetWrap(&t->t, s->clamp ? GPU_CLAMP_TO_EDGE : GPU_REPEAT, s->clamp ? GPU_CLAMP_TO_EDGE : GPU_REPEAT); C3D_TexBind(0, &t->t);
    }
    cur.s = *s; have_cur = 1; if (t) t->shown = 1;
}
static int cmd_check(const char *who) {                       // the room left for GPU commands; none at all means the frame was ended under us
    u32 *b, size, at; GPUCMD_GetBuffer(&b, &size, &at);
    if (!b) rt_fatal("%s: no command buffer, thread %d, jobs %lu/%lu, kind %d, in frame %d, target %d, scene %d, listed %d, %d vertices, %d indices", who, on_worker, (unsigned long)done, (unsigned long)posted, job[done % NJ].kind, in_frame, drawn, scene, listed, nv, ni);
    return (int)(size - at);
}
// spy.txt ("x y" per line, up to 4 points): everything that is drawn over those points, in order, while pictures are taken
static int spy_n = -1, spy_x[4], spy_y[4]; int g_spy = 0; static uint32_t spy_pic, spy_of; static char spy_txt[6000]; static int spy_len;      // only the last picture is kept: the log holds little
void gpu_spy_out(void) { if (spy_len) { fwrite(spy_txt, 1, (size_t)spy_len, stderr); } }
static void spy(void) {
    if (spy_n < 0) { spy_n = 0; FILE *f = fopen("/3ds/populous/spy.txt", "r"); if (f) { while (spy_n < 4 && fscanf(f, "%d %d", &spy_x[spy_n], &spy_y[spy_n]) == 2) spy_n++; fclose(f); } }
    if (!spy_n || !g_spy || !on_worker) return;
    for (int i = first; i + 2 < ni; i += 3) for (int p = 0; p < spy_n; p++) {
        const GpuVertex *a = &vb[ib[i]], *b = &vb[ib[i + 1]], *c = &vb[ib[i + 2]]; float x = (float)spy_x[p] + .5f, y = (float)spy_y[p] + .5f;
        float d = (b->x - a->x) * (y - a->y) - (b->y - a->y) * (x - a->x), e = (c->x - b->x) * (y - b->y) - (c->y - b->y) * (x - b->x), g = (a->x - c->x) * (y - c->y) - (a->y - c->y) * (x - c->x);
        if (!((d >= 0 && e >= 0 && g >= 0) || (d <= 0 && e <= 0 && g <= 0)) || d + e + g == 0) continue;
        const u32 *w = (const u32 *)a; Tex *t = (Tex *)(uintptr_t)cur.s.tex; const GpuState *s = &cur.s;
        if (spy_of != spy_pic) { spy_of = spy_pic; spy_len = 0; } if (spy_len > (int)sizeof spy_txt - 330) return;
        spy_len += snprintf(spy_txt + spy_len, 320, "[spy] %lu point %d: tex %p %dx%d fmt %d a%d, first texel %04x, z %.5f, colour %08lx %08lx, uv %.3f %.3f, map %d blend %d %d-%d test %d %d>%d depth %d%d%d clamp %d spec %d (%.0f %.0f)(%.0f %.0f)(%.0f %.0f)\n", (unsigned long)spy_pic, p, (void *)t, t ? t->w : 0, t ? t->h : 0, t ? (int)t->t.fmt : 0, t ? t->alpha : 0,
            t ? ((uint16_t *)t->t.data)[t->w * t->h / 2] : 0, a->z, (unsigned long)w[4], (unsigned long)w[5], *(const float *)&w[6], *(const float *)&w[7], s->mapblend, s->blend, s->srcblend, s->dstblend, s->alphatest, s->alphafunc, s->alpharef, s->zenable, s->zwrite, s->zfunc, s->clamp, s->specular, a->x, a->y, b->x, b->y, c->x, c->y);
    }
}
static void flush(void) {
    if (ni == first) return;
    if (spy_n) spy();
    if (var == 5) { first = ni; return; }
    int left = cmd_check("flush"); static int least = 1 << 30; if (left < least - 4096) { least = left; fprintf(stderr, "[gpu] room for commands: %d words, batch %lu\n", left, (unsigned long)st_.batches); }
    draw_batch(ni - first, ib + first);
    if (cur.s.specular) {    // the shine is a second colour, which the chip has no room for: added in a second pass
        GpuState o = cur.s; C3D_BoolUnifSet(GPU_VERTEX_SHADER, u_shine, true); env(0, 0); C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ONE, GPU_ZERO, GPU_ONE);
        C3D_DepthTest(o.zenable, o.zenable ? GPU_LEQUAL : GPU_ALWAYS, GPU_WRITE_COLOR); C3D_AlphaTest(false, GPU_ALWAYS, 0);
        C3D_DrawElements(GPU_TRIANGLES, ni - first, C3D_UNSIGNED_SHORT, ib + first);
        C3D_BoolUnifSet(GPU_VERTEX_SHADER, u_shine, false); have_cur = 0; odd_state = 1;
    }
    first = ni; st_.batches++;
}
// ---------------- the landscape ----------------
void *gpu_land_mem(uint32_t bytes) { return linearSpaceFree() > bytes + 2048 * 1024 ? linearMemAlign(bytes, 128) : NULL; }
void gpu_land_wet(const void *p, uint32_t n) { wet_note(p, n); }
void gpu_land_begin(const LandView *v) {      // after gpu_batch: its state stays
    flush(); if (pend) { C3D_TexBind(0, &pend->t); pend = NULL; }
    C3D_BindProgram(&landprog); const float *f = (const float *)v; for (int i = 0; i < 6; i++, f += 4) C3D_FVUnifSet(GPU_VERTEX_SHADER, land_u[i], f[0], f[1], f[2], f[3]);
    C3D_BoolUnifSet(GPU_VERTEX_SHADER, u_shine, false); C3D_CullFace(GPU_CULL_FRONT_CCW);
    C3D_AttrInfo *a = C3D_GetAttrInfo(); AttrInfo_Init(a); AttrInfo_AddLoader(a, 0, GPU_SHORT, 4); AttrInfo_AddLoader(a, 1, GPU_UNSIGNED_BYTE, 4); AttrInfo_AddLoader(a, 2, GPU_SHORT, 2);
}
void gpu_land_draw(const LandVertex *from, const uint16_t *ix, int n, int shine) {      // with the state of the last gpu_batch
    flush(); if (pend) { C3D_TexBind(0, &pend->t); pend = NULL; }
    C3D_BufInfo *b = C3D_GetBufInfo(); BufInfo_Init(b); BufInfo_Add(b, from, sizeof *from, 3, 0x210);
    C3D_DrawElements(GPU_TRIANGLES, n, C3D_UNSIGNED_SHORT, ix); st_.batches++; st_.idx += (uint32_t)n;
    if (shine) {      // as in flush()
        const GpuState *o = &cur.s; C3D_BoolUnifSet(GPU_VERTEX_SHADER, u_shine, true); env(0, 0); C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ONE, GPU_ZERO, GPU_ONE);
        C3D_DepthTest(o->zenable, o->zenable ? GPU_LEQUAL : GPU_ALWAYS, GPU_WRITE_COLOR); C3D_AlphaTest(false, GPU_ALWAYS, 0);
        C3D_DrawElements(GPU_TRIANGLES, n, C3D_UNSIGNED_SHORT, ix); C3D_BoolUnifSet(GPU_VERTEX_SHADER, u_shine, false); st_.batches++;
    }
    have_cur = 0; odd_state = 1;
}
void gpu_land_end(void) { C3D_BindProgram(&prog); C3D_BoolUnifSet(GPU_VERTEX_SHADER, u_shine, false); C3D_CullFace(GPU_CULL_NONE); points_own(); have_cur = 0; odd_state = 1; }
static uint32_t gpu_last;
void gpu_rec(uint32_t v[4]) {      // for the black box: the GPU's last picture, the second core since the last call, batches, vertices
    static uint32_t l, b, n; uint32_t a[3] = {us_list, st_.batches, st_.verts};
    v[0] = gpu_last; v[1] = a[0] >= l ? a[0] - l : a[0]; v[2] = a[1] >= b ? a[1] - b : a[1]; v[3] = a[2] >= n ? a[2] - n : a[2]; l = a[0]; b = a[1]; n = a[2];
}
extern volatile int g_vcopy; extern void *g_vcopy_from, *g_vcopy_to; extern uint32_t g_vcopy_n; static volatile uint64_t last_begin;
// No picture for a while (a level loads for many seconds): then the thread that reads the effects has them copied itself. With the lock held and no job
// left nobody else uses citro3d
static int showing;
static int vcopy_free(void) { extern volatile int g_away; return !in_frame && !g_film && !showing && posted == done && !g_away && !g_leaving && g_vcopy && svcGetSystemTick() - last_begin > 26811186; }
void gpu_vcopy_idle(void) {
    if (!vcopy_free()) {
#ifdef SLOWTEST
        static uint64_t l; uint64_t t = svcGetSystemTick(); if (t - l > 268111856ull) { l = t; fprintf(stderr, "[vc] on %d frame %d film %d showing %d jobs %lu, last %lu ms ago\n", on, in_frame, g_film, showing, (unsigned long)(posted - done), (unsigned long)((t - last_begin) / 268111)); }
#endif
        return;
    }
    gil_lock(); if (vcopy_free() && gspHasGpuRight()) {
        if (on) C3D_SyncTextureCopy((u32 *)g_vcopy_from, 0, (u32 *)g_vcopy_to, 0, g_vcopy_n, 8);
        else { GX_TextureCopy((u32 *)g_vcopy_from, 0, (u32 *)g_vcopy_to, 0, g_vcopy_n, 8); svcSleepThread(3000000); }      // citro3d is off: straight to the chip, 64 KB take less than 1 ms; whoever asked compares every byte
        __dmb(); g_vcopy = 3; } gil_unlock();
}
#ifdef GPULAG      // a GPU as slow as the real one, for the emulator: ms after the end of a picture
static uint64_t lag_t;
static int gpu_free(void) { return svcGetSystemTick() - lag_t > GPULAG * 268111ull && C3D_FrameBegin(C3D_FRAME_NONBLOCK); }
#else
#define gpu_free() C3D_FrameBegin(C3D_FRAME_NONBLOCK)
#endif
static void gpu_begun(void) {
    uint32_t g = (uint32_t)(C3D_GetDrawingTime() * 1000); gpu_sum += g; gpu_n++; gpu_last = g;
    // effects on their way into the video memory (gamepatch.c), which the CPU may only read. When a picture begins, the last one is through
    last_begin = svcGetSystemTick(); if (g_vcopy == 2) g_vcopy = 3; else if (g_vcopy == 1) { __dmb(); GX_TextureCopy((u32 *)g_vcopy_from, 0, (u32 *)g_vcopy_to, 0, g_vcopy_n, 8); g_vcopy = 2; }
}
static void frame_new(void) { spy_pic++; in_frame = 1; drawn = 0; target_waits = 0; have_cur = 0; pend = NULL; odd_state = 1; clear_col = 0x000000FF; }
static int begin_ahead(int w) {
    if (!on || in_frame || !cmd_base || worker_state <= 0 || w != 400 || ss != 1 || !rt400 || rt != rt400 || g_stereo || g_film || g_leaving) return 0;
    int uv = busy_v1 - busy_v0, ui = busy_i1 - busy_i0, a = busy_v1, b = busy_i1; lim_v = NV; lim_i = NI;
    if (a + uv + uv / 2 + 1024 > NV || b + ui + ui / 2 + 2048 > NI) { a = b = 0; lim_v = busy_v0; lim_i = busy_i0; if (lim_v < 1024 || lim_i < 2048) return 0; }
    cmd_half ^= 1; CMD_BUF = cmd_base + (cmd_half ? cmd_size / 2 : 0); CMD_WORDS = cmd_size / 2; GPUCMD_SetBuffer(CMD_BUF, CMD_WORDS, 0);
    frame_new(); nv = v0 = a; ni = first = i0 = b; ahead = 1; aheads++; return 1;
}
static void frame_real(void) {
    if (!ahead) return;
    u32 *b, size, at; GPUCMD_GetBuffer(&b, &size, &at); uint64_t t = svcGetSystemTick();
    while (!gpu_free()) {
        if (on_worker) { if (g_leaving && !gspHasGpuRight()) { worker_state = -2; threadExit(0); } svcSleepThread(100000); continue; }
        gil_unlock(); svcSleepThread(200000); gil_lock(); if (!ahead) return;
    }
    st_.wait += (uint32_t)((svcGetSystemTick() - t) / 268); GPUCMD_SetBufferOffset(at); ahead = 0; lim_v = NV; lim_i = NI; gpu_begun();
    if (target_waits) { target_waits = 0; C3D_RenderTargetClear(rt, C3D_CLEAR_ALL, clear_col, 0x00FFFFFF); rt->used = true; }
}
static int room(int v, int i) {
    if (nv + v <= lim_v && ni + i <= lim_i) return 1;
    if (ahead) { ahead_short++; frame_real(); if (nv + v <= lim_v && ni + i <= lim_i) return 1; }
    st_.lost++; return 0;
}
static void begin_frame(void) {
    init();
    if (in_frame) return;
    uint64_t t = svcGetSystemTick();
    while (!gpu_free()) {   // the last picture is still being drawn: others may run, and one of them may begin the frame
        if (on_worker) { if (g_leaving && !gspHasGpuRight()) { worker_state = -2; threadExit(0); } svcSleepThread(100000); continue; }
        gil_unlock(); svcSleepThread(200000); gil_lock(); if (in_frame) return; init();
    }
    st_.wait += (uint32_t)((svcGetSystemTick() - t) / 268);
    frame_new(); nv = ni = first = v0 = i0 = 0; lim_v = NV; lim_i = NI; gpu_begun();
    if (on_worker) return;
    bury(&dead); bury(&dead2); bury(&dead3);
}
// The game shows its cursor from a thread of its own. While a scene is being made that picture is left out (the scene's own
// comes in a moment), and no scene begins while such a picture is under way: both would use the one frame of citro3d.
static Thread owner; static int showing, solid; static uint32_t left_out, early;
void gpu_begin_scene(int w, int h, const uint16_t *bg, int pitch) { (void)bg; (void)pitch;
    while (showing) { gil_unlock(); svcSleepThread(100000); gil_lock(); }
    if (!on_worker) behind();
    owner = threadGetCurrent(); scene = 1; if (queued()) { Job *j = new_job(J_BEGIN); j->a = w; j->b = h; post(); } else { if (!begin_ahead(w)) begin_frame(); sw = w; sh = h; } }
int gpu_batch(const GpuState *want) {
    if (!in_frame) return 0;
    start_target(); st_.draws++;
    GpuState n = *want; const GpuState *s = &n; n.flat = 0; n.cull = 1;           // what makes no difference here must not split a batch
    if (!n.alphatest) n.alphafunc = n.alpharef = 0; if (!n.blend) n.srcblend = n.dstblend = 0; if (!n.tex) n.clamp = n.mag_linear = n.min_linear = n.mapblend = 0;
    if (have_cur && n.specular != cur.s.specular) {                                // a shine of 0 adds nothing: both kinds go in one batch
        GpuState c = cur.s; c.specular = n.specular; if (!memcmp(&c, s, sizeof c)) { cur.s.specular = 1; return 1; }
    }
    if (!have_cur || memcmp(&cur.s, s, sizeof *s)) {
        flush(); apply(s);
        extern int rt_verbose; if (!rt_verbose) return 1;
        int k = 0; GpuState q = *s; q.tex = q.tex != 0; while (k < nkinds && memcmp(&kinds[k].s, &q, sizeof q)) k++;
        if (k == nkinds && nkinds < 48) kinds[nkinds++].s = q;
        if (k < 48) kinds[k].n++;
    }
    return 1;
}
int gpu_retex(void *t_) {      // the last batch's state with another texture; 0: gpu_batch must do it
    Tex *t = t_, *ot = have_cur ? (Tex *)(uintptr_t)cur.s.tex : NULL;
    if (!in_frame || !drawn || !t || !ot || t->alpha != ot->alpha || cur.s.specular || var) return 0;
    st_.draws++; if (t == ot) return 1;
    flush(); const GpuState *s = &cur.s;
    C3D_TexSetFilter(&t->t, s->mag_linear ? GPU_LINEAR : GPU_NEAREST, s->min_linear ? GPU_LINEAR : GPU_NEAREST);
    C3D_TexSetWrap(&t->t, s->clamp ? GPU_CLAMP_TO_EDGE : GPU_REPEAT, s->clamp ? GPU_CLAMP_TO_EDGE : GPU_REPEAT);
    pend = t; cur.s.tex = (uint32_t)(uintptr_t)t; t->shown = 1; return 1;
}
int gpu_room(int v, int i, GpuVertex **o, uint16_t **q) {
    if (!drawn) { st_.lost++; return -1; } if (!room(v, i)) return -1;
    int b = nv; *o = vb + b; *q = ib + ni; nv += v; ni += i; st_.verts += (uint32_t)v; st_.idx += (uint32_t)i; return b;
}
int gpu_sheet(int n, const GpuState *want) { GpuState s = *want; s.tex = (uint32_t)(uintptr_t)sheet[n]; if (!in_frame) return 0; start_target(); if (have_cur && s.specular != cur.s.specular) { flush(); have_cur = 0; } return gpu_batch(&s); }
static void draw_now(const GpuState *s, const GpuVertex *v, int n, const uint16_t *ix, int m);
void gpu_draw(const GpuState *s, const GpuVertex *v, int n, const uint16_t *ix, int m) {
    if (queued()) {
        if (!ix) m = 0;
        if (pv + n > PV || pi_ + m > PI_) gpu_sync();         // too much to be copied
        else {
            Job *j = new_job(J_DRAW); GpuVertex *o = pool_v + side * PV + pv; uint16_t *q = pool_i + side * PI_ + pi_;
            memcpy(o, v, (size_t)n * sizeof *o); if (m) memcpy(q, ix, (size_t)m * 2); pv += n; pi_ += m;
            j->s = *s; j->p = o; j->a = n; j->q = m ? q : NULL; j->b = m; post(); return;
        }
    }
    draw_now(s, v, n, ix, m);
}
static void draw_now(const GpuState *s, const GpuVertex *v, int n, const uint16_t *ix, int m) {
    if (!in_frame || n <= 0) return;
    int pts = s->prim == PRIM_POINTS, need_v = pts ? n * 4 : n, need_i = pts ? n * 6 : ix ? m : n;
    if (!room(need_v, need_i)) return;
    gpu_batch(s);
    uint16_t *d = ib + ni; GpuVertex *o = vb + nv;
    if (pts) for (int i = 0; i < n; i++, o += 4) {
        for (int k = 0; k < 4; k++) { o[k] = v[i]; if (k & 1) o[k].x += 1; if (k & 2) o[k].y += 1; }
        static const uint8_t q[6] = {0, 1, 2, 2, 1, 3}; for (int k = 0; k < 6; k++) *d++ = (uint16_t)(nv + i * 4 + q[k]);
    } else {
        memcpy(o, v, (size_t)n * sizeof *v);
        if (ix) for (int i = 0; i < m; i++) d[i] = (uint16_t)(nv + ix[i]); else for (int i = 0; i < n; i++) d[i] = (uint16_t)(nv + i);
    }
    nv += need_v; ni += need_i; st_.verts += (uint32_t)need_v; st_.idx += (uint32_t)need_i;
}
static void clear_now(int x, int y, int w, int h, uint32_t flags, uint32_t c, float z) {
    if (!in_frame) return;
    if (!drawn && x <= 0 && y <= 0 && w >= sw && h >= sh) { if (flags & 1) clear_col = (c & 0xffffff) << 8 | 0xff; return; }   // the depth is cleared anyway
    float a = (float)x, b = (float)y, e = a + (float)w, f = b + (float)h;
    GpuVertex q[4] = {{a, b, z, 1, c, 0, 0, 0}, {e, b, z, 1, c, 0, 0, 0}, {a, f, z, 1, c, 0, 0, 0}, {e, f, z, 1, c, 0, 0, 0}}; static const uint16_t qi[6] = {0, 1, 2, 2, 1, 3};
    GpuState s = {.prim = PRIM_TRIANGLES, .zenable = (flags & 2) != 0, .zwrite = (flags & 2) != 0, .zfunc = 8, .cull = 1};
    if (!(flags & 1)) { s.blend = 1; s.srcblend = 1; s.dstblend = 2; }
    draw_now(&s, q, 4, qi, 6);
}
void gpu_clear(int x, int y, int w, int h, uint32_t flags, uint32_t c, float z) {
    if (!queued()) { clear_now(x, y, w, h, flags, c, z); return; }
    Job *j = new_job(J_CLEAR); j->a = x; j->b = y; j->c = w; j->d = h; j->e = flags; j->g = c; j->z = z; post();
}
void gpu_end_scene(uint16_t *out, int pitch) { (void)out; (void)pitch; }

static void overlay_now(const uint16_t *pix, int w, int h);
int gpu_overlay(const uint16_t *pix, int w, int h) {
    if (g_film) { left_out++; return 0; }
    extern int g_flip; static uint32_t flips, t_flip; uint32_t t_ = (uint32_t)osGetTime(); static int w_was; if (w != w_was) { w_was = w; flips = 0; } if (g_flip) { flips++; t_flip = t_; }
    // not a flip: the cursor moved. In a scene its 2D is not drawn yet; between two scenes it would show without any: a flash (missions; the map of the planets went black)
    // In a mission never, however long ago the last flip was: after the game had stood still for over half a second the picture without a scene was black (2026-12-27)
#ifdef SLOWTEST
    { int old_way(void); if (!g_flip && flips && w == 400 && t_ - t_flip >= 500 && !(owner && threadGetCurrent() != owner) && !showing) { fprintf(stderr, "[black] a picture without a scene, %lu ms after the last, listed %d\n", (unsigned long)(t_ - t_flip), listed); if (old_way()) goto as_before; } }
#endif
    if (!g_flip && flips && (w == 400 || t_ - t_flip < 500)) { early++; return 0; }
#ifdef SLOWTEST
    as_before:
#endif
    if ((owner && threadGetCurrent() != owner) || showing) { left_out++; return 0; }    // between two scenes as well: it would show without one
    if (!listed) solid = !scene;
    // the first "Loading" after the map of the planets comes with a scene below, and its white would let that through: a picture without any hole near its edges covers all
    if (!listed && !solid && w == 640) { int holes = 0; for (int x = 8; x < 640; x += 24) holes += (pix[20 * 1024 + x] & 1) + (pix[460 * 1024 + x] & 1); if (!holes) solid = 1; }
    int l = listed; scene = listed = 0;
    if (!l) { showing = 1; gpu_sync(); overlay_now(pix, w, h); showing = 0; return 1; }
    solid = 0; Job *j = new_job(J_OVERLAY); j->p = pix; j->a = w; j->b = h; post(); mark0 = mark; mark = posted; side ^= 1; pv = pi_ = 0; return 1;
}
void gpu_film(int begin) {
    if (!begin) { g_film = 0; fprintf(stderr, "[movie] pictures of other threads kept out: %d\n", g_film_hits); g_film_hits = 0; return; }
    g_film = 1; while (showing) { gil_unlock(); svcSleepThread(500000); gil_lock(); }
    gpu_suspend();
}
static void do_job(const Job *j) {
    switch (j->kind) {
    case J_BEGIN: if (!begin_ahead(j->a)) begin_frame(); sw = j->a; sh = j->b; break;
    case J_CLEAR: clear_now(j->a, j->b, j->c, j->d, j->e, j->g, j->z); break;
    case J_DRAW: draw_now(&j->s, j->p, j->a, j->q, j->b); break;
    case J_LIST: j->f((void *)(uintptr_t)j->p); break;
    default: overlay_now(j->p, j->a, j->b);
    }
}
// The screen gets 5 or 6 bits of a colour's 8. In a sky of slowly changing blue each step was a stripe (mission 7). A small pattern of 0 to 7
// on top of the finished scene, under the 2D, before the low bits are cut off, mixes the two neighbours instead.
static C3D_Tex mixtex; static int mix_ok = -1;
static void dither(void) {
    if (mix_ok < 0) {
        mix_ok = access("/3ds/populous/nodither.txt", F_OK) != 0 && C3D_TexInit(&mixtex, 8, 8, GPU_RGB8); if (!mix_ok) return;
        static const uint8_t b[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}}; uint8_t *d = mixtex.data;
        for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) { int k = (x & 1) | (y & 1) << 1 | (x & 2) << 1 | (y & 2) << 2 | (x & 4) << 2 | (y & 4) << 3, r = b[y & 3][x & 3]; d[k * 3] = d[k * 3 + 2] = (uint8_t)(r >> 1); d[k * 3 + 1] = (uint8_t)(r >> 2); }
        C3D_TexSetFilter(&mixtex, GPU_NEAREST, GPU_NEAREST); C3D_TexSetWrap(&mixtex, GPU_REPEAT, GPU_REPEAT); GSPGPU_FlushDataCache(d, 192);
    }
    if (!mix_ok || nv + 8 > NV || ni + 12 > NI) return;
    GpuVertex *o = vb + nv; const float u = 400 / 8.0f, v = 240 / 8.0f;
    o[0] = (GpuVertex){0, 0, 0, 1, ~0u, 0, 0, 0}; o[1] = (GpuVertex){400, 0, 0, 1, ~0u, 0, u, 0}; o[2] = (GpuVertex){0, 240, 0, 1, ~0u, 0, 0, v}; o[3] = (GpuVertex){400, 240, 0, 1, ~0u, 0, u, v};
    static const uint8_t qi[6] = {0, 1, 2, 2, 1, 3}; for (int k = 0; k < 6; k++) ib[ni + k] = (uint16_t)(nv + qi[k]);
    env(1, 0); C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR); C3D_AlphaTest(false, GPU_ALWAYS, 0); C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ONE, GPU_ZERO, GPU_ONE); C3D_TexBind(0, &mixtex);
    C3D_DrawElements(GPU_TRIANGLES, 6, C3D_UNSIGNED_SHORT, ib + ni); wet_note(ib + ni, 12); wet_note(o, 4 * sizeof *o); nv += 4; ni += 6; first = ni; have_cur = 0; odd_state = 1; pend = NULL;
}
static void overlay_now(const uint16_t *pix, int w, int h) {
    begin_frame(); uint64_t tt = svcGetSystemTick(); sw = w; sh = h; start_target(); flush(); frame_real(); if (w == 400 && ss == 1 && !solid) dither(); TM(0);
    int W = w > 512 ? 1024 : 512, H = h > 256 ? 512 : 256;
    // No copy: the game draws into the other of its two pictures by now. It comes back to this one after the next flip and a scene,
    // and before it hands that scene over it waits for the second core to begin the picture after this one, which waits for the GPU.
    GSPGPU_FlushDataCache(pix, (u32)(W * h * 2));
    TM(1);
    over.width = (u16)W; over.height = (u16)H; C3D_TexSetFilter(&over, w > 400 ? GPU_LINEAR : GPU_NEAREST, w > 400 ? GPU_LINEAR : GPU_NEAREST);
    // With flags of 0 citro3d flushes the cache for the whole linear heap in every frame: 16 ms on a real console, old or New.
    // Everything that was written is flushed here piece by piece; the commands by the flag, so they are split off with it first.
    // This goes first, before the scene: so the GPU takes it at once, and scene and 2D are one list of commands.
    GX_DisplayTransfer((u32 *)(uintptr_t)pix, GX_BUFFER_DIM((u32)W, (u32)H), over.data, GX_BUFFER_DIM((u32)W, (u32)H), GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(1) | GX_TRANSFER_RAW_COPY(0) |
        GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGB5A1) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB5A1) | GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO));
    TM(2);
    float u = (float)w / (float)W, v = (float)h / (float)H, fw = (float)w, fh = (float)h; GpuVertex *o = vb + nv;
    o[0] = (GpuVertex){0, 0, 0, 1, ~0u, 0, 0, 0}; o[1] = (GpuVertex){fw, 0, 0, 1, ~0u, 0, u, 0}; o[2] = (GpuVertex){0, fh, 0, 1, ~0u, 0, 0, v}; o[3] = (GpuVertex){fw, fh, 0, 1, ~0u, 0, u, v};
    static const uint8_t qi[6] = {0, 1, 2, 2, 1, 3}; for (int k = 0; k < 6; k++) ib[ni + k] = (uint16_t)(nv + qi[k]);
    wet_note(ib + i0, (u32)(ni + 6 - i0) * 2); wet_note(vb + v0, (u32)(nv + 4 - v0) * sizeof *vb); TM(3);      // nothing runs on the GPU before the end of the frame
    C3D_TexEnv *e = C3D_GetTexEnv(0); C3D_TexEnvInit(e); C3D_TexEnvSrc(e, C3D_Both, GPU_TEXTURE0, GPU_TEXTURE0, GPU_TEXTURE0); C3D_TexEnvFunc(e, C3D_Both, GPU_REPLACE);
    C3D_TexEnvOpAlpha(e, GPU_TEVOP_A_ONE_MINUS_SRC_ALPHA, GPU_TEVOP_A_ONE_MINUS_SRC_ALPHA, GPU_TEVOP_A_ONE_MINUS_SRC_ALPHA);
    C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR); C3D_AlphaTest(!solid, GPU_GREATER, 127); C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO); C3D_TexBind(0, &over);
    if (var != 4) C3D_DrawElements(GPU_TRIANGLES, 6, C3D_UNSIGNED_SHORT, ib + ni);
    if (eye_now > 0) eye_second();
    if (!gfxIsWide() && gfxIs3D() != (eye_now > 0)) gfxSet3D(eye_now > 0);
    busy_v0 = v0; busy_v1 = nv + 4; busy_i0 = i0; busy_i1 = ni + 6;
    uint64_t te = svcGetSystemTick(); wet_flush(); uint64_t tf = svcGetSystemTick(); C3D_FrameEnd(GX_CMDLIST_FLUSH); wet_us += (uint32_t)((tf - te) / 268); end_us += (uint32_t)((svcGetSystemTick() - tf) / 268); in_frame = 0; TM(4);
#ifdef GPULAG
    lag_t = svcGetSystemTick();
#endif
}
void gpu_where(void) {         // for the freeze report: the queue, the frame, and what the chip itself says
    fprintf(stderr, "[still] picture jobs %lu of %lu, kind %d, last end %lu, worker %d, in frame %d drawn %d scene %d listed %d showing %d, batches %lu, music aside %d, right %d\n", (unsigned long)done, (unsigned long)posted, job[done % NJ].kind, (unsigned long)mark, worker_state, in_frame, drawn, scene, listed, showing, (unsigned long)st_.batches, aside_busy, gspHasGpuRight());
    static const u32 reg[] = {0x400034, 0x400018, 0x400C18, 0x4018E0, 0x4018E8, 0x4018F0, 0x401000 + 4 * 0x10}; u32 v;
    fprintf(stderr, "[still] chip:"); for (unsigned i = 0; i < sizeof reg / sizeof *reg; i++) { v = 0; if (R_SUCCEEDED(GSPGPU_ReadHWRegs(reg[i], &v, 4))) fprintf(stderr, " %06lx=%08lx", (unsigned long)reg[i], (unsigned long)v); } fprintf(stderr, "\n");
}
void gpu_report(uint32_t f) {
    if (!f || !on) return;
    if (aheads) { fprintf(stderr, "[gpu] begun ahead of the GPU %lu of %lu, no room %lu\n", (unsigned long)aheads, (unsigned long)f, (unsigned long)ahead_short); aheads = ahead_short = 0; }
    fprintf(stderr, "[gpu] per frame: %lu draws in %lu batches, %lu vertices, %lu indices, %lu textures (%lu texels), waiting %lu us + %lu for the second core (%lu + %lu us of work), GPU %d us, commands %d%%; lost %lu, linear %lu KB free, VRAM %lu KB\n", (unsigned long)(st_.draws / f), (unsigned long)(st_.batches / f),
            (unsigned long)(st_.verts / f), (unsigned long)(st_.idx / f), (unsigned long)(st_.uploads / f), (unsigned long)(st_.texels / f), (unsigned long)(st_.wait / f), (unsigned long)(st_.sync / f), (unsigned long)(us_list / f), (unsigned long)(us_rest / f), (int)(gpu_n ? gpu_sum / gpu_n : 0), (int)(C3D_GetCmdBufUsage() * 100), (unsigned long)st_.lost,
            (unsigned long)linearSpaceFree() >> 10, (unsigned long)vramSpaceFree() >> 10);
    fprintf(stderr, "[gpu] end of a picture, us: target %lu, copy %lu, transfer %lu, flush %lu, end %lu\n", (unsigned long)(tm[0] / f), (unsigned long)(tm[1] / f), (unsigned long)(tm[2] / f), (unsigned long)(tm[3] / f), (unsigned long)(tm[4] / f)); memset(tm, 0, sizeof tm);
    fprintf(stderr, "[gpu] flushes asked for %lu, done in %lu requests, %lu KB, %lu us; citro3d %lu us\n", (unsigned long)(wet_n / f), (unsigned long)(wet_calls / f), (unsigned long)(wet_bytes / f / 1024), (unsigned long)(wet_us / f), (unsigned long)(end_us / f)); wet_n = wet_calls = wet_bytes = wet_us = end_us = 0;
    static int said; while (said < nkinds) { GpuState *s = &kinds[said++].s; fprintf(stderr, "[gpu] state: tex %d prim %d z %d%d%d blend %d %d-%d test %d %d>%d map %d spec %d flat %d lin %d%d clamp %d cull %d\n", (int)s->tex, s->prim, s->zenable, s->zwrite, s->zfunc,
            s->blend, s->srcblend, s->dstblend, s->alphatest, s->alphafunc, s->alpharef, s->mapblend, s->specular, s->flat, s->mag_linear, s->min_linear, s->clamp, s->cull); }
    if (nsheet) fprintf(stderr, "[gpu] sheets %d, tiles put in %lu, no place %lu\n", nsheet, (unsigned long)cell_new, (unsigned long)cell_none); cell_new = cell_none = 0;
    extern uint32_t land_odd[4]; if (land_odd[0] | land_odd[1] | land_odd[2]) fprintf(stderr, "[land] no room for a tile %lu, gloss missed %lu, single objects %lu\n", (unsigned long)land_odd[0], (unsigned long)land_odd[1], (unsigned long)land_odd[2]);
    if (left_out) fprintf(stderr, "[gpu] %lu pictures of the cursor's thread left out\n", (unsigned long)left_out);
    if (early) fprintf(stderr, "[gpu] %lu unfinished pictures left out\n", (unsigned long)early);
    left_out = early = 0;
    { extern uint32_t pack_n[4]; fprintf(stderr, "[pack] small pictures added %lu, pages emptied %lu, the game's own way %lu\n", (unsigned long)pack_n[0], (unsigned long)pack_n[1], (unsigned long)pack_n[2]); memset(pack_n, 0, sizeof pack_n); }
    { static uint32_t two; fprintf(stderr, "[gpu] lists handed over before the last one was drawn: %lu\n", (unsigned long)(gpu_two - two)); two = gpu_two; }
    if (gpu_odd[0] | gpu_odd[1] | gpu_odd[2] | gpu_odd[3]) fprintf(stderr, "[gpu] odd: second list %lu, memory in use %lu, texture changed %lu, guest code %lu\n", (unsigned long)gpu_odd[0], (unsigned long)gpu_odd[1], (unsigned long)gpu_odd[2], (unsigned long)gpu_odd[3]);
    static int bench = -1; if (bench < 0) bench = access("/3ds/populous/bench.txt", F_OK) == 0;
    if (bench) { if (sw == 400) fprintf(stderr, "[bench] %s: GPU %lu us\n", var_name[var], (unsigned long)(gpu_n ? gpu_sum / gpu_n : 0)); var = sw == 400 ? (var + 1) % 7 : 0; }
    gpu_sum = gpu_n = 0;
    memset(&st_, 0, sizeof st_); us_list = us_rest = 0;
}
