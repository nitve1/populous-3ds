// The log. On a real console every small write to the card takes 30 to 80 ms (an emulator needs none), so nothing of the game may
// write there: stderr goes to memory, a thread of its own brings it to the card every few seconds.
#include <3ds.h>
#include <stdio.h>
#include <string.h>
#include <sys/iosupport.h>
#define SIZE 65536u
static char ring[SIZE]; static volatile uint32_t head, tail; static LightLock lk, file_lk; static Handle file; static u64 at; static int on; static volatile int stop;
static ssize_t w(struct _reent *r, void *fd, const char *p, size_t n) {
    (void)r; (void)fd; LightLock_Lock(&lk);
    for (size_t i = 0; i < n; i++) { if (head - tail >= SIZE) break; ring[head % SIZE] = p[i]; head++; }      // full: the rest is lost, the game goes on
    LightLock_Unlock(&lk); return (ssize_t)n;
}
static int op(struct _reent *r, void *fs, const char *p, int fl, int m) { (void)r; (void)fs; (void)p; (void)fl; (void)m; return 0; }
static int cl(struct _reent *r, void *fd) { (void)r; (void)fd; return 0; }
static const devoptab_t dev = {.name = "log", .open_r = op, .close_r = cl, .write_r = w};
void log_sync(void) {                        // everything up to now is on the card afterwards
    if (!on) return;
    LightLock_Lock(&file_lk);
    while (tail != head) {
        uint32_t t = tail, n = head - t, k = SIZE - t % SIZE; if (n > k) n = k; u32 got = 0;
        if (R_FAILED(FSFILE_Write(file, &got, at, ring + t % SIZE, n, FS_WRITE_FLUSH)) || !got) break;
        at += got; tail = t + got;
    }
    LightLock_Unlock(&file_lk);
}
// The black box (frame_rec in plat3ds.c): 64 KB of memory, half a minute of pictures. frames.bin holds up to 12 MB, about an hour
#define FSIZE 65536u
static char fring[FSIZE] __attribute__((aligned(32))); static volatile uint32_t fhead, ftail; static Handle ffile; static u64 fat; static int fon;
void frames_put(const void *p, uint32_t n) { if (!fon || fhead - ftail > FSIZE - n) return; memcpy(fring + fhead % FSIZE, p, n); __sync_synchronize(); fhead += n; }
static void frames_sync(void) {
    if (fon && fat < 12u << 20) while (ftail != fhead) {
        uint32_t t = ftail, n = fhead - t, k = FSIZE - t % FSIZE; if (n > k) n = k; u32 got = 0;
        if (R_FAILED(FSFILE_Write(ffile, &got, fat, fring + t % FSIZE, n, 0)) || !got) { fon = 0; break; }
        fat += got; ftail = t + got;
    }
}
void pack_save(void); volatile int g_away;      // the HOME menu is open
static void writer(void *a) {
    (void)a; for (int i = 0; i < 20 && !stop; i++) { svcSleepThread(1000000000); if (!stop) log_sync(); }      // the start in small steps: if it hangs, the log tells where
    while (!stop) { for (int i = 0; i < 50 && !stop; i++) svcSleepThread(100000000); if (!stop) { log_sync(); if (!g_away) frames_sync(); } if (!stop && !g_away) { void bat_tick(void); bat_tick(); pack_save(); } } }
void log_memory(const char *p[2], size_t n[2]) {      // the last 64 KB, in order
    uint32_t h = head, k = h % SIZE; if (h <= SIZE) { p[0] = ring; n[0] = h; p[1] = ring; n[1] = 0; } else { p[0] = ring + k; n[0] = SIZE - k; p[1] = ring; n[1] = k; }
}
void log_open(const char *path) {
    LightLock_Init(&lk); LightLock_Init(&file_lk);
    char old[64]; snprintf(old, sizeof old, "%.*s_before.txt", (int)(strlen(path) - 4), path); remove(old); rename(path, old);      // the end of the last game: how far leaving it got
    if (R_FAILED(FSUSER_OpenFileDirectly(&file, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""), fsMakePath(PATH_ASCII, path), FS_OPEN_WRITE | FS_OPEN_CREATE, 0))) return;
    on = 1; AddDevice(&dev); freopen("log:/log", "w", stderr); setvbuf(stderr, NULL, _IOLBF, 1024);
#ifdef BENCH
    return threadCreate(writer, NULL, 8192, 0x3E, -2, true), (void)0;      // the player's own frames.bin stays
#endif
    remove("/3ds/populous/frames_before.bin"); rename("/3ds/populous/frames.bin", "/3ds/populous/frames_before.bin");
    if (R_SUCCEEDED(FSUSER_OpenFileDirectly(&ffile, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""), fsMakePath(PATH_ASCII, "/3ds/populous/frames.bin"), FS_OPEN_WRITE | FS_OPEN_CREATE, 0))) fon = 1;
    threadCreate(writer, NULL, 8192, 0x3E, -2, true);
}
void log_close(void) { fflush(stderr); log_sync(); frames_sync(); stop = 1; if (fon) { fon = 0; FSFILE_Close(ffile); } if (on) { on = 0; FSFILE_Close(file); } }
// slow.txt on the card: an emulator has no slow card, no slow second core and no slow pictures, so what goes wrong only between two threads
// at a console's pace never happens there. With the file everything takes about as long as on an ordinary 3DS, and never twice the same.
#include <unistd.h>
unsigned slow_pc = 100;      // the number in slow.txt: percent, so that two pictures can be made to wait for the second core
int slow_on(void) { static int on_ = -1; if (on_ < 0) { FILE *f = fopen("/3ds/populous/slow.txt", "r"); if (f) { if (fscanf(f, "%u", &slow_pc) != 1) slow_pc = 100; fclose(f); fprintf(stderr, "[slow] as slow as a console, %u %%\n", slow_pc); } on_ = f != NULL; } return on_; }
void slow(uint32_t us) {       // half to one and a half times as long
    if (!slow_on()) return; us = us * slow_pc / 100; static uint32_t r = 12345; r = r * 1664525u + 1013904223u; us = us / 2 + (r >> 8) % (us + 1); svcSleepThread((s64)us * 1000);
}
