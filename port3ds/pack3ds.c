// The small files of the game in one. Opening a file takes a real console about 90 ms (it looks through directories of hundreds of
// entries on the card), and the map of the planets opens over a hundred. So every small file that was opened once is also
// put into pack.bin, and comes from there the next time: one read, no search. pack.idx tells where; both may be deleted at any time.
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#define BIN "/3ds/populous/pack.bin"
#define IDX "/3ds/populous/pack.idx"
#define MAGIC 0x314b4150u
#define NE 1200
typedef struct { char name[44]; uint32_t off, len, sum; } Ent;
static Ent *e; static uint32_t n, saved, end; static uint8_t *wait_[NE]; static uint32_t waiting; static Handle bin; static int state; static LightLock lk;      // state 1: in use
uint32_t g_pack[3];     // from the pack, put into it, broken
static uint32_t sum(const uint8_t *p, uint32_t k) { uint32_t s = k; for (uint32_t i = 0; i < k; i++) s = (s << 5 | s >> 27) ^ p[i]; return s; }
static Result open_(Handle *h, const char *p, u32 fl) { return FSUSER_OpenFileDirectly(h, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""), fsMakePath(PATH_ASCII, p), fl, 0); }
static const char *ours(const char *p) {        // data the game only reads
    if (strncasecmp(p, "/3ds/populous/", 14)) return NULL; p += 14;
    return strlen(p) < 44 && (!strncasecmp(p, "data/", 5) || !strncasecmp(p, "levels/", 7) || !strncasecmp(p, "objects/", 8)) ? p : NULL;
}
static void start(void) {
    state = -1; LightLock_Init(&lk); if (!(e = calloc(NE, sizeof *e))) return;
    if (R_FAILED(open_(&bin, BIN, FS_OPEN_READ | FS_OPEN_WRITE | FS_OPEN_CREATE))) return;
    u64 size = 0; FSFILE_GetSize(bin, &size); Handle h; uint32_t head[4]; u32 got = 0;
    if (R_SUCCEEDED(open_(&h, IDX, FS_OPEN_READ))) {
        if (R_SUCCEEDED(FSFILE_Read(h, &got, 0, head, 16)) && got == 16 && head[0] == MAGIC && head[1] <= NE && head[2] <= size &&
            R_SUCCEEDED(FSFILE_Read(h, &got, 16, e, head[1] * sizeof *e)) && got == head[1] * sizeof *e && sum((uint8_t *)e, got) == head[3]) { n = saved = head[1]; end = head[2]; }
        FSFILE_Close(h);
    }
    if (!n) memset(e, 0, NE * sizeof *e);
    state = 1; fprintf(stderr, "[pack] %lu files, %lu KB\n", (unsigned long)n, (unsigned long)end >> 10);
}
void *pack_get(const char *path, uint32_t *len) {        // malloc'd, or NULL
    const char *p = ours(path); if (!p) return NULL;
    if (!state) start(); if (state < 0) return NULL;
    uint8_t *m = NULL; LightLock_Lock(&lk);
    for (uint32_t i = 0; i < n; i++) if (!strcasecmp(e[i].name, p)) {
        if (!(m = malloc(e[i].len + 1))) break;
        if (wait_[i]) memcpy(m, wait_[i], e[i].len);
        else { u32 got = 0; if (R_FAILED(FSFILE_Read(bin, &got, e[i].off, m, e[i].len)) || got != e[i].len || sum(m, got) != e[i].sum) { g_pack[2]++; e[i].name[0] = 0; free(m); m = NULL; break; } }
        *len = e[i].len; g_pack[0]++; break;
    }
    LightLock_Unlock(&lk); return m;
}
void pack_put(const char *path, const void *data, uint32_t len) {
    const char *p = ours(path); if (!p || state <= 0 || !len || len > 65536) return;
    LightLock_Lock(&lk);
    if (n < NE && waiting + len <= 1024 * 1024 && (wait_[n] = malloc(len))) {
        memcpy(wait_[n], data, len); strcpy(e[n].name, p); e[n].off = end; e[n].len = len; e[n].sum = sum(data, len); end += len; n++; waiting += len; g_pack[1]++;
    }
    LightLock_Unlock(&lk);
}
void pack_drop(const char *path) {      // the game writes this one itself
    const char *p = ours(path); if (!p || state <= 0) return;
    LightLock_Lock(&lk); for (uint32_t i = 0; i < n; i++) if (!strcasecmp(e[i].name, p)) { e[i].name[0] = 0; if (i < saved) saved = i; } LightLock_Unlock(&lk);
}
void pack_save(void) {                  // by the log's thread, in a quiet moment, and at the end: first the data, then the list
    if (state <= 0 || saved == n) return;
    static uint32_t before; if (before != n) { before = n; return; }      // files are still coming
    LightLock_Lock(&lk); int ok = 1;
    for (uint32_t i = 0; i < n && ok; i++) if (wait_[i]) { u32 got = 0; ok = R_SUCCEEDED(FSFILE_Write(bin, &got, e[i].off, wait_[i], e[i].len, 0)) && got == e[i].len; }
    if (ok) ok = R_SUCCEEDED(FSFILE_Flush(bin));
    Handle h; uint32_t head[4] = {MAGIC, n, end, sum((uint8_t *)e, n * sizeof *e)}; u32 got;
    if (ok && R_SUCCEEDED(open_(&h, IDX, FS_OPEN_WRITE | FS_OPEN_CREATE))) {
        FSFILE_SetSize(h, 16 + n * sizeof *e); FSFILE_Write(h, &got, 16, e, n * sizeof *e, 0); FSFILE_Write(h, &got, 0, head, 16, FS_WRITE_FLUSH); FSFILE_Close(h);
        for (uint32_t i = 0; i < n; i++) if (wait_[i]) { free(wait_[i]); wait_[i] = NULL; } waiting = 0; saved = n;
        fprintf(stderr, "[pack] saved: %lu files, %lu KB\n", (unsigned long)n, (unsigned long)end >> 10);
    } else state = -1;
    LightLock_Unlock(&lk);
}
