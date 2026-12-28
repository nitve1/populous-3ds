// The test version (-DBENCH): a crowded battle is loaded again and again by itself, each time with one thing different, while the log
// notes pictures, stages, both cores, the GPU, memory and the battery. What costs time and power on a console no emulator can tell.
// Its saved game is in a folder of its own (BENCH), its logs too: the player's are left alone.
#if defined BENCH || defined MKB
#include "../runtime/rt.h"
// The fight has to last as long as the measurement: everybody gets a very long life. MKB: only this, for the saved game to be made with
void bench_heal(void) {
    static uint32_t last; uint32_t tn = rd32(0x849d188u); if (tn - last < 3) return; last = tn;
    for (uint32_t i = 1; i <= 2000; i++) { uint32_t o = rd32(GA(0x878928u) + 4 * i); if (o && rd8(o + 0x2a) == 1) { wr16(o + 0x6c, 20000); wr16(o + 0x6e, 20000); } }
}
#endif
#ifdef BENCH
#include <3ds.h>
#include <malloc.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "power3ds.h"
#include "panel3ds.h"
#define DIR3 "/3ds/populous"
extern volatile int g_bat, g_charging, g_away; extern int g_opt, show_fps; int g_bench_fps; int g_bench_dark;
uint32_t now_ms(void), heap_left(void); void light_bench(int on), plat_quit(int), script_run(const char *), gil_lock(void), gil_unlock(void);
#ifndef BENCH_STEP
#define BENCH_STEP 1
#endif
#ifndef BENCH_RUN
#define BENCH_RUN 60          // seconds of play from each load
#endif
enum { V_BASE, V_PLD, V_DARK, V_FPS15, V_STILL, V_SLOWCLOCK, V_N };
#ifdef MEMDUMP      // the whole memory of the game in the middle of the battle, for tests on the PC: NAME.txt has address, size, place in NAME.bin
static void memdump(const char *name) {
    char f[80]; snprintf(f, sizeof f, "/3ds/populous/%s.bin", name); FILE *o = fopen(f, "wb"); snprintf(f, sizeof f, "/3ds/populous/%s.txt", name); FILE *l = fopen(f, "w"); if (!o || !l) return;
    static uint8_t part[65536]; unsigned long at = 0;
    for (uint32_t a = 0x00100000; a < 0x18000000;) {
        MemInfo i; PageInfo p; if (R_FAILED(svcQueryMemory(&i, &p, a)) || !i.size) break;
        if (i.base_addr >= 0x08000000 && i.base_addr < 0x10000000 && (i.perm & 1) && i.state != MEMSTATE_FREE) { fprintf(l, "%lx %lx %lx\n", (unsigned long)i.base_addr, (unsigned long)i.size, at); for (uint32_t q = 0; q < i.size; q += sizeof part) { uint32_t n = i.size - q < sizeof part ? i.size - q : sizeof part; memcpy(part, (void *)(uintptr_t)(i.base_addr + q), n); fwrite(part, 1, n, o); } at += i.size; }
        a = i.base_addr + i.size;
    }
    fclose(o); fclose(l); fprintf(stderr, "[bench] memory written\n");
}
#endif

volatile int bench_late;      // the last seconds of a run, with the shaman: the profile keeps its turns apart
static const char *const vname[V_N] = {"base", "fetch", "dark", "fps15", "still", "268mhz"};
#ifdef PROF
static const uint8_t old_[] = {V_PLD, V_PLD}, new_[] = {V_PLD, V_PLD};      // as the game is
#else
// what is compared for the battery needs six minutes and more: a percent is about two and a half
static const uint8_t old_[] = {0, 1, 0, 1, 0, 1, 2, 2, 2, 2, 2, 2, 3, 3, 3, 3, 3, 3, 4, 4, 4, 4, 4, 4}, new_[] = {0, 1, 0, 1, 0, 1, 2, 2, 2, 2, 2, 2, 3, 3, 3, 3, 3, 3, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5, 5, 5};
#endif
void bench_files(void) {       // while the romfs is open
    mkdir(DIR3 "/BENCH", 0777); static const char *const n[] = {"SAVGAM08.HDR", "SAVGAM08.L00"}; static char b[8192];
    for (int i = 0; i < 2; i++) {
        char a[64], c[64]; snprintf(a, sizeof a, "romfs:/bench/%s", n[i]); snprintf(c, sizeof c, DIR3 "/BENCH/%s", n[i]); FILE *f = fopen(a, "rb"), *o = f ? fopen(c, "wb") : NULL; size_t k;
        if (!o) { fprintf(stderr, "[bench] no %s\n", a); if (f) fclose(f); continue; }
        while ((k = fread(b, 1, sizeof b, f))) fwrite(b, 1, k, o); fclose(o); fclose(f);
    }
}
// How long is a line of memory (32 bytes) in coming? One by one, asked for ahead, in no order, written
static void memory(void) {
    enum { N = 8192 }; uint32_t *m = memalign(32, N * 32); if (!m) return; volatile uint32_t sink; uint32_t s = 0, t[6]; uint64_t a;
#define LAP(k) t[k] = (uint32_t)((svcGetSystemTick() - a) * 1000 / 268 / N)
    for (int i = 0; i < N; i++) m[i * 8] = (uint32_t)(i * 5 + 1) % N;
    a = svcGetSystemTick(); for (int i = 0; i < N; i++) s += m[i * 8]; LAP(0);
    a = svcGetSystemTick(); for (int i = 0; i < N; i++) { __builtin_prefetch(m + i * 8 + 16); s += m[i * 8]; } LAP(1);
    a = svcGetSystemTick(); for (int i = 0; i < N; i++) { __builtin_prefetch(m + i * 8 + 32); s += m[i * 8]; s = s * 5 + 1; s ^= s >> 3; s = s * 9 + 7; s ^= s >> 5; } LAP(2);
    a = svcGetSystemTick(); for (int i = 0; i < N; i++) { s += m[i * 8]; s = s * 5 + 1; s ^= s >> 3; s = s * 9 + 7; s ^= s >> 5; } LAP(3);
    uint32_t p = 0; a = svcGetSystemTick(); for (int i = 0; i < N; i++) p = m[p * 8]; LAP(4);
    a = svcGetSystemTick(); for (int i = 0; i < N; i++) m[i * 8] = s; LAP(5);
    sink = s + p; (void)sink; free(m);
    fprintf(stderr, "[memory] ns a line: read %lu, asked for ahead %lu, with work %lu instead of %lu, in no order %lu, written %lu\n", (unsigned long)t[0], (unsigned long)t[1], (unsigned long)t[2], (unsigned long)t[3], (unsigned long)t[4], (unsigned long)t[5]);
}
// What the screen shows decides what is pressed: a console loads at its own pace, and a message ("the shaman was killed") stops the game
int plat_menu_open(void), panel_space(void), panel_flyby(void);
static void load_step(int mission, uint32_t now) {
    static uint32_t next; static int tries; if ((int32_t)(now - next) < 0) return; MenuSaves sv; next = now + 1500;
    if (menu_saves(&sv)) { if (sv.sel != 7) menu_saves_press(7); else if (sv.can) { menu_saves_press(8); next = now + 12000; } return; }
    if (mission && (panel_box(-1, -1) || panel_space())) { fprintf(stderr, "[bench] a message put away\n"); script_run("0 hold 1 200\n"); return; }
    if (plat_menu_open()) { if (++tries > 6) { tries = 0; script_run("0 key 1 0x1B\n"); } else script_run(mission ? "0 click 200 111\n" : "0 click 320 229\n"); return; }
    script_run(mission ? "0 hold 8 200\n" : "0 key 1 0x1B\n");
}
void bench_tick(int mission) {      // in the game's thread, after a picture
    static int st, run = -1, v, n3 = -1, boxes; static uint32_t t0, turn, n, ended, box_t; uint32_t now = now_ms(), tn = rd32(0x849d188u);
    if (n3 < 0) { bool b = false; APT_CheckNew3DS(&b); n3 = b; memory(); show_fps = 1; t0 = now; }
    if (mission) bench_heal();
    switch (st) {
    case 0:      // is being loaded: until its turns pass
        if (!mission || tn < ended) ended = 0;      // loaded: the turns are those of the saved game again
        if (!mission || ended) { n = 0; turn = tn; load_step(mission, now); return; }
        if (tn == turn) { if (now - t0 > 120000) { t0 = now; ended = tn + 1; fprintf(stderr, "[bench] once more\n"); } return; }
        turn = tn; if (++n < 12) return;
        run += BENCH_STEP; v = n3 ? new_[run % (int)sizeof new_] : old_[run % (int)sizeof old_]; boxes = 0;
        if (run / (int)(n3 ? sizeof new_ : sizeof old_) & 1) { int c = (int)(n3 ? sizeof new_ : sizeof old_); v = n3 ? new_[c - 1 - run % c] : old_[c - 1 - run % c]; }      // there and back: the battery falls unevenly
        g_opt = v == V_PLD; g_bench_fps = v == V_FPS15 ? 15 : 0; if (n3) osSetSpeedupEnable(v != V_SLOWCLOCK); light_bench(v != V_DARK);
        fprintf(stderr, "[bench] run %d %s, turn %lu, battery %d, %lu KB left\n", run, vname[v], (unsigned long)tn, g_bat, (unsigned long)heap_left() >> 10); t0 = now; st = 1;
#ifdef LEAK
        void leak_look(void); leak_look();
#endif
        if (v == V_STILL) { gil_unlock(); while (now_ms() - t0 < BENCH_RUN * 1000 && !g_away) svcSleepThread(50000000); gil_lock(); }
        return;
    default:
        if (now - t0 < BENCH_RUN * 1000) {
            if (now - box_t > 700 && (panel_box(-1, -1) || panel_space())) { box_t = now; boxes++; script_run("0 hold 1 200\n"); }
            else {      // the second half of a run with a moving view, always the same way: round, there and back
                static int leg; int half = BENCH_RUN * 500, at = (int)(now - t0) - half, k = at < 0 ? -1 : at / 2500; char s[40]; static const int key[4] = {0x100, 0x200, 0x200, 0x100};
                bench_late = k >= 3; if (k >= 0 && k != leg && at < half - 2500) { 
#ifdef MEMDUMP
                if (!k) memdump("dump_mid");
#endif
                if (!k) fprintf(stderr, "[bench] the view moves\n"); snprintf(s, sizeof s, "0 hold %d 2300\n", key[k & 3]); script_run(s); } leg = k;
            }
            return;
        }
        bench_late = 0; 
#ifdef MEMDUMP
        memdump("dump_end");
#endif
        fprintf(stderr, "[bench] end of run %d %s, turn %lu, battery %d, %d messages\n", run, vname[v], (unsigned long)tn, g_bat, boxes);
        g_opt = 0; g_bench_fps = 0; if (n3) osSetSpeedupEnable(true); light_bench(1); st = 0; t0 = now; turn = ended = tn; n = 0;
#ifdef PROF
        if (run + 1 >= (int)sizeof old_) { plat_quit(0); return; }
#endif
        if (g_bat >= 0 && g_bat <= 6 && !g_charging) { fprintf(stderr, "[bench] battery nearly empty\n"); plat_quit(0); return; }
    }
}
#endif
