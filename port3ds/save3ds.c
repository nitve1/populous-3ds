// Saved games go to the card behind the game's back. An ordinary 3DS stood still for 19 s when two were made one after the other (2026-12-27):
// 860 KB, and the card has to find room for them. So the game writes into memory, and a thread of its own brings it out: first to
// save.tmp, which then takes the place of the old file, so that a console switched off meanwhile still has the old one.
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#define NJ 8
#define TMP "/3ds/populous/save.tmp"
static struct { char path[128]; uint8_t *buf; uint32_t len, seq; int state; } job[NJ];      // state 1: waits, 2: on its way
static LightLock lk = 1; static LightSemaphore go; static int started; static uint32_t seq;
volatile int g_save_stale, g_save_failed;      // the list of the folder is out of date; ms of the last failure
void gil_lock(void), gil_unlock(void); uint32_t now_ms(void);
#ifdef SLOWTEST
void slow_card(void);
#else
#define slow_card() ((void)0)
#endif
static int out(const char *p, const uint8_t *b, uint32_t n) {
    FILE *f = fopen(p, "wb"); if (!f) return 0; int ok = 1; setvbuf(f, NULL, _IONBF, 0);
    for (uint32_t i = 0; i < n && ok; i += 32768) { uint32_t k = n - i < 32768 ? n - i : 32768; slow_card(); ok = fwrite(b + i, 1, k, f) == k; }      // in pieces: the sounds read between them
    if (fclose(f)) ok = 0; return ok;
}
static void writer(void *a) {
    (void)a;
    for (;;) {
        LightSemaphore_Acquire(&go, 1); LightLock_Lock(&lk); int j = -1; for (int i = 0; i < NJ; i++) if (job[i].state == 1 && (j < 0 || job[i].seq < job[j].seq)) j = i; if (j >= 0) job[j].state = 2; LightLock_Unlock(&lk); if (j < 0) continue;
        uint32_t t = now_ms(); int ok = out(TMP, job[j].buf, job[j].len); if (ok) { remove(job[j].path); ok = !rename(TMP, job[j].path); }
        if (!ok) { ok = out(job[j].path, job[j].buf, job[j].len); if (!ok) g_save_failed = (int)(now_ms() | 1); }
        fprintf(stderr, "[save] %s: %lu bytes %s, %lu ms\n", job[j].path, (unsigned long)job[j].len, ok ? "written" : "NOT WRITTEN", (unsigned long)(now_ms() - t));
        LightLock_Lock(&lk); g_save_stale = 1; free(job[j].buf); job[j].buf = NULL; job[j].state = 0; LightLock_Unlock(&lk);
    }
}
static int find(const char *p) { int k = -1; for (int i = 0; i < NJ; i++) if (job[i].state && !strcasecmp(job[i].path, p) && (k < 0 || job[i].seq > job[k].seq)) k = i; return k; }      // the newest
int save_busy(void) { for (int i = 0; i < NJ; i++) if (job[i].state) return 1; return 0; }
void save_flush(int most_ms) { for (int t = 0; save_busy() && t < most_ms; t += 10) svcSleepThread(10000000); }
void save_wait(void) { if (!save_busy()) return; gil_unlock(); save_flush(60000); gil_lock(); }
static int waits(const char *p) { LightLock_Lock(&lk); int k = find(p); LightLock_Unlock(&lk); return k >= 0; }
void save_wait_for(const char *p) { if (!save_busy() || !waits(p)) return; gil_unlock(); for (int t = 0; waits(p) && t < 60000; t += 10) svcSleepThread(10000000); gil_lock(); }
int save_is(const char *p) { return strlen(p) < 128 && !strncasecmp(p, "/3ds/populous/save/savgam", 25); }
int save_size(const char *p, uint32_t *n) { if (!save_busy()) return 0; LightLock_Lock(&lk); int k = find(p); if (k >= 0) *n = job[k].len; LightLock_Unlock(&lk); return k >= 0; }
uint8_t *save_get(const char *p, uint32_t *n) {
    if (!save_busy()) return NULL; LightLock_Lock(&lk); int k = find(p); uint8_t *m = NULL; if (k >= 0 && (m = malloc(job[k].len + 1))) { memcpy(m, job[k].buf, job[k].len); *n = job[k].len; } LightLock_Unlock(&lk);
    if (k >= 0 && !m) save_wait(); return m;
}
int save_name(int i, char *o) { LightLock_Lock(&lk); int r = i < NJ && job[i].state; if (r) strcpy(o, job[i].path); LightLock_Unlock(&lk); return r; }
int save_later(const char *p, uint8_t *b, uint32_t n) {      // b is ours from here on
    void auto_saved_by_hand(const char *p); auto_saved_by_hand(p);
    if (!started) { started = 1; LightSemaphore_Init(&go, 0, 1000); if (!threadCreate(writer, NULL, 16384, 0x32, -2, true)) started = -1; }
    if (started < 0) { int ok = out(p, b, n); free(b); g_save_stale = 1; if (!ok) g_save_failed = (int)(now_ms() | 1); return ok; }
    for (;;) {
        LightLock_Lock(&lk); int k = find(p), j = k >= 0 && job[k].state == 1 ? k : -1; for (int i = 0; i < NJ && j < 0; i++) if (!job[i].state) j = i;
        if (j >= 0) { int again = job[j].state == 1; if (again) free(job[j].buf); strcpy(job[j].path, p); job[j].buf = b; job[j].len = n; if (!again) { job[j].seq = ++seq; job[j].state = 1; } LightLock_Unlock(&lk); if (!again) LightSemaphore_Release(&go, 1); return 1; }
        LightLock_Unlock(&lk); save_wait();
    }
}
