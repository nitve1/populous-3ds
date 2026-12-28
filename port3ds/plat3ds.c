#ifndef VERSION_TEXT
#define VERSION_TEXT "0.2.9"      // a trial says its own: make XFLAGS=
#endif
#include <time.h>
// 3DS platform: the game on the top screen, a panel with keys and a trackpad on the bottom one, input as Win32
// messages and DirectInput, logging, test script.
#include <3ds.h>
#include "gpu3ds.h"
#include "plat3ds.h"
#include "../runtime/rt.h"
#include "../runtime/input.h"
#include "../runtime/ddraw.h"
#include <math.h>
#include <stdarg.h>
#include "panel3ds.h"
#include "power3ds.h"
#include <malloc.h>
#include <unistd.h>

#define DIR3 "/3ds/populous"
int g_mouse_x = 320, g_mouse_y = 240;
uint32_t g_start_ms;
extern uint32_t g_heap_now, g_heap_peak;
static int tex_w = 640, tex_h = 480;
static u32 main_tid;
volatile int g_quit;   // set when leaving: our own threads stop touching anything
#define PARK() do { if (g_quit) threadExit(0); } while (0)

uint64_t mach_absolute_time(void) {   // ns; 268111856 ticks per second
    uint64_t t = svcGetSystemTick();
    return t / 268111856ull * 1000000000ull + t % 268111856ull * 1000000000ull / 268111856ull;
}

// verbose runs: a high-priority thread that reports where every guest thread is
static volatile int step;
int g_home_waits;      // HOME was pressed while a saved game is on its way to the card
static CPU *dbg_cpu[16]; static uint32_t dbg_tid[16]; static int dbg_n;
void dbg_add_thread(CPU *R, uint32_t tid) { if (dbg_n < 16) { dbg_cpu[dbg_n] = R; dbg_tid[dbg_n++] = tid; } }
static uint32_t nframes; uint32_t g_frames; extern uint32_t part_us[2];
void nav_state(int *); uint32_t g_frame_sp;      // where the main thread's own stack was at the end of the last picture
extern char __exidx_start[]; static int named, naming_len;
void log_sync(void);
static void where(const char *why) {      // every thread of the game: registers and the return addresses on its stack, then the main thread's own
    extern uint32_t gil_next, gil_serving; static char b[700]; int st[4] = {0}; nav_state(st);
    fprintf(stderr, "[%s] %lu s, frames %lu, gil next %lu serving %lu contended %d, keys waiting %d, naming %d, letters %d, touch %d\n", why, (unsigned long)(now_ms() - g_start_ms) / 1000, (unsigned long)nframes, (unsigned long)gil_next, (unsigned long)gil_serving, gil_contended, st[0], st[1], st[2], st[3]);
    for (int i = 0; i < dbg_n; i++) {
        CPU *R = dbg_cpu[i]; int o = snprintf(b, sizeof b, "[%s] guest thread %lx eax=%lx ecx=%lx edx=%lx esi=%lx edi=%lx esp=%lx:", why, (unsigned long)dbg_tid[i], (unsigned long)R->eax, (unsigned long)R->ecx, (unsigned long)R->edx, (unsigned long)R->esi, (unsigned long)R->edi, (unsigned long)R->esp);
        if (R->esp > 0x8000000u) for (uint32_t a = R->esp & ~3u, k = 0; k < 24 && a < R->esp + 4096 && o < 660; a += 4) {
            uint32_t v = rd32(a); if (v >= GA(0x401000) && v < GA(0x56d000)) { o += snprintf(b + o, sizeof b - (size_t)o, " %lx", (unsigned long)v); k++; }
        }
        fprintf(stderr, "%s\n", b);
    }
    if (g_frame_sp) {
        // above 0x100000, not from it on: the word before the program is nobody's, and the number 0x100000 itself lay on the stack once (crash on the console, 2026-12-29)
        int o = snprintf(b, sizeof b, "[%s] our stack:", why); uint32_t end = (uint32_t)__exidx_start;
        for (uint32_t a = g_frame_sp + 256, k = 0; a > g_frame_sp - 3072 && k < 60 && o < 660; a -= 4) { uint32_t v = *(volatile uint32_t *)a; if (v > 0x100000 && v < end && (v & 3) == 0 && (*(volatile uint32_t *)(v - 4) & 0x0f000000) == 0x0b000000) { o += snprintf(b + o, sizeof b - (size_t)o, " %lx", (unsigned long)v); k++; } }
        fprintf(stderr, "%s\n", b);
    }
#ifdef POPTB_D3D
    fflush(stderr); log_sync(); { void gpu_where(void); gpu_where(); }
#endif
    fflush(stderr); log_sync();
}
static void watchdog(void *arg) {         // always there: the picture stands still for 4 s, then 12 s: where is everybody? A loading takes up to 12
    (void)arg; uint32_t fr = 0, still = 0;
    for (;;) {
        svcSleepThread(500000000ll); PARK(); if (!nframes) continue;
        if (nframes != fr) { if (still >= 8) fprintf(stderr, "[still] over after %lu ms\n", (unsigned long)still * 500); fr = nframes; still = 0; continue; }
        still++; if (still == 8 || still == 9 || still == 24 || still == 60) where("still");
    }
}

#ifdef PROF   // sampling profiler: prof_cur is set by every recompiled function (see prof.sh)
volatile uint32_t prof_cur, prof_st[256]; volatile int prof_in, prof_id, prof_d; static volatile int in_mission;
static struct { uint32_t f, n; } ph[3][4096]; static uint32_t ph_total[3];   // missions, menus and maps, loading (no frame for 0.3 s)
int net_test(void);
static void prof_say(void) {     // the most sampled functions into the log
    static const char *const nm[3] = {"mission", "menu", "loading"};
    for (int k = 0; k < 3; k++) for (int r = 0; r < 45; r++) {
        int m = 0; for (int j = 1; j < 4096; j++) if (ph[k][j].n > ph[k][m].n) m = j;
        if (!ph[k][m].n) break;
        fprintf(stderr, "[prof] %s %lx %lu of %lu\n", nm[k], (unsigned long)ph[k][m].f, (unsigned long)ph[k][m].n, (unsigned long)ph_total[k]); ph[k][m].n = 0;
    }
}
static void sampler(void *arg) {
    (void)arg; uint32_t turn = 0, still = 1000, fr = 0, idle = 0;
    for (;;) {
        svcSleepThread(1000000); PARK();
        int k = in_mission ? 0 : 1;
        if (nframes != fr) { fr = nframes; idle = 0; } else if (++idle > 300) k = 2;
        if (!k) { uint32_t tn = rd32(GA(0x88571cu)); if (tn != turn) { turn = tn; still = 0; } else if (++still > 250) continue; }   // only while turns go by
        else if (k == 1 && now_ms() - g_start_ms < 40000) continue;
        extern volatile int stage_now; uint32_t f = prof_cur; { static uint16_t by[13][4096]; static uint32_t nb; static int off; uint32_t j = (f * 2654435761u) >> 20; static uint32_t who[4096]; while (who[j] && who[j] != f) j = (j + 1) & 4095; if (!k) { extern volatile int bench_late __attribute__((weak)); int sn = stage_now; if (sn == ST_TURN && &bench_late && bench_late) sn = ST_ROWS; who[j] = f; if (by[sn][j] < 65535) by[sn][j]++; if (++nb % 10000 == 0 && !off) { FILE *o = fopen(DIR3 "/stagef.txt", "w"); if (o) { for (int q = 0; q < 13; q++) for (int z = 0; z < 4096; z++) if (by[q][z]) fprintf(o, "%d %lx %u\n", q, (unsigned long)who[z] - 0x7c00000ul, by[q][z]); fclose(o); } } } } uint32_t i = (f * 2654435761u) >> 20;
#ifdef PROFSLOW      // only the turns that took longer than that many ms
        static uint32_t ring[4096], deep[512][12]; static int rn, last; int in = prof_in; if (in != last) { last = in; if (rn > PROFSLOW) { for (int r = 0; r < rn && r < 512; r++) { uint32_t g = ring[r], j = (g * 2654435761u) >> 20; while (ph[0][j].n && ph[0][j].f != g) j = (j + 1) & 4095; ph[0][j].f = g; ph[0][j].n++; ph_total[0]++; }
            fprintf(stderr, "[slow turn] %d\n", rn); static FILE *o2; if (!o2) o2 = fopen(DIR3 "/stacks.txt", "w"); if (o2) { for (int r = 0; r < rn && r < 512; r++) { for (int j = 0; j < 12; j++) if (deep[r][j]) fprintf(o2, "%lx ", (unsigned long)deep[r][j] - 0x7c00000ul); fputc('\n', o2); } fputs("-\n", o2); fflush(o2); } static int wr; if (++wr % 4 == 0) { FILE *o = fopen(DIR3 "/prof.txt", "w"); if (o) { for (int j = 0; j < 4096; j++) if (ph[0][j].n) fprintf(o, "%lx %lu\n", (unsigned long)ph[0][j].f, (unsigned long)ph[0][j].n); fclose(o); } } } rn = 0; } if (!in) continue;
        if (rn < 512) { ring[rn] = f; int d = prof_d, k0 = d > 12 ? d - 12 : 0; for (int j = 0; j < 12; j++) deep[rn][j] = k0 + j < d ? prof_st[(k0 + j) & 255] : 0; }
        rn++; continue;
#endif
        while (ph[k][i].n && ph[k][i].f != f) i = (i + 1) & 4095;
        ph[k][i].f = f; ph[k][i].n++;
        if (++ph_total[k] % 2000 == 0 && !net_test()) {
            static const char *const nm[3] = {DIR3 "/prof.txt", DIR3 "/prof_menu.txt", DIR3 "/prof_load.txt"};
            FILE *o = fopen(nm[k], "w");
            if (o) { for (int j = 0; j < 4096; j++) if (ph[k][j].n) fprintf(o, "%lx %lu\n", (unsigned long)ph[k][j].f, (unsigned long)ph[k][j].n); fclose(o); }
        }
    }
}
#endif
static void ticker(void *arg) { (void)arg; for (;;) { svcSleepThread(4000000); PARK(); gil_contended = 1; } }

static void panel_init(void);
static void input_thread(void *arg);
void log_open(const char *), log_sync(void), log_close(void);
#ifndef BENCH
#define LOGNAME "/log.txt"
#elif defined PROF
#define LOGNAME "/profil.txt"
#else
#define LOGNAME "/test.txt"
#endif
void plat_init(void) {
    svcGetThreadId(&main_tid, CUR_THREAD_HANDLE);
    gfxInit(GSP_RGB565_OES, GSP_RGB565_OES, false);
    gfxSetDoubleBuffering(GFX_BOTTOM, false);
    gfxSwapBuffers();
    log_open(DIR3 LOGNAME);
    bool n3 = false; APT_CheckNew3DS(&n3);
    if (n3) osSetSpeedupEnable(true);   // 804 MHz and the L2 cache
    fprintf(stderr, "New 3DS: %d, app memory %lu KB, used %lu KB\n", n3,
            osGetMemRegionSize(MEMREGION_APPLICATION) >> 10, osGetMemRegionUsed(MEMREGION_APPLICATION) >> 10);
    { void fx_install(void), language_start(void), set_load(void); fx_install(); language_start(); set_load(); }
    g_start_ms = now_ms();
    threadCreate(ticker, NULL, 4096, 0x1F, -2, true);
#ifdef PROF
    threadCreate(sampler, NULL, 8192, 0x19, -2, true);
#endif
    panel_init();
    threadCreate(input_thread, NULL, 8192, 0x21, -2, true);
    threadCreate(watchdog, NULL, 8192, 0x1A, -2, true);
}
// Whatever a service does while the console closes us, the process ends: the user had to switch the console off otherwise
volatile int g_leaving; static volatile int left_apt;
// aptExit only gets the closing ready; what tells the system that we are done (APT_CloseApplication) libctru leaves to the very end of
// its own exit, as __system_retAddr. Without it the process just vanishes, and the console says that an error has occurred.
extern void (*__system_retAddr)(void);
static void (*say_closed)(void);
static void apt_leave(void) { void (*was)(void) = __system_retAddr; aptExit(); if (__system_retAddr != was) say_closed = __system_retAddr; }
static void last_resort(void *a) {
    (void)a; for (int i = 0; i < 30 && left_apt < 2; i += left_apt >= 0) svcSleepThread(100000000);
    if (left_apt < 1) { left_apt = 1; apt_leave(); if (say_closed) say_closed(); }
    svcSleepThread(3000000000ll); svcExitProcess();
}
static void panel_show_note(void);
void plat_quit(int code) {
    fprintf(stderr, "quit %d\n", code); fflush(stderr); log_sync();
    // libctru's exit() frees the heaps while the other threads still use them: that took the whole console down.
    // So park our threads, close the services and let the kernel end the process with everything in it.
    static int leaving; if (leaving++) for (;;) svcSleepThread(1000000000);      // a second thread wanted to leave too
#ifdef PROF
    if (net_test()) prof_say();
#endif
    { void save_flush(int most_ms); save_flush(30000); }      // a saved game still on its way to the card
    g_leaving = 1; threadCreate(last_resort, NULL, 8192, 0x18, -2, true);
    int by_system = aptShouldClose(); fprintf(stderr, "quit: GPU right %d, closed by the system %d\n", gspHasGpuRight(), by_system);
uint32_t t_quit = now_ms();
#define STEP(s) do { fprintf(stderr, "quit: %s, %lu ms\n", s, (unsigned long)(now_ms() - t_quit)); log_sync(); } while (0)   // on the card at once: if the console goes down, the last line tells where
#ifdef POPTB_D3D
    { void gpu_suspend(void); gpu_suspend(); } STEP("GPU stopped");               // before the memory it reads is gone
#endif
    g_quit = 1;
    svcSleepThread(60000000);
    void snd_quit(void); snd_quit(); STEP("sound stopped");
#ifdef POPTB_D3D
    // Closed from the HOME menu: it waits for us, so nothing may hold us up. Else the results go to the PC, and the bottom screen says so
    { void net_results(void); int net_test(void); if (net_test() && !by_system) { left_apt = -1000; panel_show_note(); net_results(); left_apt = 0; } }
#endif
    bool n3 = false; APT_CheckNew3DS(&n3); if (n3) osSetSpeedupEnable(false);
    { void light_on(void); light_on(); } gfxExit(); STEP("screens given back");
    // what __appExit does, the card last, so that the log tells which of them does not come back
    APT_SetAppCpuTimeLimit(0); STEP("second core given back");
    hidExit(); STEP("buttons given back");
    if (left_apt) for (;;) svcSleepThread(1000000000);
    left_apt = 1; apt_leave(); STEP(say_closed ? "APT left, the system is still to be told" : "APT left");
    srvExit(); STEP("services left, now the end of the process");
    log_close(); archiveUnmountAll(); fsExit(); left_apt = 2;
    if (say_closed) say_closed();
    svcExitProcess();
    for (;;) svcSleepThread(1000000000);
}
void plat_error(const char *msg) {
    fflush(NULL); { void light_on(void); light_on(); }
    consoleInit(GFX_TOP, NULL);
    printf("Populous 3DS\n\n%s\n\nPress START to quit.\n", msg);
    fflush(stderr); log_sync(); aptSetHomeAllowed(false);      // the HOME menu went down when the game was left from here through it
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;
        gfxFlushBuffers(); gfxSwapBuffers(); gspWaitForVBlank();
    }
    aptSetHomeAllowed(true); plat_quit(3);
}

// ---------------- video ----------------
// Palette entries are kept as spread RGB565 (g in the high half) so that four of them can be summed.
#define SPREAD 0x07E0F81Fu
static uint32_t spal[256], last_pal[256];
static uint32_t conv_us, stat_ms, stat_frames;

// 400x240: one game pixel per screen pixel
static void to_screen_native(const uint8_t *pix, int pitch) {
    uint16_t *top = (uint16_t *)gfxGetFramebuffer(GFX_TOP, GFX_LEFT, NULL, NULL);
    static uint16_t p16[256];
    for (int i = 0; i < 256; i++) p16[i] = (uint16_t)(spal[i] | spal[i] >> 16);
    // Blocks of 32 x 16 pixels: 16 rows of the source stay in the cache, and the screen is written 8 pixels at a time in
    // the order of its memory, which is what the memory of the console does fastest.
    for (int by = 224; by >= 0; by -= 16) for (int bx = 0; bx < 400; bx += 32) {
        const uint8_t *s = pix + (by + 15) * pitch + bx; uint32_t *d = (uint32_t *)(void *)(top + bx * 240 + 224 - by);
        for (int x = bx + 32 > 400 ? 400 - bx : 32; x--; s++, d += 112) {
            const uint8_t *q = s;
            for (int k = 0; k < 2; k++, q -= 8 * pitch, d += 4) {
#define TWO(i) (p16[q[-(i) * pitch]] | (uint32_t)p16[q[-(i + 1) * pitch]] << 16)
                register uint32_t a __asm__("r4") = TWO(0), b __asm__("r5") = TWO(2), c __asm__("r6") = TWO(4), e __asm__("r8") = TWO(6);
                __asm__ volatile("stmia %0, {%1, %2, %3, %4}" : : "r"(d), "r"(a), "r"(b), "r"(c), "r"(e) : "memory");
            }
        }
    }
}

// 640x480 (menus): the 800x240 mode, over the whole width: 4 columns become 5, each weighted by what it covers; rows are averaged in pairs. x, y, w, h: multiples of 16
static void to_screen_menu(const uint8_t *pix, int pitch, int x0, int y0, int w0, int h0) {
    uint16_t *top = (uint16_t *)gfxGetFramebuffer(GFX_TOP, GFX_LEFT, NULL, NULL);
    for (int by = y0; by < y0 + h0; by += 16) for (int bx = x0; bx < x0 + w0; bx += 16)
        for (int y = by; y < by + 16; y += 4) {      // two rows of the result at a time
            const uint8_t *s = pix + y * pitch + bx, *t = s + pitch, *q = t + pitch, *r = q + pitch;
            uint32_t *w = (uint32_t *)(void *)(top + bx / 4 * 5 * 240 + 238 - y / 2);
#define SAME(k) (((const uint32_t *)(const void *)s)[k] | ((const uint32_t *)(const void *)t)[k] | ((const uint32_t *)(const void *)q)[k] | ((const uint32_t *)(const void *)r)[k])
            if (!(SAME(0) | SAME(1) | SAME(2) | SAME(3))) { uint32_t c = spal[0] | spal[0] >> 16; c = (c & 0xffff) | c << 16; for (int x = 0; x < 20; x++, w += 120) *w = c; continue; }   // black space
            for (int x = 0; x < 16; x += 4) {
                uint32_t a[4], b[4];
                for (int i = 0; i < 4; i++) { a[i] = spal[s[x + i]] + spal[t[x + i]]; b[i] = spal[q[x + i]] + spal[r[x + i]]; }
                const uint32_t u[5] = {a[0] * 4, a[0] + a[1] * 3, (a[1] + a[2]) * 2, a[2] * 3 + a[3], a[3] * 4}, v[5] = {b[0] * 4, b[0] + b[1] * 3, (b[1] + b[2]) * 2, b[2] * 3 + b[3], b[3] * 4};
                for (int i = 0; i < 5; i++, w += 120) { uint32_t c = (u[i] >> 3) & SPREAD, d = (v[i] >> 3) & SPREAD; *w = ((d | d >> 16) & 0xffff) | (c | c >> 16) << 16; }
            }
        }
}

// The same for emulators, which show only the left half of the 800x240 mode, and for the original 2DS: 640x480 to
// 400x240, every pixel weighted by the area it covers (8 columns become 5, 2 rows become 1; the weights add up to 32)
static void to_screen_menu400(const uint8_t *pix, int pitch, int x0, int y0, int w0, int h0) {
    uint16_t *top = (uint16_t *)gfxGetFramebuffer(GFX_TOP, GFX_LEFT, NULL, NULL);
    for (int by = y0 / 2; by < (y0 + h0) / 2; by += 8) for (int bx = x0 / 8; bx < (x0 + w0) / 8; bx += 2)
        for (int y = by; y < by + 8; y++) {
            const uint8_t *s = pix + y * 2 * pitch + bx * 8, *t = s + pitch;
            uint16_t *w = top + bx * 5 * 240 + 239 - y;
            for (int x = 0; x < 2; x++, s += 8, t += 8) {
                if (!(((const uint32_t *)(const void *)s)[0] | ((const uint32_t *)(const void *)s)[1] | ((const uint32_t *)(const void *)t)[0] | ((const uint32_t *)(const void *)t)[1])) { uint32_t v = spal[0] | spal[0] >> 16; for (int i = 0; i < 5; i++, w += 240) *w = (uint16_t)v; continue; }
                uint32_t c[8], d[5];
                for (int i = 0; i < 8; i++) c[i] = spal[s[i]] + spal[t[i]];
                d[0] = c[0] * 10 + c[1] * 6; d[1] = c[1] * 4 + c[2] * 10 + c[3] * 2; d[2] = (c[3] + c[4]) * 8;
                d[3] = c[4] * 2 + c[5] * 10 + c[6] * 4; d[4] = c[6] * 6 + c[7] * 10;
                for (int i = 0; i < 5; i++, w += 240) { uint32_t v = (d[i] >> 5) & SPREAD; *w = (uint16_t)(v | v >> 16); }
            }
        }
}
static Tiles lag;                                // where the hidden buffer of the top screen is older than the visible one
static int menu_shown, skip_top, pal_new, wide;
static void menu_to_screen(const uint8_t *pix, int pitch, int wide, int all) {
    Tiles now, t; uint64_t any = 0; int x, y, w, h;
    if (all || pal_new || !menu_shown || !g_present_tiles) memset(&now, 0xff, sizeof now); else now = *g_present_tiles;
    for (int i = 0; i < 30; i++) { now.row[i] &= (1ull << 40) - 1; any |= now.row[i]; t.row[i] = now.row[i] | lag.row[i]; }
    if (!any) { skip_top = 1; return; }          // the visible buffer already shows this
    if (!menu_shown) t = now;
    lag = now; menu_shown = 1;
    while (tiles_next(&t, &x, &y, &w, &h)) if (wide) to_screen_menu(pix, pitch, x, y, w, h); else to_screen_menu400(pix, pitch, x, y, w, h);
}

int show_fps;                    // off unless /3ds/populous/fps.txt is there; the bottom screen of the menu and SELECT + Y change it
#define FPS_FILE "/3ds/populous/fps.txt"
static void digit(uint16_t *top, int x, int y, int d, uint16_t col) {   // 3x5 dots, 2 pixels each; 10 = m, 11 = s
    static const uint16_t f[] = {075557, 026227, 071747, 071717, 055711, 074717, 074757, 071111, 075757, 075717, 005775, 003636};
    for (int i = 0; i < 6; i++) for (int j = 0; j < 10; j++) if (f[d] >> (14 - (j / 2 * 3 + i / 2)) & 1) top[(x + i) * 240 + 239 - y - j] = col;
}
static void draw_fps(uint16_t *top) {   // frames per second and the time of the last frame, top right
    static uint32_t t0, n, fps, last; uint32_t now = now_ms(); static uint32_t seen, ms, n0;
    if (nframes != seen) { ms = now - last; last = now; seen = nframes; } n = nframes - n0;      // pictures shown, not the cursor's thread asking for one
    if (now - t0 >= 500) { fps = (n * 1000 + (now - t0) / 2) / (now - t0); t0 = now; n0 = nframes; }
    if (ms > 999) ms = 999;
    for (int x = 330; x < 398; x++) for (int y = 2; y < 16; y++) top[x * 240 + 239 - y] = 0;
    uint16_t col = fps >= 28 ? 0x07E0 : fps >= 18 ? 0xFFE0 : 0xF9E7;
    if (fps > 99) fps = 99;
    digit(top, 332, 4, (int)(fps / 10), col); digit(top, 340, 4, (int)(fps % 10), col);
    digit(top, 356, 4, (int)(ms / 100), 0xFFFF); digit(top, 364, 4, (int)(ms / 10 % 10), 0xFFFF); digit(top, 372, 4, (int)(ms % 10), 0xFFFF);
    digit(top, 382, 4, 10, 0x8410); digit(top, 390, 4, 11, 0x8410);
}
static void show_top(void) {
    u16 w, h; u8 *f = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, &w, &h);
    GSPGPU_FlushDataCache(f, w * h * 2u);
    gfxScreenSwapBuffers(GFX_TOP, false);
}

int plat_wide_ok(void) {
    static int wide_ok = -1;
    if (wide_ok < 0) { u8 m = 0; cfguInit(); CFGU_GetSystemModel(&m); cfguExit();
        s64 emu = 0; svcGetSystemInfo(&emu, 0x20000, 0);   // non-zero in Citra and its successors
        wide_ok = (m != 3 && !emu) || access(DIR3 "/widetest.txt", F_OK) == 0;      // the test: an emulator shows half of it, the pictures of the screen are whole
    }
    return wide_ok;
}
static int last_flat;       // the last picture came without the 3D card
static void to_screen(const uint8_t *pix, int w, int h, int pitch, int pal, int all) {
    int wide_ok = plat_wide_ok();
    int menu = pal && w == 640 && h == 480; skip_top = 0; if (!menu) menu_shown = 0;
    if (wide != (menu && wide_ok)) {
        wide = menu && wide_ok; menu_shown = 0;
        gfxSetWide(wide);
        for (int i = 0; i < 2; i++) {   // both buffers: borders of the previous mode
            u16 tw, th; u8 *f = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, &tw, &th);
            memset(f, 0, tw * th * 2u);
            show_top(); gspWaitForVBlank();
        }
    }
    if (pal && w == 400 && h == 240) { to_screen_native(pix, pitch); return; }
    if (menu) { menu_to_screen(pix, pitch, wide, all); return; }
    uint16_t *top = (uint16_t *)gfxGetFramebuffer(GFX_TOP, GFX_LEFT, NULL, NULL);
    for (int x = 0; x < 320; x++) {
        int sx = x * w / 320;
        for (int y = 0; y < 240; y++) {
            const uint8_t *s = pix + (y * h / 240) * pitch;
            uint32_t c;
            if (pal) { c = spal[s[sx]]; c |= c >> 16; } else c = s[sx * 2] | s[sx * 2 + 1] << 8;
            top[(x + 40) * 240 + 239 - y] = (uint16_t)c;
        }
    }
    memset(top, 0, 40 * 240 * 2); memset(top + 360 * 240, 0, 40 * 240 * 2);
}

static void dump_screen(gfxScreen_t scr, const char *name) {
    gfx3dSide_t side = name[0] == 'r' ? GFX_RIGHT : GFX_LEFT;   // as a PPM, for automated checks
#ifdef POPTB_D3D
    { int net_shot(const char *, unsigned long, const void *, int); u16 l; const void *b_ = gfxGetFramebuffer(scr, side, NULL, &l); if (net_shot(name, (unsigned long)(now_ms() - g_start_ms), b_, l)) return; }
#endif
    char p[96]; snprintf(p, sizeof p, DIR3 "/%s_%06lu.ppm", name, (unsigned long)(now_ms() - g_start_ms));
    FILE *f = fopen(p, "wb");
    if (!f) return;
    u16 th; const uint16_t *b = (uint16_t *)gfxGetFramebuffer(scr, side, NULL, &th);   // th: long side
    static uint8_t *all; if (!all) all = malloc(2400 * 240); if (!all) { fclose(f); return; } uint8_t *row = all; setvbuf(f, NULL, _IONBF, 0);   // in one piece: the card is slow
    fprintf(f, "P6 %d 240 255\n", th);
    for (int y = 0; y < 240; y++) {
        for (int x = 0; x < th; x++) {
            uint32_t c = b[x * 240 + 239 - y];
            row[x * 3] = (c >> 11) << 3; row[x * 3 + 1] = ((c >> 5) & 63) << 2; row[x * 3 + 2] = (c & 31) << 3;
        }
        row += th * 3;
    }
    fwrite(all, 1, th * 3u * 240, f);
    fclose(f);
}
static uint32_t shot_every, last_shot;

void plat_movie(int begin) {   // the GPU draws the top screen for a while
    int want = begin == 2; if (wide != want) { wide = want; gfxSetWide(want); }       // 2: with 800 columns
    menu_shown = 0;
    for (int i = 0; i < 2; i++) { u16 tw, th; u8 *f = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, &tw, &th); memset(f, 0, tw * th * 2u); show_top(); gspWaitForVBlank(); }
}
void plat_movie_shot(void) {
    uint32_t now = now_ms(); if (!shot_every || now - last_shot < shot_every) return;
    last_shot = now; u16 tw, th; u8 *f = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, &tw, &th); GSPGPU_InvalidateDataCache(f, tw * th * 2u); dump_screen(GFX_TOP, "shot");
    if (gfxIs3D()) { f = gfxGetFramebuffer(GFX_TOP, GFX_RIGHT, &tw, &th); GSPGPU_InvalidateDataCache(f, tw * th * 2u); dump_screen(GFX_TOP, "rgt"); }
}

void tri_frame(void);
static void panel_frame(int w);
static uint32_t panel_us, panel_max;
void tri_report(uint32_t ms);

// 30 a second: the pictures of flames and spells, blinking and the colours of the water (animclock.py)
uint32_t g_anim_clock, g_anim_step;
// The original draws missions 24 times a second and counts its effects in pictures, so the clock goes 24 times a second too (30 was a quarter too fast). A picture in time is exactly one step
static void anim_tick(uint32_t now) { static uint32_t was; static int32_t acc; acc += (int32_t)(now - was) * 24; was = now; int32_t k = (acc + 500) / 1000; if (k < 0) k = 0; acc -= k * 1000; g_anim_step = k > 0; g_anim_clock += (uint32_t)k; }
// Where the main core's time goes: every stage of a picture and of a turn of the game notes when it begins (natives in drawlist.c)
static uint64_t stage_t[ST_N]; static uint32_t stage_n[ST_N], stage_max[ST_N];
// The black box: a line of 128 bytes for every picture of a mission, brought to the card by the log's thread as frames.bin (frames.py reads it)
typedef struct { uint32_t ms; uint16_t st[ST_N], gpu, list, turns, part[24], land_pts, land_tris, objects, objects_out, sprites, sprites_out, batches, verts, heap, state; uint8_t pad[128 - 4 - 2 * (ST_N + 37)]; } FrameRec;
_Static_assert(sizeof(FrameRec) == 128, "a line of the black box");
static uint32_t rec_t[ST_N]; void frames_put(const void *p, uint32_t n); void gpu_rec(uint32_t v[4]);
static uint16_t us16(uint32_t us) { us /= 8; return us > 65535 ? 65535 : (uint16_t)us; }      // up to half a second
static void frame_rec(void) {
    extern uint32_t turn_us[24], turn_count, land_count[4], object_seen, object_cut, sprite_seen, sprite_cut; static uint32_t was[6];
    static FrameRec f; memset(&f, 0, sizeof f); uint32_t now[6] = {land_count[0], land_count[2], object_seen, object_cut, sprite_seen, sprite_cut}, v[4]; uint16_t *o = &f.land_pts;
    f.ms = now_ms(); for (int i = 0; i < ST_N; i++) { f.st[i] = us16(rec_t[i] / 268); rec_t[i] = 0; }
    for (int i = 0; i < 6; i++) { o[i] = (uint16_t)(now[i] >= was[i] ? now[i] - was[i] : now[i]); was[i] = now[i]; }
    for (int i = 0; i < 24; i++) { f.part[i] = us16(turn_us[i]); turn_us[i] = 0; } f.turns = (uint16_t)turn_count; turn_count = 0;
    gpu_rec(v); f.gpu = us16(v[0]); f.list = us16(v[1]); f.batches = (uint16_t)v[2]; f.verts = (uint16_t)v[3]; f.heap = (uint16_t)(g_heap_now >> 10); f.state = G8(0x877598u);
    { extern uint32_t gil_lost[3], g_heads[2]; extern volatile uint32_t snd_busy; static uint32_t s0, h0; uint16_t x[7] = {us16(gil_lost[0]), us16(gil_lost[1]), (uint16_t)(gil_lost[2] >> 2), us16(snd_busy - s0), (uint16_t)(g_heads[1] - h0), 0, 0}; { extern int gl_shown, gl_on; x[5] = (uint16_t)gl_shown; x[6] = (uint16_t)gl_on; } s0 = snd_busy; h0 = g_heads[1]; gil_lost[0] = gil_lost[1] = gil_lost[2] = 0; memcpy(f.pad, x, sizeof x); }      // us the game lost to other threads, in the queue behind them, where the longest began; us of sound; reads from the card that held it up
    frames_put(&f, sizeof f);
}
volatile int stage_now;
int stage(int k) {
    static u64 last; static int cur; u64 t = svcGetSystemTick(); uint32_t d = (uint32_t)(t - last); stage_t[cur] += d; rec_t[cur] += d; if (d > stage_max[cur]) stage_max[cur] = d;
    last = t; int o = cur; if (k != cur) stage_n[k]++; cur = k; stage_now = k; return o;
}
static void stage_report(uint32_t frames) {
    static const char *const name[ST_N] = {"rest", "turn", "prepare", "land", "objects", "2D", "sort", "hand over", "wait", "show", "rows", "tris", "things"};
    extern uint32_t land_count[4], object_seen, object_cut, object_none, object_wrong, sprite_seen, sprite_cut, shade_hit, shade_miss, shade_bad;
    if (!frames) return; fprintf(stderr, "[stage] us in a picture:");
    for (int i = 0; i < ST_N; i++) { fprintf(stderr, " %s %lu (most %lu)", name[i], (unsigned long)(stage_t[i] / 268 / frames), (unsigned long)(stage_max[i] / 268)); }
    fprintf(stderr, "; objects %lu, %lu not in the picture (%lu wrong, %lu more without a face), sprites %lu, %lu not; light of objects known %lu, new %lu, wrong %lu; land: points %lu, tiles %lu, triangles %lu; turns %lu of %lu us\n", (unsigned long)(object_seen / frames), (unsigned long)(object_cut / frames), (unsigned long)object_wrong, (unsigned long)(object_none / frames), (unsigned long)(sprite_seen / frames), (unsigned long)(sprite_cut / frames), (unsigned long)(shade_hit / frames), (unsigned long)shade_miss, (unsigned long)shade_bad, (unsigned long)(land_count[0] / frames), (unsigned long)(land_count[1] / frames), (unsigned long)(land_count[2] / frames), (unsigned long)stage_n[ST_TURN], (unsigned long)(stage_n[ST_TURN] ? stage_t[ST_TURN] / 268 / stage_n[ST_TURN] : 0));
    extern uint32_t late_n, late_odd; fprintf(stderr, "[sort] by the second core %lu of %lu lists, odd %lu\n", (unsigned long)late_n, (unsigned long)frames, (unsigned long)late_odd); late_n = late_odd = 0; { extern uint32_t fresh_n, fresh_late; fprintf(stderr, "[land] new tiles put straight into the sheets %lu, too early %lu\n", (unsigned long)fresh_n, (unsigned long)fresh_late); fresh_n = fresh_late = 0; } { extern uint32_t map_saved, map_made; fprintf(stderr, "[map] made %lu, kept %lu\n", (unsigned long)map_made, (unsigned long)map_saved); map_saved = map_made = 0; }
    { extern uint32_t side_us, side_wait_us, side_late; extern uint32_t tiles_first, tiles_again, tiles_later, level_corners, level_times, paint_done; static uint32_t pd; fprintf(stderr, "[land] tiles painted first %lu, again %lu, later %lu; ground moved: %lu corners in %lu times, %lu coarse tiles\n", (unsigned long)tiles_first, (unsigned long)tiles_again, (unsigned long)tiles_later, (unsigned long)level_corners, (unsigned long)level_times, (unsigned long)(paint_done - pd)); pd = paint_done; tiles_first = tiles_again = tiles_later = level_corners = level_times = 0; fprintf(stderr, "[land] by the second core: %lu us a picture, waited for %lu us, %lu of %lu times\n", (unsigned long)(side_us / frames), (unsigned long)(side_wait_us / frames), (unsigned long)side_late, (unsigned long)frames); side_us = side_wait_us = side_late = 0; }
    memset(land_count, 0, sizeof land_count); shade_hit = shade_miss = object_seen = object_none = object_cut = sprite_seen = sprite_cut = 0; memset(stage_t, 0, sizeof stage_t); memset(stage_n, 0, sizeof stage_n); memset(stage_max, 0, sizeof stage_max);
}
// What the system lends us, with its limits: a console refuses when one of them is used up, an emulator does not
void sys_report(void) {
    static const ResourceLimitType k[] = {RESLIMIT_THREAD, RESLIMIT_EVENT, RESLIMIT_MUTEX, RESLIMIT_SEMAPHORE, RESLIMIT_TIMER, RESLIMIT_SHAREDMEMORY, RESLIMIT_ADDRESSARBITER}; static const char *const n[] = {"threads", "events", "mutexes", "semaphores", "timers", "shared memory", "arbiters"};
    Handle l, e = 0; s64 v = 0, m = 0, h = -1; svcGetProcessInfo(&h, CUR_PROCESS_HANDLE, 4); if (R_SUCCEEDED(svcCreateEvent(&e, RESET_ONESHOT))) svcCloseHandle(e);
    fprintf(stderr, "[sys] handles %ld, the next is number %lu;\n", (long)h, (unsigned long)(e & 0x7fff)); { void files_report(void); files_report(); } if (R_FAILED(svcGetResourceLimit(&l, CUR_PROCESS_HANDLE))) { fprintf(stderr, "\n"); return; }
    for (int i = 0; i < 7; i++) { ResourceLimitType t = k[i]; svcGetResourceLimitCurrentValues(&v, l, &t, 1); svcGetResourceLimitLimitValues(&m, l, &t, 1); fprintf(stderr, " %s %ld of %ld,", n[i], (long)v, (long)m); }
    svcCloseHandle(l); fprintf(stderr, "\n");
}
static void stats(uint32_t now) {
    if (now - stat_ms >= 5000) {
        static uint32_t turn0, turn_was; uint32_t turn = g_heap_now ? rd32(GA(0x88571cu)) : 0;
        { static u64 rt0; static uint32_t my0; u64 rt = osGetTime(); if (rt0 && now - my0 > 60000) { fprintf(stderr, "[clock] %lu ms by the console's clock, %lu by ours\n", (unsigned long)(rt - rt0), (unsigned long)(now - my0)); rt0 = 0; } if (!rt0) { rt0 = rt; my0 = now; } }
        fprintf(stderr, "[%lu s] %lu frames in %lu ms, %lu turns, sky %lu, triangles %lu, present %lu us (panel %lu, most %lu), guest heap %lu KB (peak %lu), app used %lu KB\n",
                (unsigned long)(now - g_start_ms) / 1000, (unsigned long)stat_frames, (unsigned long)(now - stat_ms), (unsigned long)(turn - turn0),
                (unsigned long)(part_us[0] / stat_frames), (unsigned long)(part_us[1] * 16 / stat_frames), (unsigned long)(conv_us / stat_frames), (unsigned long)(panel_us / stat_frames), (unsigned long)panel_max, (unsigned long)g_heap_now >> 10, (unsigned long)g_heap_peak >> 10,
                (unsigned long)(osGetMemRegionUsed(MEMREGION_APPLICATION) >> 10));
        stage_report(stat_frames);
        turn0 = turn;
        tri_report(now - stat_ms);
#ifdef POPTB_D3D
        void gpu_report(uint32_t frames); gpu_report(stat_frames);
#endif
        fflush(stderr);
        void gil_report(uint32_t); gil_report(stat_frames);
        sys_report();
        if (turn > turn_was) { void mem_settle(void); mem_settle(); } turn_was = turn;
        uint32_t heap_left(void); fprintf(stderr, "[mem] %lu KB of the heap left, linear %lu KB\n", (unsigned long)heap_left() >> 10, (unsigned long)linearSpaceFree() >> 10);
        { extern uint32_t g_io[5]; if (g_io[1] + g_io[3] > 20000) fprintf(stderr, "[file] %lu reads, %lu KB, %lu ms; %lu opened, %lu ms\n", (unsigned long)g_io[0], (unsigned long)g_io[2] >> 10, (unsigned long)g_io[1] / 1000, (unsigned long)g_io[4], (unsigned long)g_io[3] / 1000); memset(g_io, 0, sizeof g_io); }
        stat_ms = now; stat_frames = 0; conv_us = 0; panel_us = panel_max = 0; part_us[0] = part_us[1] = 0;
    }
}

void plat_present(const uint8_t *pix, int w, int h, int pitch, const uint32_t *pal) {
#ifdef PROF
    uint32_t part = prof_cur; prof_cur = GA(0) + 2;
#endif
    uint64_t t0 = mach_absolute_time();
    tex_w = w; tex_h = h;
    if (pal && memcmp(pal, last_pal, sizeof last_pal)) {
        memcpy(last_pal, pal, sizeof last_pal); pal_new = 1;
        for (int i = 0; i < 256; i++) {
            uint32_t c = pal[i], v = ((c >> 19 & 31) << 11) | ((c >> 10 & 63) << 5) | (c >> 3 & 31);
            spal[i] = (v | v << 16) & SPREAD;
        }
    }
    uint32_t now = now_ms(); int shot = shot_every && now - last_shot >= shot_every;
    to_screen(pix, w, h, pitch, pal != NULL, shot); pal_new = 0;
    if (shot) { last_shot = now; dump_screen(GFX_TOP, "shot"); if (gfxIs3D()) dump_screen(GFX_TOP, "rgt"); dump_screen(GFX_BOTTOM, "bot"); }
    if (show_fps && w == 400) { draw_fps((uint16_t *)gfxGetFramebuffer(GFX_TOP, GFX_LEFT, NULL, NULL)); if (gfxIs3D()) draw_fps((uint16_t *)gfxGetFramebuffer(GFX_TOP, GFX_RIGHT, NULL, NULL)); }
    if (!skip_top) show_top();
    last_flat = 1;
    panel_frame(w);
    g_frame_sp = (uint32_t)__builtin_frame_address(0); nframes++; g_frames = nframes; stat_frames++; tri_frame();
    conv_us += (uint32_t)((mach_absolute_time() - t0) / 1000);
    anim_tick(now); stats(now);
#ifdef PROF
    prof_cur = part;
#endif
}
#ifdef POPTB_D3D
#include "gpu3ds.h"
// A frame of the 3D card: the GPU draws the top screen, pix is what the CPU put over the scene
// no more pictures than the screen can show: the time goes to the game's other threads, or nowhere
// Missions: 24, the original's own limit. An ordinary 3DS needs about 30 ms for a picture, so 42 are kept evenly, where "as many as possible" jumped between 15 and 35. limit60.txt: 60 again
int g_behind;              // the last picture came too late: what can wait does (the bottom screen, up to two pictures)
volatile int g_idle;       // the game sleeps until its next picture: the best time for the sound (feeder in sound3ds.c)
static void pace(int mission) {
    static int fast = -1; if (fast < 0) fast = access(DIR3 "/nolimit.txt", F_OK) == 0;
    static int sixty = -1; if (sixty < 0) sixty = access(DIR3 "/limit60.txt", F_OK) == 0;
#ifdef BENCH
    extern int g_bench_fps; const int per = g_bench_fps ? g_bench_fps : 24;
#else
    const int per = 24;
#endif
    static uint64_t next; const uint64_t each = mission && !sixty ? 268111856ull / per : g_set[SET_SAVER] && !sixty ? 268111856ull / 30 : 4481136; uint64_t t = svcGetSystemTick(); if (fast) return;
    g_behind = mission && !sixty && t > next + each / 8;
    if (t >= next) { if (mission && !sixty) { next += each; if (t > next && t - next > each) next = t - each; } else next = t - next > each / 8 ? t + each : next + each; return; }      // late: made up for by the next picture, up to a whole one (every other picture has a turn of the game to do and takes 15 ms more)
    { extern int g_pacing; g_pacing = 1; } g_idle = 1; { extern LightEvent snd_go; extern int snd_goes; if (snd_goes) LightEvent_Signal(&snd_go); } gil_unlock(); svcSleepThread((s64)((next - t) * 1000000000ull / 268111856ull)); g_idle = 0; gil_lock(); { extern int g_pacing; g_pacing = 0; } next += each;
}
void plat_menu_pace(void) { if (last_flat) pace(0); }      // pages without the 3D card; the others are kept even in present_gpu
static void present_gpu(uint16_t *pix, int w, int h, int pitch); static int shown_now;      // the cursor's pictures are left out, they are none
void plat_present_gpu(uint16_t *pix, int w, int h, int pitch) { int o = stage(ST_SHOW); shown_now = 0; present_gpu(pix, w, h, pitch); stage(o); if (w == 400 && shown_now) frame_rec(); }
static void present_gpu(uint16_t *pix, int w, int h, int pitch) {
    { int slow_on(void); void slow(uint32_t us); extern unsigned slow_pc; if (slow_on() && w == 400) slow(1600000 / slow_pc); }
#ifdef PROF
    uint32_t part = prof_cur; prof_cur = GA(0) + 2;
#endif
    uint64_t t0 = mach_absolute_time(); tex_w = w; tex_h = h;
    extern int g_film, g_film_hits; if (g_film) { g_film_hits++; return; }                         // the cursor moved during a film
    int gpu_wide(int w), gw = gpu_wide(w); if (wide != gw || menu_shown) { void gpu_sync(void); gpu_sync(); plat_movie(gw ? 2 : 1); }
    if (show_fps && w == 400) {      // the counter is drawn for columns from the bottom up; here it is copied to rows
        static uint16_t *b; if (!b) b = calloc(400 * 240, 2);
        draw_fps(b); for (int x = 330; x < 398; x++) for (int y = 2; y < 16; y++) { uint32_t c = b[x * 240 + 239 - y]; pix[y * pitch / 2 + x] = (uint16_t)(c & ~1u); }
    }
    if (!gpu_overlay(pix, w, h)) return;                          // the cursor's thread, in the middle of a scene
    shown_now = 1; last_flat = 0; pace(w == 400);
    extern int g_spy; g_spy = shot_every != 0;
    uint32_t now = now_ms(); if (shot_every && now - last_shot >= shot_every) { void gpu_sync(void); gpu_sync(); plat_movie_shot(); void gpu_spy_out(void), log_sync(void); log_sync(); gpu_spy_out(); fprintf(stderr, "[shot] %lu\n", (unsigned long)now); dump_screen(GFX_BOTTOM, "bot"); }
    panel_frame(w);
    g_frame_sp = (uint32_t)__builtin_frame_address(0); nframes++; g_frames = nframes; stat_frames++; conv_us += (uint32_t)((mach_absolute_time() - t0) / 1000);
    anim_tick(now); stats(now);
#ifdef PROF
    prof_cur = part;
#endif
}
#endif
void plat_present_hybrid(const uint16_t *pix, int w, int h, int pitch, const uint8_t *mask) {
    (void)mask; plat_present((const uint8_t *)pix, w, h, pitch, NULL);
}

// ---------------- input ----------------
static uint32_t lparam(void) { return (uint32_t)(g_mouse_x & 0xffff) | (uint32_t)g_mouse_y << 16; }
static uint32_t mk(void) { return (di_mouse_btn[0] ? 1 : 0) | (di_mouse_btn[1] ? 2 : 0); }
static void sync_cursor(void) { extern bool g_image_ready; if (g_image_ready && !di_mouse_count()) { g_mouse_x = (int)rd32(GA(0x973eb4)); g_mouse_y = (int)rd32(GA(0x973eb8)); } }
static void vmove(int x, int y) {
    if (x < 0) x = 0; if (y < 0) y = 0;
    if (x >= tex_w) x = tex_w - 1; if (y >= tex_h) y = tex_h - 1;
    // The game only takes relative motion and also moves the cursor itself (to the centre on a mode change),
    // so the distance is measured from where its cursor is: mouse object 0x973e94, position at +0x20.
    sync_cursor();
    int dx = x - g_mouse_x, dy = y - g_mouse_y;
    if (!dx && !dy) return;
    g_mouse_x = x; g_mouse_y = y;
    if (dx) { di_mouse_dx += dx; di_push_mouse(0, (uint32_t)dx); }
    if (dy) { di_mouse_dy += dy; di_push_mouse(4, (uint32_t)dy); }
    msgq_post(g_hwnd, 0x200, mk(), lparam());
}
static void button(int b, int down) {
    static const uint32_t m[2][2] = {{0x202, 0x201}, {0x205, 0x204}};
    if (!!di_mouse_btn[b] == !!down) return;
    di_mouse_btn[b] = down ? 0x80 : 0;
    di_push_mouse(12 + b, down ? 0x80 : 0);
    msgq_post(g_hwnd, m[b][!!down], mk(), lparam());
}
static void key(uint32_t dik, uint32_t vk, int down) {
    di_push_key(dik, down);
    uint32_t lp = 1 | (dik & 0x7f) << 16 | (dik & 0x80 ? 1u << 24 : 0) | (down ? 0 : 0xC0000000u);
    msgq_post(g_hwnd, down ? 0x100 : 0x101, vk, lp);
    if (down && (vk == 0x0D || vk == 0x1B)) msgq_post(g_hwnd, 0x102, vk, lp);
}
// ---------------- bottom screen and buttons ----------------
// Read by a thread of its own at 125 Hz, because the game asks for input only a few times per second. The events
// wait in a queue for plat_pump, which runs in the game's thread. The picture itself is in panel3ds.c.
enum { EV_KEY, EV_MOUSE };
static struct { uint8_t type, a, b, down; } evq[64];
static volatile int evh, evt;
static struct { int16_t h, x, y; uint8_t down, held; } uiq[16];   // taps, for the game's thread after its next frame
static volatile int uih, uit;
static LightLock in_lk;
static volatile int in_mission, panel_ok, stick_on; static volatile int slid;
static float acc_x, acc_y;          // cursor movement in game pixels, not yet given to the game
static volatile int fake_on, fake_x, fake_y, fake_x1, fake_y1; static uint32_t fake_t0, fake_ms;   // script: a stylus
static volatile u32 fake_keys; static volatile int fake_sx, fake_sy; static volatile uint32_t fake_kt;   // script: buttons and stick

static void ev(int type, int a, int b, int down) {
    LightLock_Lock(&in_lk);
    int n = (evt + 1) % 64;
    if (n != evh) { evq[evt].type = (uint8_t)type; evq[evt].a = (uint8_t)a; evq[evt].b = (uint8_t)b; evq[evt].down = (uint8_t)down; evt = n; }
    LightLock_Unlock(&in_lk);
}
static void ui(int h, int x, int y, int down, int held) {
    int n = (uit + 1) % 16;
    if (n == uih) return;
    uiq[uit].h = (int16_t)h; uiq[uit].x = (int16_t)x; uiq[uit].y = (int16_t)y; uiq[uit].down = (uint8_t)down; uiq[uit].held = (uint8_t)held;
    __dmb(); uit = n;
}
// what panel3ds.c needs
uint32_t guest(uint32_t fn, int n, ...) {
    uint32_t a[4] = {0}; va_list v; va_start(v, n); for (int i = 0; i < n && i < 4; i++) a[i] = va_arg(v, uint32_t); va_end(v);
    return guest_call(cpu_current(), GA(fn), n, a[0], a[1], a[2], a[3]);
}
uint32_t guest_alloc(uint32_t n) { return gmalloc(n); }
void guest_set(uint32_t a, uint32_t v) { wr32(a, v); }
void panel_key(int dik, int vk) { ev(EV_KEY, dik, vk, 1); ev(EV_KEY, dik, vk, 0); }
uint32_t panel_ms(void) { return now_ms(); }
void language_set(CPU *R, uint32_t n); int polish(void);     // names3ds.c
void panel_language(uint32_t n) { language_set(cpu_current(), n); }

static void panel_init(void) { LightLock_Init(&in_lk); }
static void panel_out(int x0, int x1, int y0, int y1) {
    uint16_t *f = (uint16_t *)gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, NULL, NULL); const uint16_t *s = panel_pixels();
    for (int x = x0; x < x1; x++) memcpy(f + x * 240 + 240 - y1, s + x * 240 + 240 - y1, (size_t)(y1 - y0) * 2);
    GSPGPU_FlushDataCache(f + x0 * 240, (u32)(x1 - x0) * 480);
}
static void panel_show_note(void) { if (panel_ok) { panel_note("Goodbye", "SENDING THE REPORT TO THE PC, A FEW SECONDS"); panel_out(0, 320, 0, 240); } }
// keys that are held for the orders: 1 Shift, 2 Ctrl, 4 Alt
static volatile int mods;
static int with; static uint32_t with_t; static volatile int turning;      // keys held for an order; L or R meanwhile
void panel_mods(int m) {
    static const uint8_t k[3][2] = {{0x2A, 0x10}, {0x1D, 0x11}, {0x38, 0x12}}; int was = mods; mods = m;
    for (int i = 0; i < 3; i++) if ((was ^ m) >> i & 1) ev(EV_KEY, k[i][0], k[i][1], m >> i & 1);
}
// 45aef0(rect, icon) and 45b0e0(rect, building): where on the old panel, at the left, the icon is that a won spell or building flies to.
// Only those effects ask. They fly down now, to the bottom screen.
void panel_spot(CPU *R, void (*orig)(CPU *)) {
    int w = (int16_t)rd16(GA(0x849c6cfu - 0x7c00000u)), h = (int16_t)rd16(GA(0x849c6d1u - 0x7c00000u)); uint32_t r = rd32(R->esp + 4); (void)orig;
    wr32(r, (uint32_t)(w * 5 / 8 - 8)); wr32(r + 4, (uint32_t)(h - 12)); wr32(r + 8, (uint32_t)(w * 5 / 8 + 8)); wr32(r + 12, (uint32_t)(h - 4));
    R->eax = r; R->esp += 4;
}
static void panel_frame(int w) {             // in the game's thread, after its frame
    static int tried;
    if (!tried) { tried = 1; char p[1100]; snprintf(p, sizeof p, "%s/data", g_root); panel_ok = panel_load(p); if (!panel_ok) fprintf(stderr, "no graphics for the bottom screen in %s\n", p); }
    { static int kept = -1; if (kept < 0) kept = show_fps = access(FPS_FILE, F_OK) == 0; else if (kept != show_fps) { kept = show_fps; if (kept) { FILE *f = fopen(FPS_FILE, "w"); if (f) fclose(f); } else remove(FPS_FILE); } }
    { static uint32_t t0; uint32_t t = now_ms(), d = t - t0; t0 = t; if (turning && d < 200) panel_turn(turning * (int)(d * 3 / 4)); }
    if (!panel_ok) return;
    in_mission = w == 400 && G8(0x877598u) == 2;
    { void names_3ds(void); names_3ds(); }
    // The game's own option "no panel": bit 4 of 884bf9, then 422090(zoom, 1) widens the view, as 4de320 does.
    static int wide = -1; if (wide < 0) wide = access(DIR3 "/leftpanel.txt", F_OK) != 0;
    if (wide && in_mission && !(G8(0x884bf9u) & 4)) { G8(0x884bf9u) |= 4; guest(0x422090u, 2, (uint32_t)G16(0x884c5bu), 1u); }
    uint64_t t0 = mach_absolute_time();
    while (uih != uit) { __typeof__(uiq[0]) q = uiq[uih]; uih = (uih + 1) % 16; panel_action(q.h, q.x, q.y, q.down, q.held); }      // taken out first: what it does may draw a frame
    int r[4];
    static int put_off; if (in_mission && g_behind && put_off < 2) put_off++; else { put_off = 0; if (panel_update(in_mission, now_ms(), r)) panel_out(r[0], r[2], r[1], r[3]); }
    { void auto_tick(CPU *R, int mission); auto_tick(cpu_current(), in_mission); }
#ifdef BENCH
    { void bench_tick(int); bench_tick(in_mission); }
#endif
#ifdef MKB
    if (in_mission) { void bench_heal(void); bench_heal(); }
#endif
    uint32_t us = (uint32_t)((mach_absolute_time() - t0) / 1000); panel_us += us; if (us > panel_max) panel_max = us;
}

static const struct { u32 k; uint8_t type, a, b; } keys[] = {
    {KEY_START, EV_KEY, 0x01, 0x1B},                                            // menu
    {KEY_A, EV_MOUSE, 0, 0}, {KEY_B, EV_MOUSE, 1, 0},
    {KEY_X, EV_KEY, 0x34, 0xBE},                                                // go to the shaman; in the flyby: skip it
    {KEY_L, EV_KEY, 0xCB, 0x25}, {KEY_R, EV_KEY, 0xCD, 0x27},                   // rotate
    {KEY_DUP, EV_KEY, 0xC8, 0x26}, {KEY_DDOWN, EV_KEY, 0xD0, 0x28},             // scroll; sideways with Ctrl
    {KEY_DLEFT | KEY_DRIGHT, EV_KEY, 0x1D, 0x11},
    {KEY_DLEFT, EV_KEY, 0xCB, 0x25}, {KEY_DRIGHT, EV_KEY, 0xCD, 0x27},
}, sel_keys[] = {                                                                   // with SELECT held
    {KEY_DUP, EV_KEY, 0x0D, 0xBB}, {KEY_DDOWN, EV_KEY, 0x0C, 0xBD},             // zoom
};

#ifdef POPTB_D3D
void nav_state(int *s) { s[0] = (evt - evh) & 63; s[1] = named; s[2] = naming_len; s[3] = uit - uih; }
static int nav_on(void); static volatile int nav_dir, nav_keys, help_cmd, help_base;      // help_base: opened with B on something, so B on that page closes it
#endif
// A click with what the order needs (Shift, Ctrl, Alt): only as long as the button is down
static void left_button(int a) {
    int m = a && in_mission ? panel_order_mods() : 0;
    if (a && with && with != m) { with = 0; panel_mods(0); }
    if (a && m && !mods) { with = m; panel_mods(m); svcSleepThread(120000000); }      // the game has to see the keys before the click, else the first point of a patrol is a plain walk
    ev(EV_MOUSE, 0, 0, a); if (!a) { if (in_mission) panel_clicked(); with_t = now_ms(); }
}
static void input_thread(void *arg) {
    (void)arg;
    int on = -1, kind = 0, px = 0, py = 0, moved = 0, drag = 0, was = 0, sent = 0; uint32_t t_down = 0, t_tap = 0;
    u32 prev = 0, sprev = 0, shut = 0; int slide = 0, x0 = 0, y0 = 0;
    for (;;) {
        svcSleepThread(8000000);
        PARK();
        uint32_t now = now_ms();
        hidScanInput();
        u32 held = hidKeysHeld() & 0xFFFFFF; circlePosition cp; hidCircleRead(&cp);
        if (fake_kt) { if ((int32_t)(fake_kt - now) > 0) { held |= fake_keys; cp.dx = (s16)fake_sx; cp.dy = (s16)fake_sy; } else fake_kt = 0; }
        { int light_input(int touched, int other, int may), panel_needed(void);      // Y changes the page on that screen; with a page or a question there it stays on
            if (light_input((held & KEY_TOUCH) || fake_on, (held & KEY_Y) != 0, in_mission && !panel_needed())) { held &= ~(u32)KEY_TOUCH; fake_on = 0; } }
        if (panel_sheet(0)) { static u32 b0; u32 b = held & ~(u32)KEY_TOUCH; if (b & ~b0 & 0xfff) { panel_sheet(1); shut = 0xfff; } b0 = b; }      // the page about the buttons: any of them closes it
        if (shut) { shut &= held; held &= ~shut; }
        // SELECT is a modifier: with Y it shows or hides the frame counter; alone it opens the world view when released
        static int sel, chord, sel_shift; u32 with_sel = 0;
        if (held & KEY_SELECT) {
            if (!sel) { sel = 1; chord = 0; }
            if (held & KEY_Y) { if (chord != 2) { chord = 2; show_fps = !show_fps; } }
            else if (chord == 2) chord = 1;
            with_sel = held & (KEY_DUP | KEY_DDOWN); if (with_sel) chord = 1;
            if (in_mission && held & (KEY_A | KEY_B) && !(prev & (KEY_A | KEY_B))) { chord = 1; if (!mods) { panel_mods(1); sel_shift = 1; } }      // SELECT and A or B: a click with Shift
            held &= ~(u32)(KEY_SELECT | KEY_Y | KEY_DUP | KEY_DDOWN);
        } else if (sel) { sel = 0; if (!chord) panel_key(0x1C, 0x0D); }
#ifdef POPTB_D3D
        {   // in a menu the D-pad goes from entry to entry; held it repeats
            static u32 pad; static uint32_t t_pad, took; u32 d = held & (KEY_DUP | KEY_DDOWN | KEY_DLEFT | KEY_DRIGHT);
            if (cp.dx * cp.dx + cp.dy * cp.dy > 18 * 18 || held & KEY_TOUCH) nav_keys = 0;
            if ((nav_on() || panel_help()) && (d || took)) {
                if (d && (d != pad || (int32_t)(now - t_pad) > 0)) { t_pad = now + (d != pad ? 400 : 130); took = 1; nav_keys = 1; nav_dir = d & KEY_DUP ? 1 : d & KEY_DDOWN ? 2 : d & KEY_DLEFT ? 3 : 4; }
            }
            pad = d; if (!d) took = 0;
            if (took) held &= ~(u32)(KEY_DUP | KEY_DDOWN | KEY_DLEFT | KEY_DRIGHT);
        }
#endif
        // the map is won or lost, "press the space bar": A, or a tap on the strip (below). One may also look around
        static u32 over; int space = in_mission && panel_space();
        if (space && held & ~prev & ~over & KEY_A) panel_go_on();
        { static int was_sp = -1; if (space != was_sp) { was_sp = space; fprintf(stderr, "[keys] end of the map: %d, flags %08lx %02x %02x\n", space, (unsigned long)G32(0x884bf9u), G8(0x884c01u), G8(0x884bfeu)); } }
        int box = in_mission && !space ? panel_box(g_mouse_x, g_mouse_y) : 0;       // a page of text with OK: A anywhere, unless the cursor is on one of its buttons
        if (box == 1 && held & ~prev & ~over & KEY_A) { ui(panel_box_part(), 0, 0, 0, 0); over |= KEY_A; }
        if (space) over |= held & ~prev & KEY_A; over &= held; held &= ~over;       // what ended the map does nothing else until it is let go
        for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++) {
            int a = (held & keys[i].k) != 0, b = (prev & keys[i].k) != 0;
            static uint8_t back;                                                // in the menus B is "back"
            if (a == b) continue;
#ifdef POPTB_D3D
            int menu = !in_mission || nav_on();
#else
            int menu = !in_mission;
#endif
#ifdef POPTB_D3D
            if (a && panel_help() && keys[i].k & (KEY_B | KEY_START)) { help_cmd = keys[i].k == KEY_B ? -1 : -2; continue; }
#endif
            if (keys[i].k == KEY_B && (a ? menu : back)) { back = (uint8_t)a; ev(EV_KEY, 0x01, 0x1B, a); continue; }
#ifdef POPTB_D3D
            if (keys[i].k == KEY_B && a && in_mission && !sel_shift && !panel_flyby() && panel_about()) { help_base = 1; panel_key(0x3B, 0x70); continue; }      // F1 opens the page of what the cursor is on
#endif
            if (keys[i].k == KEY_X && in_mission && panel_flyby()) { if (a) ui(panel_skip_part(), 0, 0, 0, 0); continue; }
            if (keys[i].k == KEY_X && in_mission && a && panel_plan()) { panel_key(0x39, 0x20); continue; }      // turn the plan of a building
            if (with && a && keys[i].k & (KEY_L | KEY_R)) continue;      // with Ctrl the game would move the map: panel_turn does it
            if (keys[i].a == 0x1D && keys[i].type == EV_KEY && mods & 2) continue;                      // Ctrl is held for an order
            static int off_b; if (keys[i].k == KEY_B && in_mission && !sel_shift) { if (a && panel_order_off()) { off_b = 1; continue; } if (!a && off_b) { off_b = 0; continue; } }      // B ends the order and lets go of nobody
            if (keys[i].type == EV_MOUSE && !keys[i].a && !sel_shift) left_button(a); else ev(keys[i].type, keys[i].a, keys[i].b, a);
        }
        if (sel_shift && !(held & (KEY_A | KEY_B))) { sel_shift = 0; panel_mods(0); }
        for (size_t i = 0; i < sizeof sel_keys / sizeof sel_keys[0]; i++) {
            int a = (with_sel & sel_keys[i].k) != 0, b = (sprev & sel_keys[i].k) != 0;
            if (a != b) ev(sel_keys[i].type, sel_keys[i].a, sel_keys[i].b, a);
        }
        if (with && !(held & KEY_A) && !panel_order_goes_on() && now_ms() - with_t > 700) { with = 0; panel_mods(0); }      // a moment after the last click, the game still looks at them
        turning = with && in_mission ? !!(held & KEY_L) - !!(held & KEY_R) : 0;
        if (held & ~prev & KEY_Y) panel_tab_next();
        prev = held; sprev = with_sel;
        // the stick moves the cursor: slowly when tilted a little, a whole screen in about a second when tilted fully
        float sx = cp.dx, sy = cp.dy, m = sqrtf(sx * sx + sy * sy);
        stick_on = m > 18;
        if (stick_on) {
            float v = (m - 18) / 130; if (v > 1) v = 1;
            v = (0.12f * v + 0.88f * v * v) * (float)tex_w * 0.0088f / m;
            LightLock_Lock(&in_lk); acc_x += sx * v; acc_y -= sy * v; LightLock_Unlock(&in_lk);
        }
        int touch = (held & KEY_TOUCH) != 0, x = px, y = py;
        if (touch) { touchPosition p; hidTouchRead(&p); x = p.px; y = p.py; }
        else if (fake_on) {
            uint32_t t = now - fake_t0;
            if (t > fake_ms) fake_on = 0;
            else { touch = 1; x = fake_x + (fake_x1 - fake_x) * (int)t / (int)fake_ms; y = fake_y + (fake_y1 - fake_y) * (int)t / (int)fake_ms; }
        }
        slid = touch && slide == 2 && was;         // held at the edge the cursor goes on scrolling the map
        if (touch && !was) {
            moved = 0; sent = 0; t_down = now; px = x0 = x; py = y0 = y; slide = panel_slides(x, y); on = panel_hit(x, y); if (space && on == panel_click_part()) { panel_go_on(); on = -1; } kind = on < 0 ? PK_TAP : panel_kind(on);
            if (on < 0) ;
            else if (kind == PK_PAD) { if (t_tap && now - t_tap < 300) { drag = 1; left_button(1); } }   // tap, then touch again: the button is held
            else { panel_press(on); if (kind == PK_TAP) ui(on, x, y, 1, 0); else if (kind == PK_RIGHT) ev(EV_MOUSE, 1, 0, 1); else left_button(1); }
        } else if (touch && kind == PK_TAP && on >= 0 && panel_map(on)) {      // the map is pulled along
            if (abs(x - x0) + abs(y - y0) > 5) moved = 9;
            if (moved && now - t_tap > 60 && (x != px || y != py)) { t_tap = now; px = x; py = y; sent = 1; ui(on, x - x0, y - y0, 0, 1); }
        } else if (touch && slide && !sent && (abs(x - x0) + abs(y - y0) > 11 || slide == 2)) {   // over the cards: a trackpad
            if (slide == 1) { slide = 2; if (kind == PK_TAP) { panel_press(-1); on = -1; } px = x; py = y; }
            int dx = x - px, dy = y - py; float k = (float)tex_w / 320 * (abs(dx) + abs(dy) > 5 ? 1.8f : 1.1f);
            LightLock_Lock(&in_lk); acc_x += (float)dx * k; acc_y += (float)dy * k; LightLock_Unlock(&in_lk);
            px = x; py = y;
        } else if (touch && on >= 0 && kind == PK_PAD) {
            int dx = x - px, dy = y - py;
            moved += abs(dx) + abs(dy);
            if (moved > 4) {   // below that it may still be a tap
                float k = (float)tex_w / 320 * (abs(dx) + abs(dy) > 5 ? 1.6f : 1.0f);
                LightLock_Lock(&in_lk); acc_x += (float)dx * k; acc_y += (float)dy * k; LightLock_Unlock(&in_lk);
                px = x; py = y;
            }
        } else if (touch && on >= 0 && kind == PK_TAP) {
            if (panel_hit(x, y) != on) { panel_press(-1); on = -1; }            // slid off: nothing happens
            else if (!sent && panel_holds(on) && now - t_down > 400) { sent = 1; panel_press(-1); ui(on, x, y, 0, 1); }
        } else if (!touch && was && on >= 0) {
            if (kind == PK_TAP) { panel_press(-1); if (!sent) ui(on, x, y, 0, 0); }
            else if (kind != PK_PAD) { panel_press(-1); if (kind == PK_RIGHT) ev(EV_MOUSE, 1, 0, 0); else left_button(0); }
            else if (drag) { drag = 0; t_tap = 0; left_button(0); }
            else if (moved <= 4 && now - t_down < 300) { left_button(1); left_button(0); t_tap = now; }
            else t_tap = 0;
        }
        was = touch;
    }
}

// test script, /3ds/populous/script.txt: "ms key DIK VK" | "ms click X Y" | "ms rclick X Y" | "ms shots EVERY" | "ms quit"
// | "ms touch X Y" (stylus tap on the bottom screen) | "ms drag X Y" (stylus from the last tap to X Y)
// | "ms hold KEYS MS" (buttons, libctru bits) | "ms stick X Y" (for 400 ms)
static struct { uint32_t t; int kind, a, b; } script[128];
static int nscript = -1, iscript;
static void script_load(void) {
    nscript = 0;
    extern int g_argc; extern char **g_argv;
    FILE *f = fopen(DIR3 "/script.txt", "r");
    char line[128], k[16];
    for (int n = 1; nscript < 120; n++) {                    // from the card, or the arguments of run3ds.sh: ms:what:a:b
        if (g_argc > 1) { if (n >= g_argc) break; snprintf(line, sizeof line, "%s", g_argv[n]); for (char *c = line; *c; c++) if (*c == ':') *c = ' '; }
        else if (!f || !fgets(line, sizeof line, f)) break;
        unsigned long t; int a = 0, b = 0;
        if (sscanf(line, "%lu %15s %i %i", &t, k, &a, &b) < 2) continue;
        int kind = !strcmp(k, "key") ? 1 : !strcmp(k, "click") ? 2 : !strcmp(k, "rclick") ? 3 : !strcmp(k, "shots") ? 4 : !strcmp(k, "mission") ? 6 : !strcmp(k, "touch") ? 7 : !strcmp(k, "drag") ? 8 : !strcmp(k, "memdump") ? 9 : !strcmp(k, "hold") ? 10 : !strcmp(k, "stick") ? 11 : !strcmp(k, "or") ? 12 : !strcmp(k, "at") ? 13 : !strcmp(k, "kill") ? 14 : !strcmp(k, "press") ? 15 : !strcmp(k, "set") ? 16 : 5;
        script[nscript].t = t; script[nscript].kind = kind; script[nscript].a = a; script[nscript++].b = b;
    }
    if (f) fclose(f);
}
#ifdef BENCH
static uint32_t script_now;
void script_run(const char *s) {          // lines as above, their times from now on
    nscript = iscript = 0; char k[16]; unsigned long t; int n;
    static int shots = -1; if (shots < 0) shots = !access(DIR3 "/benchshots.txt", F_OK); if (shots) shot_every = 4000;      // asked once: the card takes 40 ms, and that was one lost picture for every move of the view (2026-12-29)
    while (*s && nscript < 120) { int a = 0, b = 0; if (sscanf(s, "%lu %15s %i %i%n", &t, k, &a, &b, &n) < 4) break; s += n; while (*s == '\n') s++;
        script[nscript].t = script_now + t; script[nscript].kind = !strcmp(k, "key") ? 1 : !strcmp(k, "click") ? 2 : !strcmp(k, "touch") ? 7 : 10; script[nscript].a = a; script[nscript++].b = b; }
}
#endif

// The game applies movement only at the end of an input batch, so a press follows the move by PRESS_MS
// and is held for at least HOLD_MS.
// The game looks at the mouse and the keys once per frame, so each step has to last two of its frames, or the given
// time while it draws none (loading).
#define PRESS_MS 250
#define HOLD_MS 400
#define KEY_MS 300
static uint32_t move_t, btn_t, move_f, btn_f;
static int seen(uint32_t t, uint32_t since, uint32_t frame, uint32_t most) { return t - since >= most || (nframes - frame >= 2 && t - since >= 30); }
// Gives the queued events to the game in order; a mouse event that has to wait holds up the ones behind it.
static int in_movie, movie_hit;
#ifdef POPTB_D3D
static int nav_style(int st) { return st != 3 && st != 8; }     // those are plain text and headings
// ---- the menus with buttons ----
// Every text of a menu page is in one list when it is drawn: x, y (16 bits), style, colour, highlighted (8 bits), text (16 bits a letter,
// 0 at the end). The D-pad moves the cursor from one entry to the next, A clicks as always.
typedef struct { int16_t x, y, w, h; uint8_t style; } NavItem;
static NavItem nav[48]; static volatile int nav_n; static uint32_t nav_hash, nav_seen; static int nav_log = -1;
#define DW(a, v) wr32(GA((a) - 0x7c00000u), v)
#define DV(a) rd32(GA((a) - 0x7c00000u))              // address in the rebased D3DPopTB.exe

// The page of saved games is on the bottom screen (panel3ds.c): this one keeps what is on it and where, and clicks there for the stylus.
static MenuSaves sv_page; static int sv_seen, sv_hot[10][2], sv_want = -1, sv_goal = -1, sv_tries; static void vmove(int x, int y);
int menu_saves(MenuSaves *v) {
    if (!sv_seen || nframes - (uint32_t)sv_seen > 3) return 0;
    *v = sv_page; v->over = -1; int x = g_mouse_x, y = g_mouse_y;
    for (int i = 0; i < 10; i++) if (sv_hot[i][0] && y >= sv_hot[i][1] - 9 && y <= sv_hot[i][1] + 9 && (i < 8 ? x < tex_w / 2 : abs(x - sv_hot[i][0]) < 60)) v->over = i;
    return 1;
}
static int sv_ok, sv_ok_sel, sv_ok_clicked; static uint32_t sv_ok_t;      // loading: which try, of which row, since when the cursor is there
static void sv_click(int i) { if (!sv_hot[i][0]) return; vmove(sv_hot[i][0], sv_hot[i][1]); move_t = now_ms(); move_f = nframes; ev(EV_MOUSE, 0, 0, 1); ev(EV_MOUSE, 0, 0, 0); }
void menu_saves_press(int i) {
    fprintf(stderr, "[saves] press %d, saving %d chosen %d can %d\n", i, sv_page.saving, sv_page.sel, sv_page.can);
    if (i == 9) { ev(EV_KEY, 0x01, 0x1B, 1); ev(EV_KEY, 0x01, 0x1B, 0); return; }
    if (i == 7 && sv_page.saving && g_set[SET_AUTO]) return;      // the place of the automatic one
    if (i == 8) { if (sv_page.can) { if (sv_page.saving) sv_click(8); else { sv_ok = 1; sv_ok_sel = sv_page.sel; sv_ok_t = 0; } } return; }
    sv_ok = 0;
    if (sv_page.saving && sv_page.sel == i) return;
    sv_want = sv_goal = i; sv_tries = 0; if (sv_page.saving && sv_page.sel >= 0) sv_click(9);       // another place: first out of this one (9 is Cancel here)
}
const char *own_text(const char *en);      // names3ds.c
static uint32_t t_click;
static int sv_look(uint32_t p, uint32_t e, int mission_) {      // is it that page?
    static const int gx[2] = {86, -34}, gy[2] = {165, 85}; int m = mission_ != 0, rows = 0, big = 0, head = 0, at[4][2], okw = 0; uint32_t row[9] = {0};
    MenuSaves g; memset(&g, 0, sizeof g); g.sel = -1;
    for (uint32_t q = p; q + 8 < e; ) {
        int x = (int16_t)rd16(q), y = (int16_t)rd16(q + 2), st = rd8(q + 4), c = rd16(q + 7); uint32_t t = q + 7; for (q = t; rd16(q); q += 2) ; q += 2;
        if (st == 8) head = c; int i = (y - gy[m]) / 20;
        if ((st == 1 || st == 2) && x == gx[m] && y >= gy[m] && (y - gy[m]) % 20 == 0 && i < 9) { row[i] = t; rows++; if (st == 2 && i < 8) g.sel = i; }
        if ((st == 6 || st == 7) && !big) { uint32_t f = rd32(GA(0x81d5b08u - 0x7c00000u) + 48u * (uint32_t)st + 32), gl = f ? rd32(f + 12) : 0, ng = f ? rd32(f + 16) : 0; for (; rd16(t); t += 2) { uint32_t c = rd16(t) < 32 ? 0 : rd16(t) - 32u; if (gl && c < ng) okw += rd16(gl + 8 * c + 4); } }
        if ((st == 6 || st == 7) && big < 4) { at[big][0] = x; at[big++][1] = y; }
    }
    if (rows < 6 || !head || !big) return 0;
    if (head >= 'a' && head <= 'z') head -= 32; g.saving = head == 'S' || head == 'Z';
    for (int i = 0; i < 8; i++) { int k = 0; if (row[i]) for (uint32_t t = row[i]; rd16(t) && k < 26; t += 2) g.name[i][k++] = (char)rd16(t); if (k == 1 && g.name[i][0] == '_') g.name[i][0] = 0; sv_hot[i][0] = gx[m] > 0 ? 130 : 30; sv_hot[i][1] = gy[m] + 20 * i + 9; }
    int mid = tex_w / 2; sv_hot[8][0] = big > 1 ? mid : 0; sv_hot[8][1] = at[0][1] + (big > 2 ? 8 : 11); sv_hot[9][0] = mid; sv_hot[9][1] = big > 2 ? at[1][1] + 22 : at[big - 1][1] + 11;     // OK and Cancel lie half over each other
    if (!g.saving || big < 3) g.can = !g.saving && big > 1 && g.sel >= 0 && g.name[g.sel][0] && g.name[g.sel][0] != '('; else g.can = named == 3 && evh == evt;
    if (g.saving && big < 3) g.sel = -1;
    // The game chooses the row it has marked, and it marks one when the mouse moves: so first there, a moment later a little on, and only then the click.
    // What it chose is compared with what was wanted, before anything is written over another saved game.
    static uint32_t t_there; int open = g.saving && big > 2;
    if (sv_want >= 0 && evh == evt && !open) {
        if (!t_there) { t_there = nframes | 1; vmove(sv_hot[sv_want][0] - 8, sv_hot[sv_want][1]); }
        else if (nframes - t_there > 4) { t_there = 0; named = 0; int i = sv_want; sv_want = -1; sv_click(i); t_click = nframes; }
    } else if (sv_want < 0 && sv_goal >= 0 && evh == evt && nframes - t_click > 6) {
        if (g.sel == sv_goal && (open || !g.saving)) sv_goal = -1;
        else if (g.sel >= 0 || nframes - t_click > 40) {
            fprintf(stderr, "[saves] wanted %d, got %d\n", sv_goal, g.sel);
            if (++sv_tries > 4) { sv_goal = -1; if (open) { ev(EV_KEY, 0x01, 0x1B, 1); ev(EV_KEY, 0x01, 0x1B, 0); } } else { sv_want = sv_goal; t_click = nframes; if (open) sv_click(9); }
        }
    }
    // In a mission OK lies half over the sixth row, and that one takes the click: another game was chosen and none loaded. So there it is
    // Enter, and what comes of it is looked at: still here after a while means the row again and then another way (the right end, the middle).
    if (nframes - (uint32_t)sv_seen > 3) { sv_ok = 0; sv_want = sv_goal = -1; }      // a page opened anew: nothing from the last one goes on by itself
    if (sv_ok && sv_goal < 0 && sv_want < 0 && evh == evt) {
        int way = sv_ok - 1; if (m) way = 2 - way;      // 0: the middle, 1: the right end, 2: Enter
#ifdef SLOWTEST
        if (m && !access(DIR3 "/svright.txt", F_OK)) way = 1;
#endif
        int x = way == 1 ? at[0][0] + okw - 5 : sv_hot[8][0];
        if (g.saving || big < 2 || sv_ok > 3 || (!sv_ok_t && g.sel != sv_ok_sel)) { fprintf(stderr, "[saves] gave up loading %d, %d marked\n", sv_ok_sel, g.sel); sv_ok = 0; }
        else if (!sv_ok_t) { vmove(x, sv_hot[8][1]); sv_ok_t = nframes | 1; sv_ok_clicked = 0; }
        else if (!sv_ok_clicked && nframes - sv_ok_t > 5) {
            sv_ok_clicked = 1; fprintf(stderr, "[saves] load %d (%d marked), way %d, x %d\n", sv_ok_sel, g.sel, way, x);
            if (g.sel != sv_ok_sel) ; else if (way == 2) { ev(EV_KEY, 0x1C, 0x0D, 1); ev(EV_KEY, 0x1C, 0x0D, 0); } else { move_t = now_ms(); move_f = nframes; ev(EV_MOUSE, 0, 0, 1); ev(EV_MOUSE, 0, 0, 0); }
        } else if (nframes - sv_ok_t > 40) { sv_ok++; sv_ok_t = 0; if (g.sel != sv_ok_sel) { sv_want = sv_goal = sv_ok_sel; sv_tries = 0; } }
    }
    if (sv_ok) { g.can = 0; g.sel = sv_ok_sel; }
    if (sv_goal >= 0) { g.can = 0; g.sel = sv_goal; }
    sv_page = g; sv_seen = (int)nframes; return 1;
}
// On the top screen that page is its heading, "choose on the bottom screen" and nothing else; returns the new end
static uint32_t sv_top(uint32_t p, uint32_t e) {
    uint32_t w = p; int m = tex_w == 400;
    for (uint32_t q = p; q + 8 < e; ) {
        int st = rd8(q + 4); uint32_t a = q, k = q + 7; for (; rd16(k); k += 2) ; q = k + 2;
        if (st == 8 || (st != 1 && st != 2 && st != 6 && st != 7)) { memmove(PTR(w), PTR(a), q - a); w += q - a; }
    }
    const char *s = own_text("CHOOSE ON THE BOTTOM SCREEN"); uint32_t font = rd32(GA(0x81d5b08u - 0x7c00000u) + 48u * 3 + 32), gl = font ? rd32(font + 12) : 0; int wd = 0;
    if (w + 9 + 2 * strlen(s) > e || !gl) return w;
    wr16(w + 2, m ? 150 : 250); wr8(w + 4, 3); wr8(w + 5, 0); wr8(w + 6, 1); uint32_t t = w + 7;
    for (; *s; s++, t += 2) { wr16(t, (uint8_t)*s); wd += rd16(gl + 8u * (uint32_t)((uint8_t)*s - 32) + 4); }
    wr16(t, 0); wr16(w, (uint32_t)((tex_w - wd) / 2) & 0xffff); return t + 2;
}
void main_menu_tidy(void);
void menu_items(CPU *R, void (*orig)(CPU *)) {
    if (!in_mission) main_menu_tidy();
    uint32_t p = DV(0x819df0cu), e = DV(0x8669058u), h = 0; int n = 0, rows_ = 0, edit = -1, len = 0, first = nav_n;
    if (nav_log < 0) nav_log = access(DIR3 "/navlog.txt", F_OK) == 0;
    static uint32_t said; uint32_t all = 0; for (uint32_t q = p; q + 8 < e; q++) all = all * 31 + rd8(q); int log = nav_log && all != said; said = all;
    if (log) fprintf(stderr, "[items] frame %lu mission %d\n", (unsigned long)nframes, in_mission);
    for (uint32_t q = p; q + 8 < e; ) {
        int x = (int16_t)rd16(q), y = (int16_t)rd16(q + 2), st = rd8(q + 4), hot = rd8(q + 6), w = 0, hh = 0, k = 0; char t[48];
        uint32_t q0 = q, font = rd32(GA(0x81d5b08u - 0x7c00000u) + 48u * (uint32_t)st + 32), gl = font ? rd32(font + 12) : 0, ng = font ? rd32(font + 16) : 0;
        for (q += 7; rd16(q); q += 2) {
            uint32_t c = rd16(q), g = c < 32 ? 0 : c - 32; if (k < 47) t[k++] = (char)c;
            if (gl && g < ng) { w += rd16(gl + 8 * g + 4); if (rd16(gl + 8 * g + 6) > hh) hh = rd16(gl + 8 * g + 6); }
        }
        q += 2; t[k] = 0;
        if (st == 3 && !strncmp(t, "Version ", 8)) { static const char own[] = "Nintendo 3DS version " VERSION_TEXT; int j = 0; uint32_t c = q0 + 7;
            if (q == e) {       // the last one: what is left of its room takes "3DS", beside the title
                for (; own[j]; c += 2) wr16(c, (uint8_t)own[j++]); wr16(c, 0); c += 2;
                wr16(c, 474); wr16(c + 2, 88); wr8(c + 4, 8); wr8(c + 5, rd8(q0 + 5)); wr8(c + 6, 1); c += 7; for (const char *k3 = "3DS"; *k3; c += 2) wr16(c, (uint8_t)*k3++); wr16(c, 0); DW(0x8669058u, e = q = c + 2);
            } else for (; rd16(c); c += 2, j++) wr16(c, j < (int)sizeof own - 1 ? (uint8_t)own[j] : 32); }
        if (log) fprintf(stderr, "  %d,%d %dx%d style %d hot %d '%s'\n", x, y, w, hh, st, hot, t);
        if (st == 1) rows_++; if (st == 2 && k && t[k - 1] == '_') { edit = k; }
        if (st == 2 && k && !(k == 1 && t[0] == '_')) len = k; (void)q0;
        if (n < 48 && k && nav_style(st)) { nav[n].x = (int16_t)x; nav[n].y = (int16_t)y; nav[n].w = (int16_t)w; nav[n].h = (int16_t)hh; nav[n++].style = (uint8_t)st; h = h * 31 + (uint32_t)(x + y * 700); }
    }
    (void)first;
    // Saving: a slot was picked and the game waits for a name from the keyboard. It gets the date and the time, and the cursor goes to OK.
    int big = 0; for (int i = 0; i < n; i++) big += nav[i].style == 6 || nav[i].style == 7;
    int naming = rows_ >= 5 && big >= 3; static int quiet; if (edit >= 0) quiet = 0; else if (!naming && ++quiet > 30) named = 0;
    if (naming) {
        int k = 0; for (int i = 0; i < n; i++) if (nav[i].style == 6 || nav[i].style == 7) nav[k++] = nav[i];
        n = k; h = 0;
        nav_hash = 0;
        naming_len = len; static uint32_t busy; if (len || evh != evt) busy = nframes;
        if (sv_goal >= 0) ;                                     // not sure yet that it is the right one
        else if (edit >= 0 && !named && len) { if (evh == evt) for (int i = 0; i < (len < 6 ? len : 6); i++) panel_key(0x0E, 8); }   // the old name first; some get lost, so until it is gone
        else if (edit >= 0 && !named && nframes - busy > 20) {       // the last of them has been seen
            named = 1; nav_dir = 0; char name[32]; void save_stamp(char *o, size_t n); save_stamp(name, sizeof name);
            for (char *c = name; *c; c++) {                 // as keys: the game takes no text messages here
                static const char rows3[3][12] = {"QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM"}; static const uint8_t base[3] = {0x10, 0x1E, 0x2C}; int C = *c >= 'a' && *c <= 'z' ? *c - 32 : *c, dik = 0;
                if (C == '0') dik = 0x0B; else if (C > '0' && C <= '9') dik = 2 + C - '1'; else if (C == ' ') dik = 0x39; else if (C == '.') { panel_key(0x34, 0xBE); continue; }
                for (int k3 = 0; k3 < 3; k3++) for (int j = 0; rows3[k3][j]; j++) if (rows3[k3][j] == C) dik = base[k3] + j;
                if (dik) panel_key(dik, C);
            }
        } else if (named == 1 && evh == evt) { named = 2; nav_dir = 6; }      // written: now to OK; a nudge first, the game marks what the mouse has moved to
        else if (named == 2 && !nav_dir) { named = 3; nav_dir = 5; }
    }
    nav_n = n; nav_seen = nframes; if (h != nav_hash) { nav_hash = h; if (nav_keys && n) nav_dir = 5; }   // a new page: on its first entry
    int saves = e > p && e - p <= 8192 && sv_look(p, e, tex_w == 400); if (!saves && nframes - (uint32_t)sv_seen > 30) sv_want = sv_goal = -1;
    if (saves && tex_w != 400) { static uint8_t whole[8192]; memcpy(whole, PTR(p), e - p); uint32_t e1 = sv_top(p, e); DW(0x8669058u, e1); orig(R); memcpy(PTR(p), whole, e - p); if (DV(0x8669058u) == e1) DW(0x8669058u, e); return; }
    if (tex_w != 400 || e <= p || e - p > 8192) { orig(R); return; }
    // In a mission the page is laid out for 640x480 and squeezed: the small letters are used for it, and what lies outside comes in.
    static uint8_t keep[8192]; uint32_t e0 = e; memcpy(keep, PTR(p), e - p); if (saves) DW(0x8669058u, e = sv_top(p, e)); uint32_t tab = GA(0x81d5b08u - 0x7c00000u) + 32, f[3];
    for (int i = 0; i < 3; i++) f[i] = rd32(tab + 48u * (uint32_t)(6 + i));
    for (uint32_t q = p; q + 8 < e; ) {
        int x = (int16_t)rd16(q), y = (int16_t)rd16(q + 2), st = rd8(q + 4), wb = 0, ws = 0; uint32_t a = q; q += 7;
        uint32_t text = q; for (; rd16(q); q += 2) if (st >= 6 && st <= 8) {
            uint32_t g = rd16(q) < 32 ? 0 : rd16(q) - 32, fb = f[st - 6], fs = rd32(tab + 48u * (uint32_t)(st - 5));
            if (g < rd32(fb + 16)) wb += rd16(rd32(fb + 12) + 8 * g + 4);
            if (g < rd32(fs + 16)) ws += rd16(rd32(fs + 12) + 8 * g + 4);
        }
        if (st >= 6 && st <= 8) { x += (wb - ws) / 2; y += 4; if (y > 219) y = 219; }
        else if (x < 0) { x += 48; if (naming && y > 150) for (uint32_t k = text; k < q; k += 2) wr16(k, 32); }   // under OK and Cancel
        wr16(a, (uint32_t)x & 0xffff); wr16(a + 2, (uint32_t)y & 0xffff); q += 2;
    }
    static const uint8_t from[4] = {1, 2, 3, 5}, to[4] = {6, 7, 8, 10}; uint32_t atlas = GA(0x8585980u - 0x7c00000u), o[4][3];   // 5 and 10: their shine
    for (int i = 0; i < 4; i++) {
        uint32_t d = tab + 48u * to[i], g = tab + 48u * from[i], da = atlas + 8u * to[i], ga = atlas + 8u * from[i];
        o[i][0] = rd32(d); o[i][1] = rd32(da); o[i][2] = rd32(da + 4); wr32(d, rd32(g)); wr32(da, rd32(ga)); wr32(da + 4, rd32(ga + 4));
    }
    uint32_t lb = atlas - 0x30, ls = atlas - 0x60, pb = GA(0x847cbf4u - 0x7c00000u), l0 = rd32(lb), l1 = rd32(lb + 4), l2 = rd32(pb);   // the letters of styles 6-9 and 1-4
    wr32(lb, rd32(ls)); wr32(lb + 4, rd32(ls + 4)); wr32(pb, rd32(pb - 0x18));
    orig(R);
    wr32(lb, l0); wr32(lb + 4, l1); wr32(pb, l2);
    for (int i = 0; i < 4; i++) { wr32(tab + 48u * to[i], o[i][0]); wr32(atlas + 8u * to[i], o[i][1]); wr32(atlas + 8u * to[i] + 4, o[i][2]); }
    memcpy(PTR(p), keep, e0 - p); if (saves && DV(0x8669058u) == e) DW(0x8669058u, e0);
}
static int nav_on(void) { return nav_n > 0 && nframes - nav_seen < 3; }
int plat_menu_open(void) { return nav_on() || (sv_seen && nframes - (uint32_t)sv_seen <= 3); }
static void nav_step(int d) {                        // 1 up, 2 down, 3 left, 4 right, 5 the first one; in the game's thread
    int cx = g_mouse_x, cy = g_mouse_y, best = -1, bs = 1 << 30, wrap = -1, ws = 1 << 30;
    for (int i = 0; i < nav_n; i++) {
        int x = nav[i].x + nav[i].w / 2, y = nav[i].y + nav[i].h / 2; if (x < 20) x = 20; int dx = x - cx, dy = y - cy, inside = abs(dx) <= nav[i].w / 2 && abs(dy) <= nav[i].h / 2;
        int along = d == 1 ? -dy : d == 2 ? dy : d == 3 ? -dx : d == 4 ? dx : 0, across = d < 3 ? abs(dx) : abs(dy);
        if (d >= 5) { int s = y * 1000 + x; if (s < bs) { bs = s; best = i; } continue; }
        if (inside) continue;
        if (d > 2 && across > nav[i].h) continue;
        if (along > 3) { int s = along * 4 + across; if (s < bs) { bs = s; best = i; } }
        else if (along < -3) { int s = along * 4 + across; if (s < ws) { ws = s; wrap = i; } }        // past the end: from the other side
    }
    if (best < 0) best = wrap; if (best < 0) return;
    int bx = nav[best].x + nav[best].w / 2; vmove((bx < 20 ? 20 : bx) + (d == 6 ? 5 : 0), nav[best].y + nav[best].h / 2); move_t = now_ms(); move_f = nframes;
}
#undef DV
// ---- the encyclopaedia ----
// Addresses of D3DPopTB.exe. 8349e08 the page (a text's number), 8349e0c its height, 8349e10 how far it is scrolled of 8349e14, 8349ec0 the
// pages before. 8349e50 the laid out text: x, y, w, h, 0xc pixels scrolled, 0x10 lines, 0x14 between them, 0x18 the first line
// (height, words, next line); a word: what, letters, link or -1, font (8), a picture (9), next word (0xa).
static int help_sel = -1; static uint32_t help_on;
static uint32_t help_first;
void help_do(int what) {
    CPU *R = cpu_current(); uint32_t cx = R->ecx, page = rd32(0x8349e08u);
    if (what == -1 && (!rd32(0x8349ec4u) || (help_base && page == help_first))) what = -2;
    if (what == -2) { help_base = 0; panel_key(0x3B, 0x70); return; }
    R->ecx = 0x8349ec0u; guest_call(R, what < 0 ? 0x8025180u : 0x8025140u, 1, page - 0x3d7u);
    if (what < 0) { R->ecx = 0x8349ec0u; uint32_t p = guest_call(R, 0x80251e0u, 0); if (p != ~0u) wr32(0x8349e08u, p + 0x3d7u); } else wr32(0x8349e08u, (uint32_t)what + 0x3d7u);
    R->ecx = cx; wr32(0x8349e10u, 0);
}
static struct { int16_t x, y, w, h; } hl[64];
static int help_links(void) {
    CPU *R = cpu_current(); static uint32_t buf; if (!buf) buf = gmalloc(1024);
    uint32_t o = 0x8349e50u; int n = 0, y = (int16_t)rd16(o + 2) - (int16_t)rd16(o + 12);
    for (uint32_t l = rd32(o + 0x18); l && n < 64; l = rd32(l + 6)) {
        int x = (int16_t)rd16(o), link = 0; for (uint32_t w = rd32(l + 2); w; w = rd32(w + 10)) link |= rd16(w + 6) != 0xffff;
        for (uint32_t w = rd32(l + 2); w && link && n < 64; w = rd32(w + 10)) {
            int wd = 0;
            if (rd8(w + 9)) wd = rd16(rd32(0x819df14u) + 8 * rd32(w) + 4);
            else {
                uint32_t k = rd16(w + 4), f = rd32(0x847cbd0u + 4u * rd8(w + 8)); if (k > 500) k = 500;
                uint32_t m = 0; int tag = 0; for (uint32_t i = 0; i < k; i++) { uint32_t c = rd16(rd32(w) + i * 2); if (c == 60) tag = 1; else if (c == 62) tag = 0; else if (!tag) { wr16(buf + m * 2, c); m++; } } wr16(buf + m * 2, 0);      // without <a 4>
                if (guest_call(R, 0x8093210u, 0)) guest_call(R, 0x8051b40u, 1, f); else guest_call(R, 0x8116d30u, 2, 0x8191688u, f);
                wd = (int)(guest_call(R, 0x809a630u, 1, buf) & 0xffff);
            }
            if (rd16(w + 6) != 0xffff && wd > 2) { hl[n].x = (int16_t)x; hl[n].y = (int16_t)y; hl[n].w = (int16_t)wd; hl[n++].h = (int16_t)rd16(l); }
            x += wd;
        }
        y += rd16(l) + (int)rd32(o + 0x14);
    }
    return n;
}
static void help_step(int d) {                       // 1, 2: the link before, the next one, scrolling if need be; 3, 4: a page
    int n = help_links(), top = (int16_t)rd16(0x8349e52u), H = (int16_t)rd16(0x8349e56u), most = (int)rd32(0x8349e14u), s = (int)rd32(0x8349e10u), rest = (int)rd32(0x8349e0cu) - H, by = 0, to = -1;
    if (rd32(0x8349e08u) != help_on) { help_on = rd32(0x8349e08u); help_sel = -1; }
    if (nav_log > 0) { fprintf(stderr, "[help] page %lu, %d links, height %d of %d, scrolled %d of %d\n", (unsigned long)help_on - 0x3d7, n, H, rest + H, s, most); for (int i = 0; i < n; i++) fprintf(stderr, "  %d,%d %dx%d\n", hl[i].x, hl[i].y, hl[i].w, hl[i].h); }
    if (d == 2) { to = help_sel + 1; if (help_sel < 0) while (to < n && hl[to].y < top) to++; if (to >= n) to = -1; }
    if (d == 1) to = help_sel > 0 ? help_sel - 1 : -1;
    int step = H * 2 / 3; if (d == 1 || d == 3) step = -step;
    if (to >= 0) { if (hl[to].y < top) by = hl[to].y - top - 4; else if (hl[to].y + hl[to].h > top + H) by = hl[to].y + hl[to].h - top - H + 4; if (abs(by) > abs(step)) by = step; }
    else by = step;
    if (by && most > 0 && rest > 0) {
        int t = s + (by * most + (by > 0 ? rest - 1 : 1 - rest)) / rest; if (t < 0) t = 0; if (t > most) t = most;
        by = rest * t / most - rest * s / most; wr32(0x8349e10u, (uint32_t)t);
    } else by = 0;
    if (to < 0) return;
    int y = hl[to].y - by; if (y < top - 2 || y + hl[to].h > top + H + 2) return;      // not there yet: the next press
    help_sel = to; vmove(hl[to].x + hl[to].w / 2, y + hl[to].h / 2); move_t = now_ms(); move_f = nframes;
}
#endif
static void drain(void) {
    if (in_movie) {              // anything pressed ends a movie; the game does not see it
        LightLock_Lock(&in_lk); acc_x = acc_y = 0; LightLock_Unlock(&in_lk);
        for (; evh != evt; evh = (evh + 1) % 64) movie_hit |= evq[evh].down;
        return;
    }
    uint32_t t = now_ms();
#ifdef POPTB_D3D
    { static int was; int h = panel_help(); if (h && !was) help_first = rd32(0x8349e08u); if (!h && was) help_base = 0; was = h; }
    if (help_cmd) { int c = help_cmd; help_cmd = 0; if (panel_help()) help_do(c); }
    if (nav_dir && panel_help()) { int d = nav_dir; nav_dir = 0; sync_cursor(); help_step(d); }
    if (nav_dir) { int d = nav_dir; nav_dir = 0; if (nav_on()) { sync_cursor(); nav_step(d); } }
#endif
    LightLock_Lock(&in_lk);
    int dx = (int)acc_x, dy = (int)acc_y;
    int held_back = evh != evt && evq[evh].type == EV_MOUSE;   // the cursor stays where the button was pressed until the game has seen it
    if (held_back) dx = dy = 0;
    acc_x -= (float)dx; acc_y -= (float)dy;
    LightLock_Unlock(&in_lk);
    if (dx || dy) { sync_cursor(); vmove(g_mouse_x + dx, g_mouse_y + dy); move_t = t; move_f = nframes; }
    // the map scrolls while the cursor is at the edge: with the stick let go, it is moved a little inside
    else if (in_mission && !stick_on && !slid && evh == evt && !di_mouse_btn[0] && t - move_t > 60) {
        sync_cursor();
        int x = g_mouse_x < 5 ? 5 : g_mouse_x > tex_w - 6 ? tex_w - 6 : g_mouse_x, y = g_mouse_y < 5 ? 5 : g_mouse_y > tex_h - 6 ? tex_h - 6 : g_mouse_y;
        if (x != g_mouse_x || y != g_mouse_y) { vmove(x, y); move_t = t; move_f = nframes; }
    }
    while (evh != evt) {
        int a = evq[evh].a, b = evq[evh].b, down = evq[evh].down;
        if (evq[evh].type == EV_KEY) {   // the game looks at its keys once per frame
            static uint32_t key_t[256], key_f[256];
            if (!down && !seen(t, key_t[a], key_f[a], KEY_MS)) break;
            if (down) { key_t[a] = t; key_f[a] = nframes; }
            key((uint32_t)a, (uint32_t)b, down);
        }
        else {
            if (!(down ? seen(t, move_t, move_f, PRESS_MS) && seen(t, btn_t, btn_f, 100) : seen(t, btn_t, btn_f, HOLD_MS))) break;
            button(a, down); btn_t = t; btn_f = nframes;
        }
        evh = (evh + 1) % 64;
    }
}

int plat_skip(void) { movie_hit = 0; in_movie = 1; gil_lock(); plat_pump(); gil_unlock(); in_movie = 0; return movie_hit; }

// HOME (and the closed lid) waits until a saved game is on the card, the game goes on meanwhile: pressed in the middle of one, the card stood still for
// the HOME menu and for us, the console hung and the save was lost (2026-12-27). Not for ever, should the card never answer. Only the main thread may do
// this, and it has a clock of its own: the cursor's thread was nearly always first at the one in plat_pump
static void apt_turn(uint32_t now) {
    static uint32_t last, t_hold; static int held; int save_busy(void); u32 tid; if (now - last < 8) return;
    svcGetThreadId(&tid, CUR_THREAD_HANDLE); if (tid != main_tid) return; last = now;
#ifdef SLOWTEST
    static uint32_t dn, dh, dt, gap, was; if (was && now - was > gap) gap = now - was; was = now; dn++; dh += save_busy(); if (now - dt > 3000) { fprintf(stderr, "[turn] %lu calls, %lu saving, longest gap %lu, HOME waits %d\n", (unsigned long)dn, (unsigned long)dh, (unsigned long)gap, g_home_waits); dt = now; dn = dh = gap = 0; }
#endif
    int hold = save_busy() && !aptShouldClose(); if (hold && !held) t_hold = now; held = hold;
    if (hold && now - t_hold > 60000) hold = 0;
    if (hold && aptShouldJumpToHome()) g_home_waits = 1;
#ifdef SLOWTEST
    static int ht = -1; if (ht < 0) ht = !access(DIR3 "/hometest.txt", F_OK); if (ht && hold && now - t_hold > 500) g_home_waits = 1;      // the emulator has no HOME menu: as if it was pressed half a second into a save
#endif
    if (hold) return;
    if (g_home_waits) { g_home_waits = 0; fprintf(stderr, "[apt] HOME waited for a saved game, let go %lu ms after its start, still saving %d\n", (unsigned long)(now - t_hold), save_busy()); }
    if (!aptMainLoop()) plat_quit(0);
}
void plat_pump(void) {
    static uint32_t last;
    uint32_t now = now_ms();
    apt_turn(now);
    if (now - last < 8) return;
    last = now;
    step = 1;
    step = 2;
    void game_patch(void); game_patch();
    if (nscript < 0) script_load();
    // its clock stands still while the game loads (no new picture for 0.15 s): the card of a real console is much slower
    static uint32_t s_ms, s_last, s_frame, s_seen; uint32_t t; if (nframes != s_frame) { s_frame = nframes; s_seen = now; }
    if (!s_last) s_ms = now - g_start_ms; else if (nframes < 30 || in_movie || now - s_seen < 150) s_ms += now - s_last;
    s_last = now; t = s_ms;
#ifdef BENCH
    script_now = s_ms;
#endif
    while (iscript < nscript && script[iscript].t <= t) {
        int a = script[iscript].a, b = script[iscript].b;
        switch (script[iscript++].kind) {
        case 1: ev(EV_KEY, a, b, 1); ev(EV_KEY, a, b, 0); break;
        case 2: case 3: {
            int m = script[iscript - 1].kind - 2;
            vmove(a, b); move_t = now; move_f = nframes; ev(EV_MOUSE, m, 0, 1); ev(EV_MOUSE, m, 0, 0); break;
        }
        case 7: fake_x = fake_x1 = a; fake_y = fake_y1 = b; fake_ms = 120; fake_t0 = now; fake_on = 1; break;
        case 15: fake_x = fake_x1 = a; fake_y = fake_y1 = b; fake_ms = 900; fake_t0 = now; fake_on = 1; break;      // held down
        case 8: fake_x1 = a; fake_y1 = b; fake_ms = 500; fake_t0 = now; fake_on = 1; break;
        case 6: { extern int g_mission_w, g_mission_h; g_mission_w = a; g_mission_h = b; break; }
        case 9: {   // the game's own memory, to work on the bottom screen on the PC
            FILE *f = fopen(DIR3 "/mem.bin", "wb");
            if (f) { fwrite(PTR(GA(0x57a000u)), 1, 0x9b6000 - 0x57a000, f); fclose(f); }
            f = fopen(DIR3 "/pal.bin", "wb"); if (f) { fwrite(last_pal, 1, sizeof last_pal, f); fclose(f); }
            uint32_t sp = rd32(GA(0x5a7d50u)); f = fopen(DIR3 "/spr.bin", "wb");
            if (f) { fwrite(&sp, 4, 1, f); fwrite(PTR(sp), 1, 0x90000, f); fclose(f); }
            fprintf(stderr, "memory written\n"); break;
        }
        case 10: fake_keys = (u32)a; fake_kt = now + (uint32_t)b; break;
        case 11: fake_keys = 0; fake_sx = a; fake_sy = b; fake_kt = now + 400; break;
        case 16: wr8((uint32_t)a + 0x7c00000u, (uint8_t)b); break;
        case 12: wr32((uint32_t)a + 0x7c00000u, rd32((uint32_t)a + 0x7c00000u) | (uint32_t)b); break;       // a flag of the game, by its address in D3DPopTB.exe
        case 14: {   // a tribe's people and buildings die: how a map really ends
            int n = 0; for (uint32_t i = 1; i <= 2000; i++) { uint32_t o = rd32(GA(0x878928u) + 4 * i); if (!o || rd8(o + 0x2f) != (uint32_t)a || (rd8(o + 0x2a) != 1 && rd8(o + 0x2a) != 2) || rd8(o + 0xc) & 1) continue;
                guest_call(cpu_current(), 0x80a79f0u, 3, o, (uint32_t)-30000, 0xffffffffu, 0); n++; }
            fprintf(stderr, "[script] %d of tribe %d hit\n", n, a); break;
        }
        case 13: vmove(a, b); break;               // only the cursor
        case 4: shot_every = (uint32_t)a; break;
        default: plat_quit(0);
        }
    }
    drain();
    step = 9;
}

// newlib for the 3DS has no pread; the caller holds the GIL, so the position is not shared meanwhile
ssize_t pread(int fd, void *buf, size_t n, off_t off) {
    off_t old = lseek(fd, 0, SEEK_CUR);
    if (old < 0 || lseek(fd, off, SEEK_SET) < 0) return -1;
    ssize_t r = read(fd, buf, n);
    lseek(fd, old, SEEK_SET);
    return r;
}
