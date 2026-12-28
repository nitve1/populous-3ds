// Win32 files on top of POSIX. "C:\Populous\..." paths point at the game folder.
#include "handles.h"
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <fnmatch.h>
#include <sys/stat.h>
#include <errno.h>
#include <ctype.h>
#include <glob.h>

char g_root[1024];
char g_save[1024];
static char g_cwd[512] = "C:\\Populous";

// resolves component by component, case-insensitively
static void ci_resolve(char *p) {
#ifdef __3DS__
    return;   // the SD card is case-insensitive
#endif
    struct stat st;
    if (stat(p, &st) == 0) return;
    char out[2048] = "";
    char tmp[2048]; strncpy(tmp, p, sizeof tmp - 1); tmp[sizeof tmp - 1] = 0;
    char *save = NULL;
    int abs = tmp[0] == '/';
    if (abs) strcpy(out, "");
    for (char *c = strtok_r(tmp, "/", &save); c; c = strtok_r(NULL, "/", &save)) {
        char cand[2048];
        snprintf(cand, sizeof cand, "%s/%s", out, c);
        if (stat(cand, &st) != 0) {
            DIR *d = opendir(out[0] ? out : "/");
            if (d) {
                struct dirent *e;
                while ((e = readdir(d))) if (!strcasecmp(e->d_name, c)) { snprintf(cand, sizeof cand, "%s/%s", out, e->d_name); break; }
                closedir(d);
            }
        }
        strcpy(out, cand);
    }
    strcpy(p, out);
}

#ifdef __3DS__
int dircache_maybe(const char *path);
int dircache_find(const char *path, uint32_t *size);
static int quick_stat(const char *p, struct stat *st) {   // without the card, if the directory was read before
    uint32_t n; int k = dircache_find(p, &n); if (!k) { errno = ENOENT; return -1; }
    if (k == 2) return stat(p, st);
    memset(st, 0, sizeof *st); st->st_mode = n == ~0u ? S_IFDIR : S_IFREG; st->st_size = n == ~0u ? 0 : (off_t)n; return 0;
}
static int wrote;
void dircache_drop(void);
#else
#define quick_stat stat
static int wrote;
#define dircache_maybe(p) 1
#define dircache_drop() ((void)0)
#endif
const char *path_map(const char *w, char *out, size_t n) {
    char full[1024];
    if (isalpha((unsigned char)w[0]) && w[1] == ':') snprintf(full, sizeof full, "%s", w);
    else if (w[0] == '\\' || w[0] == '/') snprintf(full, sizeof full, "C:%s", w);
    else snprintf(full, sizeof full, "%s\\%s", g_cwd, w);
    // normalizes separators and strips "C:" + the "\Populous" prefix
    for (char *c = full; *c; c++) if (*c == '/') *c = '\\';
    const char *rest = full + 2;
    if (!strncasecmp(rest, "\\Populous", 9) && (rest[9] == '\\' || rest[9] == 0)) rest += 9;
    else if (!strncasecmp(rest, "\\POP3.CD", 8) && (rest[8] == '\\' || rest[8] == 0)) rest += 8;
    char buf[1024];
    snprintf(buf, sizeof buf, "%s%s", g_root, rest);
    for (char *c = buf; *c; c++) if (*c == '\\') *c = '/';
    // collapses "//" and "/./"
    char *s = buf, *d = buf;
    while (*s) {
        if (s[0] == '/' && s[1] == '/') { s++; continue; }
        if (s[0] == '/' && s[1] == '.' && (s[2] == '/' || s[2] == 0)) { s += 2; continue; }
        *d++ = *s++;
    }
    *d = 0;
#ifdef BENCH      // the test version has saved games of its own
    { size_t r = strlen(g_root); if (!strncasecmp(buf + r, "/SAVE", 5) && (buf[r + 5] == '/' || !buf[r + 5])) { char rest_[900]; snprintf(rest_, sizeof rest_, "%s", buf + r + 5); snprintf(buf + r, sizeof buf - r, "/BENCH%s", rest_); } }
#endif
    ci_resolve(buf);
    snprintf(out, n, "%s", buf);
    return out;
}


#ifdef __3DS__   // filetrace.txt on the card: every opened file with the time since the one before
static void ftrace(const char *p, const char *what) {
    static int on = -1; static uint32_t last; if (on < 0) on = access("/3ds/populous/filetrace.txt", F_OK) == 0;
    if (on) { uint32_t n = now_ms(); fprintf(stderr, "[file +%lu] %s %s\n", (unsigned long)(n - last), what, p); last = n; }
}
#else
#define ftrace(p, w)
#endif
#ifdef __3DS__
void slow(uint32_t us);
#endif
uint64_t mach_absolute_time(void);
uint32_t g_io[5];      // for the statistics: reads, their us, bytes, us to open, files opened
#ifdef __3DS__
#define SLOW_OPEN slow(60000)
#else
#define SLOW_OPEN ((void)0)
#endif
// A console opens only 15 files at once for a program, and the game keeps a dozen open all the time (fonts, sprites, sounds). When it
// was one too many, the background of the menu, the texts of a language or a saved game did not open. So of the files the game
// only reads no more than KEEP stay open; the others are closed, with their place noted, and opened again when they are read.
#ifdef __3DS__
uint32_t g_reopen;
void park(int keep) {
    for (;;) {
        Handle *old = NULL; int n = 0;
        for (uint32_t h = 0x1000; h < 0x1000 + MAXH * 4; h += 4) { Handle *x = handle_get(h); if (!x || x->type != H_FILE || !x->ro || x->fd < 0) continue; n++; if (!old || x->used < old->used) old = x; }
        if (n <= keep || !old) return;
        old->at = lseek(old->fd, 0, SEEK_CUR); close(old->fd); old->fd = -1; old->parked = 1;
    }
}
static uint32_t file_clock;
void live(Handle *x) {
    if (!x || x->type != H_FILE) return; x->used = ++file_clock; if (!x->parked) return;
    park(KEEP - 1); int fd = open(x->path, O_RDONLY); if (fd < 0) { park(0); fd = open(x->path, O_RDONLY); }
    if (fd < 0) { fprintf(stderr, "[file] NOT OPENED again: %s\n", x->path); return; }
    lseek(fd, x->at, SEEK_SET); x->fd = fd; x->parked = 0; if (g_reopen++ < 60) fprintf(stderr, "[file] again: %s\n", x->path);
}
#endif
SHIM(CreateFileA, 7) {
    const char *name = gstr(ARG(0));
    uint32_t access = ARG(1), disp = ARG(4);
    char p[1024]; path_map(name, p, sizeof p);
    int fl = 0;
    if ((access & 0xC0000000) == 0xC0000000) fl = O_RDWR;
    else if (access & 0x40000000) fl = O_WRONLY;
    else fl = O_RDONLY;
    switch (disp) {
    case 1: fl |= O_CREAT | O_EXCL; break;   // CREATE_NEW
    case 2: fl |= O_CREAT | O_TRUNC; break;  // CREATE_ALWAYS
    case 3: break;                           // OPEN_EXISTING
    case 4: fl |= O_CREAT; break;            // OPEN_ALWAYS
    case 5: fl |= O_TRUNC; break;            // TRUNCATE_EXISTING
    }
#ifdef __3DS__
    if (save_is(p)) {      // a saved game: into memory, the card gets it when the game goes on
        uint32_t len = 0; uint8_t *m = NULL;
        if ((fl & O_TRUNC) && (fl & O_CREAT)) { uint32_t h = handle_new(H_FILE); Handle *x = handle_get(h); x->fd = -1; x->mem = NULL; x->len = x->pos = 0; x->wr = 1; x->path = strdup(p); set_last_error(R, 0); return h; }
        if (fl == O_RDONLY && (m = save_get(p, &len))) { uint32_t h = handle_new(H_FILE); Handle *x = handle_get(h); x->fd = -1; x->mem = m; x->len = len; x->pos = 0; x->path = strdup(p); set_last_error(R, 0); return h; }
        if (fl != O_RDONLY) { fprintf(stderr, "[save] %s opened with %x\n", p, fl); save_wait(); }
    }
#endif
    if (fl & O_CREAT) dircache_drop();
    int fd = -1;
    errno = ENOENT;
    ftrace(p, "open");
#ifdef __3DS__
    void *pack_get(const char *, uint32_t *); void pack_put(const char *, const void *, uint32_t), pack_drop(const char *);
    if (fl != O_RDONLY) pack_drop(p);
    else if (dircache_maybe(p)) {
        uint32_t len = 0; uint64_t t0 = mach_absolute_time(); uint8_t *m = pack_get(p, &len);
        g_io[1] += (uint32_t)((mach_absolute_time() - t0) / 1000);
        if (m) { g_io[0]++; g_io[2] += len; uint32_t h = handle_new(H_FILE); Handle *x = handle_get(h); x->fd = -1; x->mem = m; x->len = len; x->pos = 0; x->path = strdup(p); set_last_error(R, 0); return h; }
    }
#endif
    if ((fl & O_CREAT) || dircache_maybe(p)) { uint64_t t0 = mach_absolute_time(); SLOW_OPEN; if (fl != O_RDONLY) fprintf(stderr, "[write] open %s\n", p); 
#ifdef __3DS__
        park(KEEP - 1);
#endif
        fd = open(p, fl, 0644);
#ifdef __3DS__
        if (fd < 0 && errno != ENOENT && errno != EEXIST) { park(0); fd = open(p, fl, 0644); }
#endif
        g_io[4]++; g_io[3] += (uint32_t)((mach_absolute_time() - t0) / 1000); }
#ifdef __3DS__
    if (fd < 0 && ((fl & O_CREAT) || dircache_maybe(p))) { int e = errno; static int said; if (said++ < 40) { fprintf(stderr, "[file] NOT OPENED %s: %s (%d), flags %x\n", p, strerror(e), e, fl); void sys_report(void); sys_report(); } errno = e; }
#endif
    if (fd < 0) {
        LOG("CreateFileA(%s -> %s) failed: %s", name, p, strerror(errno));
        set_last_error(R, errno == ENOENT ? 2 : errno == EEXIST ? 80 : 5);
        return 0xffffffff;
    }
    struct stat st; if (fl != O_RDONLY || quick_stat(p, &st) != 0) fstat(fd, &st);
    if (S_ISDIR(st.st_mode)) { close(fd); set_last_error(R, 5); return 0xffffffff; }
    uint32_t h = handle_new(H_FILE);
    Handle *x = handle_get(h);
    x->fd = fd; x->path = strdup(p); x->ro = fl == O_RDONLY; live(x);
#ifdef __3DS__
    if (fl == O_RDONLY && st.st_size > 0 && st.st_size <= 65536 && (x->mem = malloc((size_t)st.st_size))) {     // small: read at once, for the pack as well
        uint64_t t0 = mach_absolute_time(); ssize_t r = read(fd, x->mem, (size_t)st.st_size); g_io[0]++; g_io[1] += (uint32_t)((mach_absolute_time() - t0) / 1000);
        if (r == (ssize_t)st.st_size) { x->len = (uint32_t)r; x->pos = 0; g_io[2] += x->len; close(fd); x->fd = -1; pack_put(p, x->mem, x->len); }
        else { free(x->mem); x->mem = NULL; lseek(fd, 0, SEEK_SET); }
    }
#endif
    LOG("CreateFileA(%s) -> %x", name, h);
    set_last_error(R, 0);
    return h;
}
SHIM(ReadFile, 5) {
    Handle *x = handle_get(ARG(0));
    uint32_t buf = ARG(1), n = ARG(2), pread_ = ARG(3);
    if (x && x->mem) { uint32_t k = x->pos < x->len ? x->len - x->pos : 0; if (k > n) k = n; memcpy(PTR(buf), x->mem + x->pos, k); x->pos += k; if (pread_) wr32(pread_, k); return 1; }
    live(x); if (!x || x->fd < 0) { if (pread_) wr32(pread_, 0); return 0; }
    uint64_t t0 = mach_absolute_time(); ssize_t r = read(x->fd, PTR(buf), n);
    g_io[0]++; g_io[1] += (uint32_t)((mach_absolute_time() - t0) / 1000); if (r > 0) g_io[2] += (uint32_t)r;
    if (pread_) wr32(pread_, r < 0 ? 0 : (uint32_t)r);
    return r >= 0;
}
#ifdef __3DS__
void slow(uint32_t us);
#else
#define slow(x) ((void)0)
#endif
uint32_t g_wr[4];      // writes, their us, bytes, seeks
SHIM(WriteFile, 5) {
    uint32_t h = ARG(0), buf = ARG(1), n = ARG(2), pw = ARG(3);
    if (h >= 0xf000) { fwrite(PTR(buf), 1, n, stderr); if (pw) wr32(pw, n); return 1; }
    Handle *x = handle_get(h);
#ifdef __3DS__
    if (x && x->wr) {
        uint32_t end = x->pos + n;
        if (end > x->len) { uint8_t *m = realloc(x->mem, end); if (!m) { save_wait(); m = realloc(x->mem, end); } if (!m) { fprintf(stderr, "[save] no memory for %lu bytes\n", (unsigned long)end); if (pw) wr32(pw, 0); return 0; } if (x->pos > x->len) memset(m + x->len, 0, x->pos - x->len); x->mem = m; x->len = end; }
        memcpy(x->mem + x->pos, PTR(buf), n); x->pos = end; if (pw) wr32(pw, n); return 1;
    }
#endif
    if (!x || x->fd < 0) return 0;
    wrote = 1; uint64_t t0 = mach_absolute_time(); slow(40000 + n / 2); fprintf(stderr, "[write] %lu bytes to %s\n", (unsigned long)n, x->path ? x->path : "?"); ssize_t r = write(x->fd, PTR(buf), n); g_wr[0]++; g_wr[1] += (uint32_t)((mach_absolute_time() - t0) / 1000); g_wr[2] += n;
    if (pw) wr32(pw, r < 0 ? 0 : (uint32_t)r);
    return r >= 0;
}
SHIM(SetFilePointer, 4) {
    Handle *x = handle_get(ARG(0));
    if (!x) return 0xffffffff;
    int64_t off = (int32_t)ARG(1);
    if (ARG(2)) off = (int64_t)(((uint64_t)rd32(ARG(2)) << 32) | ARG(1));
    int wh = ARG(3) == 0 ? SEEK_SET : ARG(3) == 1 ? SEEK_CUR : SEEK_END;
    if (x->mem || x->wr) { off += wh == SEEK_SET ? 0 : wh == SEEK_CUR ? x->pos : x->len; if (off < 0) return 0xffffffff; x->pos = (uint32_t)off; if (ARG(2)) wr32(ARG(2), 0); return x->pos; }
    live(x); g_wr[3]++; off_t r = lseek(x->fd, off, wh);
    if (r < 0) return 0xffffffff;
    if (ARG(2)) wr32(ARG(2), (uint32_t)(r >> 32));
    return (uint32_t)r;
}
SHIM(GetFileSize, 2) {
    Handle *x = handle_get(ARG(0));
    if (!x) return 0xffffffff;
    if (x->mem || x->wr) { if (ARG(1)) wr32(ARG(1), 0); return x->len; }
    live(x); struct stat st; fstat(x->fd, &st);
    if (ARG(1)) wr32(ARG(1), 0);
    return (uint32_t)st.st_size;
}
SHIM(FlushFileBuffers, 1) { return 1; }
#ifdef __3DS__
#define SAVED_AT(p) save_wait_for(p)      // only when that very file is still on its way
#else
#define SAVED_AT(p) ((void)0)
#endif
SHIM(SetEndOfFile, 1) {
    wrote = 1;
    Handle *x = handle_get(ARG(0));
    if (!x) return 0;
    if (x->wr) { if (x->pos < x->len) x->len = x->pos; return 1; }
    off_t pos = lseek(x->fd, 0, SEEK_CUR);
    return ftruncate(x->fd, pos) == 0;
}
SHIM(DeleteFileA, 1) { char p[1024]; path_map(gstr(ARG(0)), p, sizeof p);
#ifdef __3DS__
    int auto_keep(const char *p); if (save_is(p) && auto_keep(p)) return 1;      // it is replaced in a moment, and until then the one before stays
#endif
    SAVED_AT(p); dircache_drop(); return unlink(p) == 0; }
SHIM(MoveFileA, 2) {
    char a[1024], b[1024]; path_map(gstr(ARG(0)), a, sizeof a); path_map(gstr(ARG(1)), b, sizeof b);
    SAVED_AT(a); SAVED_AT(b); dircache_drop(); return rename(a, b) == 0;
}
SHIM(CopyFileA, 3) {
    char a[1024], b[1024]; path_map(gstr(ARG(0)), a, sizeof a); path_map(gstr(ARG(1)), b, sizeof b);
#ifdef __3DS__
    // the game writes savgam00 and has it copied to the place chosen: from memory to memory, or the picture stood still for 4 s
    if (save_is(b)) {
        extern volatile int g_autosave; uint32_t n = 0; if (ARG(2) && !g_autosave && (save_size(b, &n) || access(b, F_OK) == 0)) return 0;
        uint8_t *m = save_get(a, &n); if (m) return save_later(b, m, n);
    }
#endif
    SAVED_AT(a); SAVED_AT(b); if (ARG(2) && access(b, F_OK) == 0) return 0;
    FILE *fi = fopen(a, "rb"); if (!fi) return 0;
    dircache_drop();
    FILE *fo = fopen(b, "wb"); if (!fo) { fclose(fi); return 0; }
    char buf[65536]; size_t k;
    while ((k = fread(buf, 1, sizeof buf, fi)) > 0) fwrite(buf, 1, k, fo);
    fclose(fi); fclose(fo);
    return 1;
}
SHIM(CreateDirectoryA, 2) { char p[1024]; path_map(gstr(ARG(0)), p, sizeof p); dircache_drop(); return mkdir(p, 0755) == 0; }
SHIM(RemoveDirectoryA, 1) { char p[1024]; path_map(gstr(ARG(0)), p, sizeof p); dircache_drop(); return rmdir(p) == 0; }
SHIM(GetFileAttributesA, 1) {
    char p[1024]; path_map(gstr(ARG(0)), p, sizeof p);
    struct stat st;
    if (quick_stat(p, &st) != 0) { set_last_error(R, 2); LOG("GetFileAttributesA(%s): does not exist", gstr(ARG(0))); return 0xffffffff; }
    return S_ISDIR(st.st_mode) ? 0x10 : 0x80;
}
SHIM(SetFileAttributesA, 2) { return 1; }
SHIM(GetFullPathNameA, 4) {
    const char *n = gstr(ARG(0));
    char full[1024];
    if (isalpha((unsigned char)n[0]) && n[1] == ':') snprintf(full, sizeof full, "%s", n);
    else snprintf(full, sizeof full, "%s\\%s", g_cwd, n);
    uint32_t len = (uint32_t)strlen(full);
    if (ARG(1) <= len) return len + 1;
    strcpy(gstr(ARG(2)), full);
    if (ARG(3)) { char *s = strrchr(gstr(ARG(2)), '\\'); wr32(ARG(3), s ? ARG(2) + (uint32_t)(s - gstr(ARG(2))) + 1 : 0); }
    return len;
}
SHIM(GetCurrentDirectoryA, 2) {
    uint32_t len = (uint32_t)strlen(g_cwd);
    if (ARG(0) <= len) return len + 1;
    strcpy(gstr(ARG(1)), g_cwd);
    return len;
}
SHIM(SetCurrentDirectoryA, 1) {
    const char *n = gstr(ARG(0));
    if (isalpha((unsigned char)n[0]) && n[1] == ':') snprintf(g_cwd, sizeof g_cwd, "%s", n);
    else { char t[512]; snprintf(t, sizeof t, "%s\\%s", g_cwd, n); strcpy(g_cwd, t); }
    size_t l = strlen(g_cwd); if (l > 3 && g_cwd[l - 1] == '\\') g_cwd[l - 1] = 0;
    LOG("SetCurrentDirectoryA(%s)", g_cwd);
    return 1;
}
SHIM(GetDriveTypeA, 1) {
    const char *n = ARG(0) ? gstr(ARG(0)) : "C:\\";
    return (toupper((unsigned char)n[0]) == 'D') ? 5 : 3;   // D: = CD-ROM, everything else fixed disk
}
SHIM(GetLogicalDriveStringsA, 2) {
    static const char s[] = "C:\\\0D:\\\0";
    if (ARG(0) < sizeof s) return sizeof s;
    memcpy(PTR(ARG(1)), s, sizeof s);
    return sizeof s - 1;
}
SHIM(GetLogicalDrives, 0) { return 0xc; }
SHIM(GetVolumeInformationA, 8) {
    if (ARG(1)) strncpy(gstr(ARG(1)), "POPTB", ARG(2));
    if (ARG(3)) wr32(ARG(3), 0x12345678);
    if (ARG(4)) wr32(ARG(4), 255);
    if (ARG(5)) wr32(ARG(5), 0);
    if (ARG(6)) strncpy(gstr(ARG(6)), "CDFS", ARG(7));
    return 1;
}

// ---- FindFirstFile ----
typedef struct { glob_t g; size_t i; } Find;
static void fill_find(uint32_t p, const char *path) {
    memset(PTR(p), 0, 320);
    struct stat st; quick_stat(path, &st);
    wr32(p, S_ISDIR(st.st_mode) ? 0x10 : 0x80);
    wr32(p + 32, (uint32_t)st.st_size);
    const char *b = strrchr(path, '/'); b = b ? b + 1 : path;
    strncpy(gstr(p + 44), b, 259);
    strncpy(gstr(p + 304), b, 13);
}
static int glob_ci(const char *pat, glob_t *g) {
    // case-insensitive pattern: lists the directory and filters with fnmatch(FNM_CASEFOLD)
    memset(g, 0, sizeof *g);
    char dir[1024]; snprintf(dir, sizeof dir, "%s", pat);
    char *sl = strrchr(dir, '/');
    const char *mask = sl ? sl + 1 : dir;
    if (sl) *sl = 0;
    char m2[256]; snprintf(m2, sizeof m2, "%s", mask);
    if (!strcmp(m2, "*.*")) strcpy(m2, "*");
    if (!strpbrk(m2, "*?")) {   // a plain name: no need to list the directory
        struct stat st;
        if (quick_stat(pat, &st) != 0) return 1;
        g->gl_pathv = calloc(1, sizeof(char *));
        g->gl_pathv[0] = strdup(pat); g->gl_pathc = 1;
        return 0;
    }
    DIR *d = opendir(sl ? dir : ".");
    if (!d) return 1;
    struct dirent *e;
    size_t cap = 16; g->gl_pathv = calloc(cap, sizeof(char *)); g->gl_pathc = 0;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (fnmatch(m2, e->d_name, FNM_CASEFOLD) != 0) continue;
        if (g->gl_pathc + 1 >= cap) { cap *= 2; g->gl_pathv = realloc(g->gl_pathv, cap * sizeof(char *)); }
        char full[2048]; snprintf(full, sizeof full, "%s/%s", dir, e->d_name);
        g->gl_pathv[g->gl_pathc++] = strdup(full);
    }
    closedir(d);
#ifdef __3DS__
    for (int i = 0; i < 8; i++) {      // saved games that are not on the card yet
        char q[128], *s; if (!save_name(i, q) || !(s = strrchr(q, '/')) || (size_t)(s - q) != strlen(dir) || strncasecmp(q, dir, (size_t)(s - q)) || fnmatch(m2, s + 1, FNM_CASEFOLD)) continue;
        size_t k = 0; while (k < g->gl_pathc && strcasecmp(g->gl_pathv[k], q)) k++; if (k < g->gl_pathc) continue;
        if (g->gl_pathc + 1 >= cap) { cap *= 2; g->gl_pathv = realloc(g->gl_pathv, cap * sizeof(char *)); } g->gl_pathv[g->gl_pathc++] = strdup(q);
    }
#endif
    return g->gl_pathc ? 0 : 1;
}
SHIM(FindFirstFileA, 2) {
    char p[1024]; path_map(gstr(ARG(0)), p, sizeof p);
    Find *f = calloc(1, sizeof *f);
    if (glob_ci(p, &f->g) != 0) { free(f->g.gl_pathv); free(f); set_last_error(R, 2); LOG("FindFirstFileA(%s): nothing", gstr(ARG(0))); return 0xffffffff; }
    uint32_t h = handle_new(H_FIND);
    handle_get(h)->find = f;
    fill_find(ARG(1), f->g.gl_pathv[f->i++]);
    return h;
}
SHIM(FindNextFileA, 2) {
    Handle *x = handle_get(ARG(0));
    if (!x || !x->find) return 0;
    Find *f = x->find;
    if (f->i >= f->g.gl_pathc) { set_last_error(R, 18); return 0; }
    fill_find(ARG(1), f->g.gl_pathv[f->i++]);
    return 1;
}
SHIM(FindClose, 1) {
    Handle *x = handle_get(ARG(0));
    if (x && x->find) {
        Find *f = x->find;
        for (size_t i = 0; i < f->g.gl_pathc; i++) free(f->g.gl_pathv[i]);
        free(f->g.gl_pathv); free(f);
        x->find = NULL;
    }
    handle_close(ARG(0));
    return 1;
}

// ---- file mapping (read-only: copies into guest memory) ----
SHIM(CreateFileMappingA, 6) {
    uint32_t h = handle_new(H_MAPPING);
    handle_get(h)->file = ARG(0);
    return h;
}
SHIM(MapViewOfFile, 5) {
    Handle *m = handle_get(ARG(0));
    if (!m) return 0;
    Handle *f = handle_get(m->file);
    if (!f) return 0;
    if (f->mem) { uint32_t o = ARG(3), k = ARG(4) ? ARG(4) : f->len - o, q = gmalloc(k); if (o < f->len) memcpy(PTR(q), f->mem + o, k > f->len - o ? f->len - o : k); return q; }
    live(f); struct stat st; fstat(f->fd, &st);
    uint32_t off = ARG(3), n = ARG(4) ? ARG(4) : (uint32_t)st.st_size - off;
    uint32_t p = gmalloc(n);
    pread(f->fd, PTR(p), n, off);
    return p;
}
SHIM(UnmapViewOfFile, 1) { gfree(ARG(0)); return 1; }

// ---- "ini" files (QMixer) ----
SHIM(GetPrivateProfileIntA, 4) { return ARG(2); }
SHIM(GetPrivateProfileStringA, 6) {
    const char *def = ARG(2) ? gstr(ARG(2)) : "";
    strncpy(gstr(ARG(3)), def, ARG(4));
    return (uint32_t)strlen(gstr(ARG(3)));
}
SHIM(WritePrivateProfileStringA, 4) { return 1; }

// ---- registry ----
typedef struct { const char *name; int type; const char *s; uint32_t d; } RegVal;
uint32_t g_language = 9;                     // as the game knows it: 9 English, 21 Polish (port3ds/names3ds.c)
static const RegVal regvals[] = {
    {"Language", 4, NULL, 9},
    {"BuildTypeCode", 4, NULL, 1},
    {"Version", 1, "1.01", 0},
    {"InstallDrive", 1, "C:", 0},
    {"InstallPath", 1, "C:\\Populous", 0},
    {"InstallDirectory", 1, "\\Populous", 0},
    {"CDDrive", 1, "C:", 0},
};
SHIM(RegOpenKeyExA, 5) { LOG("RegOpenKeyExA(%s)", ARG(1) ? gstr(ARG(1)) : ""); wr32(ARG(4), 0x2001); return 0; }
SHIM(RegOpenKeyA, 3) { LOG("RegOpenKeyA(%s)", ARG(1) ? gstr(ARG(1)) : ""); wr32(ARG(2), 0x2001); return 0; }
SHIM(RegCreateKeyExA, 9) { wr32(ARG(7), 0x2001); if (ARG(8)) wr32(ARG(8), 2); return 0; }
SHIM(RegCloseKey, 1) { return 0; }
SHIM(RegSetValueExA, 6) { return 0; }
SHIM(RegFlushKey, 1) { return 0; }
SHIM(RegQueryValueExA, 6) {
    const char *n = ARG(1) ? gstr(ARG(1)) : "";
    uint32_t ptype = ARG(3), data = ARG(4), plen = ARG(5);
    for (size_t i = 0; i < sizeof regvals / sizeof regvals[0]; i++) if (!strcasecmp(regvals[i].name, n)) {
        const RegVal *v = &regvals[i];
        if (ptype) wr32(ptype, v->type);
        uint32_t need = v->type == 1 ? (uint32_t)strlen(v->s) + 1 : 4;
        if (plen) {
            uint32_t cap = rd32(plen);
            wr32(plen, need);
            if (data) { if (cap < need) return 234; if (v->type == 1) memcpy(PTR(data), v->s, need); else wr32(data, i ? v->d : g_language); }
        }
        LOG("RegQueryValueExA(%s) ok", n);
        return 0;
    }
    LOG("RegQueryValueExA(%s): missing", n);
    return 2;
}

void file_closed(void) { if (wrote) { fprintf(stderr, "[write] %lu writes, %lu seeks, %lu bytes, %lu ms\n", (unsigned long)g_wr[0], (unsigned long)g_wr[3], (unsigned long)g_wr[2], (unsigned long)g_wr[1] / 1000); memset(g_wr, 0, sizeof g_wr); wrote = 0; dircache_drop(); } }   // sizes have changed (CloseHandle)
