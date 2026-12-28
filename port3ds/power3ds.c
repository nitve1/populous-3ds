// Settings, battery and the automatic saved game.
// The battery: the screens take the most of it. Nintendo's own figures for the first 3DS are 3 hours with the brightest picture and 5
// with the darkest. The bottom light can be switched off by itself; how bright it was cannot be read on an ordinary 3DS, so nothing is dimmed.
#include "../runtime/rt.h"
#include <3ds.h>
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "power3ds.h"
#define DIR3 "/3ds/populous"
#define SAVE3 DIR3 "/SAVE"
#define SLOT 8
int g_set[NSET] = {1, 1, 0};                 // autosave, saver, when the bottom light goes out: 0 never, 1 after 30 s, 2 after 2 minutes
static const char *const nm[NSET] = {"autosave", "saver", "bottom"}; static const int top[NSET] = {1, 1, 2};
extern volatile int g_away, g_save_stale; int save_busy(void); uint32_t now_ms(void), heap_left(void); const char *own_text(const char *);
int panel_space(void), panel_flyby(void), panel_box(int, int), panel_help(void); void dircache_drop(void); int plat_menu_open(void);

void set_load(void) {
    FILE *f = fopen(DIR3 "/settings.txt", "r"); char k[24]; int v; if (!f) return;
    while (fscanf(f, "%23s %d", k, &v) == 2) for (int i = 0; i < NSET; i++) if (!strcmp(k, nm[i]) && v >= 0 && v <= top[i]) g_set[i] = v;
    fclose(f);
}
void set_next(int i) {                       // in the game's thread
    g_set[i] = g_set[i] >= top[i] ? 0 : g_set[i] + 1;
    FILE *f = fopen(DIR3 "/settings.txt", "w"); if (!f) return;
    for (int k = 0; k < NSET; k++) fprintf(f, "%s %d\n", nm[k], g_set[k]);
    fclose(f);
}

// ---- the battery: by the log's thread. The sessions are closed at once, others want them too ----
volatile int g_bat = -1, g_bat_low, g_charging; static volatile int save_now; static int light_off;
void bat_tick(void) {
    static uint32_t t; static int asked10, asked5, no_mcu; uint32_t now = now_ms(); if (t && now - t < 20000) return; t = now | 1;
    u8 ch = 0, r[4] = {0}, lv = 0; int pc = -1; Result p = ptmuInit();
    if (R_SUCCEEDED(p)) { PTMU_GetBatteryChargeState(&ch); PTMU_GetBatteryLevel(&lv); ptmuExit(); }
    Result m = -1; if (!no_mcu) { m = mcuHwcInit(); if (R_SUCCEEDED(m)) { m = MCUHWC_ReadRegister(0x0A, r, 4); mcuHwcExit(); } if (R_FAILED(m)) { no_mcu = 1; fprintf(stderr, "[battery] no figures: %lx\n", (unsigned long)m); } }
    if (R_SUCCEEDED(m) && r[1] <= 100 && (r[1] || r[2])) pc = r[1]; else if (R_SUCCEEDED(p) && lv) pc = lv >= 5 ? 100 : lv * 20;
    g_bat = pc; g_charging = ch;
    // hundredths of a percent, 5 mV steps: what two logs are compared by
    fprintf(stderr, "[battery] %d.%02d%%, %d mV, %d C, level %d, charging %d, bottom light %s, saver %d, wifi %d, 3D %d\n", r[1], r[2] * 100 / 256, r[3] * 20, (s8)r[0], lv, ch, light_off ? "off" : "on", g_set[SET_SAVER], osGetWifiStrength(), osGet3DSliderState() > 0);
    if (ch || pc < 0) { asked10 = asked5 = g_bat_low = 0; return; }
    int exact = R_SUCCEEDED(m);
    if (pc > 14) asked10 = asked5 = g_bat_low = 0;
    if (pc <= (exact ? 10 : 20) && !asked10) { asked10 = 1; g_bat_low = (int)(now | 1); save_now = 1; }
    if (exact && pc <= 5 && !asked5) { asked5 = 1; g_bat_low = (int)(now | 1); save_now = 1; }
}

// ---- the light of the bottom screen ----
static LightLock lk = 1; static volatile uint32_t t_used; static volatile int asleep;
static int has_two(void) { static int two = -1; if (two < 0) { u8 m = 3; if (R_SUCCEEDED(cfguInit())) { CFGU_GetSystemModel(&m); cfguExit(); } two = m != 3; } return two; }      // a 2DS has one light for both
static void light(int on) {
    LightLock_Lock(&lk);
    if (light_off == on && !(asleep && !on)) {
        if (R_SUCCEEDED(gspLcdInit())) { Result r = on ? GSPLCD_PowerOnBacklight(GSPLCD_SCREEN_BOTTOM) : GSPLCD_PowerOffBacklight(GSPLCD_SCREEN_BOTTOM); gspLcdExit(); if (R_SUCCEEDED(r) || on) light_off = !on; fprintf(stderr, "[light] bottom %s, %lx\n", on ? "on" : "off", (unsigned long)r); }
    }
    LightLock_Unlock(&lk);
}
void light_on(void) { light(1); }
#ifdef BENCH
void light_bench(int on) { light(on); }
#endif
int light_input(int touched, int other, int may) {      // by the input thread; 1: the touch only woke the screen
    static int waking; uint32_t now = now_ms(); if (!t_used) t_used = now;
#ifdef BENCH
    (void)waking; return 0;      // the test itself switches it
#endif
    if (touched || other || !may) { t_used = now; if (light_off) { light(1); if (touched) waking = 1; } }
    else if (g_set[SET_BOTTOM] && !light_off && !asleep && now - t_used > (g_set[SET_BOTTOM] == 1 ? 30000u : 120000u) && has_two()) light(0);
    if (waking && !touched) { waking = 0; return 1; } return waking;
}
void light_apt(int away) { if (away) { asleep = 1; if (light_off) light(1); } else { t_used = now_ms(); asleep = 0; } }

// ---- the automatic saved game: every 3 minutes of play, by the game's own function, as its quick save does ----
volatile int g_autosave;                     // under way: fileio.c keeps the file before until the new one is there
static volatile int other_in_slot = 1;
void auto_saved_by_hand(const char *p) { if (!g_autosave && !strcasecmp(p + strlen(p) - 12, "savgam08.hdr")) other_in_slot = 1; }
int auto_keep(const char *p) { char e[32]; if (!g_autosave) return 0; snprintf(e, sizeof e, "savgam08.L%02d", g_autosave - 1); return !strcasecmp(p + strlen(p) - 12, e); }
static void move_other(void) {               // a game saved there by hand goes to SAVE/SLOT8, it is not written over
    char n[32] = {0}, a[320], b[320]; FILE *f = fopen(SAVE3 "/SAVGAM08.HDR", "rb"); if (!f) return;
    if (fseek(f, 0x38, SEEK_SET) || fread(n, 1, 31, f) < 5) n[0] = 0; fclose(f); if (!strncmp(n, "AUTO ", 5)) return;
    mkdir(SAVE3 "/SLOT8", 0777); DIR *d = opendir(SAVE3 "/SLOT8"); struct dirent *e; char l[40][20]; int k = 0;
    if (d) { while ((e = readdir(d)) && k < 40) if (!strncasecmp(e->d_name, "savgam08.", 9) && strlen(e->d_name) < 20) strcpy(l[k++], e->d_name); closedir(d); }
    while (k) { snprintf(a, sizeof a, "%s/SLOT8/%s", SAVE3, l[--k]); remove(a); }
    if ((d = opendir(SAVE3))) { while ((e = readdir(d)) && k < 40) if (!strncasecmp(e->d_name, "savgam08.", 9) && strlen(e->d_name) < 20) strcpy(l[k++], e->d_name); closedir(d); }
    int bad = 0; while (k) { k--; snprintf(a, sizeof a, "%s/%s", SAVE3, l[k]); snprintf(b, sizeof b, "%s/SLOT8/%s", SAVE3, l[k]); if (rename(a, b)) bad++; }
    dircache_drop(); g_save_stale = 1; fprintf(stderr, "[autosave] slot 8 was \"%s\": moved to SAVE/SLOT8, %d failed\n", n, bad);
}
void save_stamp(char *o, size_t n) {         // 28 Dec 11.45
    time_t now = time(NULL); struct tm *tm = localtime(&now); strftime(o, n, "%d %b %H.%M", tm); int polish(void);
    if (polish()) { static const char *const mon[] = {"sty", "lut", "mar", "kwi", "maj", "cze", "lip", "sie", "wrz", "paz", "lis", "gru"}; memcpy(o + 3, mon[tm->tm_mon % 12], 3); }
}
void auto_tick(CPU *R, int mission) {        // in the game's thread, after a picture
    static uint32_t played, turn, tried, slow_t, fast_till; static int n; uint32_t now = now_ms();
    // New 3DS: the clock of the ordinary one is enough, as long as the pictures come
    static int n3 = -1, fast = 1; if (n3 < 0) { bool b = false; APT_CheckNew3DS(&b); n3 = b; }
#ifdef BENCH
    (void)n; (void)fast; (void)slow_t; (void)fast_till; (void)n3; (void)played; (void)turn; (void)tried; (void)mission; return;
#endif
    if (n3) {
        n++; if (now - slow_t >= 2000) { slow_t = now; n = 0; }
        int want = 1; (void)fast_till;      // always fast, until the test version (bench3ds.c) shows what 268 MHz would save
        if (want != fast) { fast = want; osSetSpeedupEnable(fast); fprintf(stderr, "[clock] %s\n", fast ? "804 MHz" : "268 MHz"); }
    }
    uint32_t tn = rd32(GA(0x88571cu));
    if (!mission) { played = 0; turn = tn; return; }
    if (tn != turn) { static uint32_t turn_t; uint32_t k = now - turn_t; turn_t = now; if (tn < turn) played = 0; turn = tn; if (k < 1000) played += k; }      // another game was loaded: from the start
    static int every = 180000; { static int ck; if (!ck) { ck = 1; FILE *f = fopen(DIR3 "/autotest.txt", "r"); if (f) { if (fscanf(f, "%d", &every) != 1) every = 180000; fclose(f); } } }
    if (!g_set[SET_AUTO] || (played < (uint32_t)every && !(save_now && played > 10000)) || now - tried < 2000) return; tried = now;
    int lev = rd8(0x849b73fu);      // counted from 0, as in the names of the files
    if (lev > 24 || panel_space() || panel_flyby() || panel_box(-1, -1) || panel_help() || plat_menu_open() || save_busy() || g_away) return;
    if (heap_left() < 2800u << 10) { fprintf(stderr, "[autosave] not now, %lu KB left\n", (unsigned long)heap_left() >> 10); tried = now + 20000; return; }
    uint64_t t0 = svcGetSystemTick(); if (other_in_slot) { move_other(); other_in_slot = 0; }
    char old[64], *name = (char *)PTR(0x849a3e1u); memcpy(old, name, sizeof old); memset(name, 0, 32); strcpy(name, "AUTO "); save_stamp(name + 5, 24);
    g_autosave = lev + 1; uint32_t ok = guest_call(R, 0x8027220u, 1, SLOT); g_autosave = 0; memcpy(name, old, sizeof old);
    save_now = 0; played = 0; 
    fprintf(stderr, "[autosave] level %d: %lu, the game waited %lu ms\n", lev, (unsigned long)ok, (unsigned long)((svcGetSystemTick() - t0) / 268112));
}
