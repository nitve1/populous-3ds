// Names present in recently used directories, so that looking for a missing file costs no SD card access.
// (At startup the game probes several hundred level files that do not exist.)
#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <3ds.h>

typedef struct { uint32_t h, size; } Ent;    // size: ~0 for a directory
typedef struct { char path[256]; Ent *h; int n; uint32_t used; } Dir;
static Dir dirs[16];
static uint32_t tick;

static uint32_t hash(const char *s) {   // case-insensitive FNV-1a
    uint32_t h = 2166136261u;
    for (; *s; s++) h = (h ^ (uint32_t)tolower((unsigned char)*s)) * 16777619u;
    return h;
}
static int cmp(const void *a, const void *b) { uint32_t x = ((const Ent *)a)->h, y = ((const Ent *)b)->h; return x < y ? -1 : x > y; }

void dircache_drop(void) { for (int i = 0; i < 16; i++) { free(dirs[i].h); dirs[i].h = NULL; dirs[i].path[0] = 0; } }

// 0: certainly absent, 1: size (~0: a directory) is known, 2: ask the card
int save_size(const char *p, uint32_t *n); extern volatile int g_save_stale;      // save3ds.c: written, but not yet on the card
int dircache_find(const char *path, uint32_t *size) {
    if (g_save_stale) { g_save_stale = 0; for (int i = 0; i < 16; i++) { size_t l = strlen(dirs[i].path); if (l > 5 && !strcasecmp(dirs[i].path + l - 5, "/save")) { free(dirs[i].h); dirs[i].h = NULL; dirs[i].path[0] = 0; } } }
    if (save_size(path, size)) return 1;
    const char *sl = strrchr(path, '/');
    if (!sl || sl == path || !sl[1] || sl - path >= 255) return 2;
    size_t dl = (size_t)(sl - path);
    Dir *d = NULL, *old = &dirs[0];
    for (int i = 0; i < 16 && !d; i++) {
        if (dirs[i].h && !strncasecmp(dirs[i].path, path, dl) && !dirs[i].path[dl]) d = &dirs[i];
        if (dirs[i].used < old->used) old = &dirs[i];
    }
    if (!d) {
        d = old;
        free(d->h); d->h = NULL; d->n = 0;
        memcpy(d->path, path, dl); d->path[dl] = 0;
        DIR *dp = opendir(d->path);
        if (!dp) { d->path[0] = 0; return 2; }
        int cap = 64;
        d->h = malloc(cap * sizeof *d->h);
        struct dirent *e;
        while (d->h && (e = readdir(dp))) {
            if (d->n == cap) {
                cap *= 2;
                Ent *n = realloc(d->h, cap * sizeof *n);
                if (!n) { free(d->h); d->h = NULL; break; }
                d->h = n;
            }
            archive_dir_t *a = dp->dirData->dirStruct; const FS_DirectoryEntry *x = &a->entry_data[a->index];   // the listing already has the size
            d->h[d->n].h = hash(e->d_name); d->h[d->n++].size = x->attributes & FS_ATTRIBUTE_DIRECTORY ? ~0u : (uint32_t)x->fileSize;
        }
        closedir(dp);
        if (!d->h) { d->path[0] = 0; return 2; }
        qsort(d->h, (size_t)d->n, sizeof *d->h, cmp);
    }
    d->used = ++tick;
    Ent k = {hash(sl + 1), 0}, *e = bsearch(&k, d->h, (size_t)d->n, sizeof k, cmp);
    if (!e) return 0;
    if ((e > d->h && e[-1].h == k.h) || (e < d->h + d->n - 1 && e[1].h == k.h)) return 2;   // two names, one number
    *size = e->size; return 1;
}
int dircache_maybe(const char *path) { uint32_t n; return dircache_find(path, &n) != 0; }
