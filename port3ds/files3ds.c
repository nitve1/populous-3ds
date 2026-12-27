// Every file and folder that is open at the system, counted (the linker sends the calls here: --wrap in Makefile.d3d). A console
// refuses to open more than a few at once, an emulator never does. maxfiles.txt on the card, with a number: refuse here too.
#include <3ds.h>
#include <stdio.h>
#define N 48
static struct { Handle h; char name[36]; } t[N]; static LightLock lk = 1; int g_files, g_files_most; static int limit = -1; static Result g_files_last;      // 1: a free LightLock
Result __real_FSUSER_OpenFileDirectly(Handle *, FS_ArchiveID, FS_Path, FS_Path, u32, u32), __real_FSUSER_OpenFile(Handle *, FS_Archive, FS_Path, u32, u32), __real_FSFILE_Close(Handle), __real_FSUSER_OpenDirectory(Handle *, FS_Archive, FS_Path), __real_FSDIR_Close(Handle);
static void name(char *o, FS_Path p) {      // the last 35 letters
    char b[256]; int n = 0; if (p.type == PATH_UTF16) { const u16 *s = p.data; while (n < 255 && s[n]) { b[n] = (char)s[n]; n++; } } else if (p.type == PATH_ASCII) { const char *s = p.data; while (n < 255 && s[n]) { b[n] = s[n]; n++; } }
    b[n] = 0; snprintf(o, 36, "%s", n > 35 ? b + n - 35 : b);
}
static void put(Handle h, FS_Path p) { LightLock_Lock(&lk); if (++g_files > g_files_most) g_files_most = g_files; for (int i = 0; i < N; i++) if (!t[i].h) { t[i].h = h; name(t[i].name, p); break; } LightLock_Unlock(&lk); }
static void del(Handle h) { LightLock_Lock(&lk); for (int i = 0; i < N; i++) if (t[i].h == h) { t[i].h = 0; g_files--; break; } LightLock_Unlock(&lk); }
static int full(void) {
    if (limit < 0) { limit = 0; Handle h; if (R_SUCCEEDED(__real_FSUSER_OpenFileDirectly(&h, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""), fsMakePath(PATH_ASCII, "/3ds/populous/maxfiles.txt"), FS_OPEN_READ, 0))) { char b[8] = {0}; u32 got; FSFILE_Read(h, &got, 0, b, 7); __real_FSFILE_Close(h); sscanf(b, "%d", &limit); } }
    return limit && g_files >= limit;
}
#define REFUSED MAKERESULT(RL_STATUS, RS_OUTOFRESOURCE, RM_FS, 1)
Result __wrap_FSUSER_OpenFileDirectly(Handle *o, FS_ArchiveID a, FS_Path ap, FS_Path p, u32 f, u32 at) { if (full()) return REFUSED; Result r = __real_FSUSER_OpenFileDirectly(o, a, ap, p, f, at); if (R_SUCCEEDED(r)) put(*o, p); return r; }
Result __wrap_FSUSER_OpenFile(Handle *o, FS_Archive a, FS_Path p, u32 f, u32 at) { if (full()) return g_files_last = REFUSED; Result r = __real_FSUSER_OpenFile(o, a, p, f, at); if (R_SUCCEEDED(r)) put(*o, p); else g_files_last = r; return r; }
Result __wrap_FSUSER_OpenDirectory(Handle *o, FS_Archive a, FS_Path p) { Result r = __real_FSUSER_OpenDirectory(o, a, p); if (R_SUCCEEDED(r)) put(*o, p); return r; }
Result __wrap_FSFILE_Close(Handle h) { del(h); return __real_FSFILE_Close(h); }
Result __wrap_FSDIR_Close(Handle h) { del(h); return __real_FSDIR_Close(h); }
void files_report(void) {
    static char b[900]; int o = snprintf(b, sizeof b, "[files] %d open, most %d, last refusal %08lx:", g_files, g_files_most, (unsigned long)g_files_last); LightLock_Lock(&lk);
    for (int i = 0; i < N && o < 850; i++) if (t[i].h) o += snprintf(b + o, sizeof b - (size_t)o, " %s;", t[i].name); LightLock_Unlock(&lk); fprintf(stderr, "%s\n", b);
}
