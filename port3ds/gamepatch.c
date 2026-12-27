// Changes to the running game (popTB.exe 1.01, GOG). Addresses are in docs/FINDINGS.md terms.
#include <3ds.h>
#include "../runtime/rt.h"
#include <unistd.h>
#include <strings.h>
#include <sys/types.h>
#include <sys/stat.h>
#include "ima.h"

// The game keeps a table of display modes {w, h, bpp}, the index used by the menus (always 640x480) and the
// index used in missions. The 800x600 entry becomes the native size of the 3DS top screen.
#define MODES      GA(0x8854b4u)
#define NMODES     GA(0x8856f4u)
#define MODE_GAME  GA(0x96cee0u)
#ifdef POPTB_D3D
#define BPP 16
#else
#define BPP 8
#endif
int g_mission_w = 400, g_mission_h = 240;

#ifdef POPTB_D3D
// 4c4840 of D3DPopTB.exe lays out the pages of options; y in 65536ths of the screen, a field to press and one to draw for each. With
// 240 lines "Back" lay over "Sound": the row of tabs and "Direct3D Options" above it go up.
void option_page(CPU *R, void (*orig)(CPU *)) {
    orig(R);
    uint32_t p = rd32(0x81d9e40u); static const uint8_t press[3] = {0xcc, 0xdc, 0xec}, shown[3] = {0xd4, 0xe4, 0xf4};
    for (int i = 0; i < 3; i++) { wr32(rd32(p + press[i]) + 0x14, 0xd200); wr32(rd32(p + shown[i]) + 8, 0xd200); }
    // Not on a console: the resolution, a smaller picture, the quick settings and Direct3D. A widget with its low two bits set is not there
    static const uint16_t gone[5] = {0x64, 0x7c, 0x9c, 0xfc, 0x104};
    static int said; if (!said++) for (uint32_t o = 0x14; o <= 0x10c; o += 8) { uint32_t w = rd32(p + o); fprintf(stderr, "[opt] +%02lx kind %lu %08lx:", (unsigned long)o, (unsigned long)rd32(p + o - 4), (unsigned long)w); for (uint32_t i = 0; i < 10; i++) fprintf(stderr, " %lx", (unsigned long)rd32(w + 4 * i)); fprintf(stderr, "\n"); }
    for (int i = 0; i < 5; i++) { uint32_t w = rd32(p + gone[i]); wr32(w, rd32(w) | 3); }
}
// The main menu without the network game and the advertisements of 1998; the others take their room (called while a menu is drawn)
void main_menu_tidy(void) {
    static const uint32_t gone[2] = {0x81d7cc8u, 0x81d7d4cu}, there[7] = {0x81d7c70u, 0x81d7c9cu, 0x81d7a60u, 0x81d7ab8u, 0x81d7cf4u, 0x81d7d20u, 0x81d7ae4u};
    static int said; if (!said++) for (int i = 0; i < 9; i++) { uint32_t w = i < 7 ? there[i] : gone[i - 7]; fprintf(stderr, "[main] %08lx:", (unsigned long)w); for (uint32_t k = 0; k < 10; k++) fprintf(stderr, " %lx", (unsigned long)rd32(w + 4 * k)); fprintf(stderr, "\n"); }
    for (int i = 0; i < 2; i++) wr32(gone[i], rd32(gone[i]) | 3);
    for (int i = 0; i < 7; i++) wr32(there[i] + 0x14u, 0x4800u + 0x1300u * (uint32_t)i);
}
// 805d8c0 (x0, y0, x1, y1) lays out the encyclopaedia every frame: three boxes, each a half of the screen: the main menu, a picture, the article.
// The bottom screen has the menu and BACK and CLOSE, so here: the picture to the left, narrow, and the article; without a picture all of it.
// Boxes are x, y, w, h without the border: 8349e30 the menu, 8349e38 the picture, 8349e40 the article; 8349e20 the scroll bar.
static void help_box(CPU *R, uint32_t at, int x, int y, int nx, int ny, int tw, int th) {
    for (int i = 0; i < 2; i++) guest_call(R, 0x8123d40u, 4, (uint32_t)x, (uint32_t)y, (uint32_t)nx, (uint32_t)ny);     // twice, as the game does: darker
    wr16(at, (uint32_t)(x + tw)); wr16(at + 2, (uint32_t)(y + th)); wr16(at + 4, (uint32_t)((nx - 2) * tw)); wr16(at + 6, (uint32_t)((ny - 2) * th));
}
void help_boxes(CPU *R, void (*orig)(CPU *)) {
    int a[4]; for (int i = 0; i < 4; i++) a[i] = (int16_t)rd16(R->esp + 4 + 4 * (uint32_t)i);
    uint32_t spr = rd32(0x819df14u), kind = rd8(rd32(0x8349e08u) * 13 + 0x819a195u); int tw = rd16(spr + 0x2db4), th = rd16(spr + 0x2db6), bar = rd16(spr + 0xe1c);
    if (!tw || !th) { orig(R); return; }
    int nx = (a[2] - a[0]) / tw, ny = (a[3] - a[1]) / th, pic = kind <= 6 && kind != 3, nl = pic ? nx * 3 / 8 : 0;
    wr32(0x81da074u, rd32(0x81da074u) | 8);
    if (pic) help_box(R, 0x8349e38u, a[0], a[1], nl, ny, tw, th);
    help_box(R, 0x8349e40u, a[0] + nl * tw, a[1], nx - nl, ny, tw, th);
    wr32(0x81da074u, rd32(0x81da074u) & ~8u);
    wr16(0x8349e30u, 2000); wr16(0x8349e32u, (uint32_t)(a[1] + th)); wr16(0x8349e34u, 150); wr16(0x8349e36u, 100);      // nowhere to be seen
    int w = (int16_t)rd16(0x8349e44u) - bar, h = (int16_t)rd16(0x8349e46u); {       // whole lines: they are not all as high (Polish letters with marks)
        int sum = 0, gap = (int)rd32(0x8349e64u), k = 0; uint32_t l = rd32(0x8349e68u);
        for (; l && k < 40; l = rd32(l + 6), k++) { int one = rd16(l) + gap; if (one < 8 || one > 60 || sum + one > h) break; sum += one; }
        h = k ? sum : h - h % 14;
        static int h0; if (h != h0) { h0 = h; wr32(0x819d374u, 1); } }      // the article takes its height only when it is laid out, and then its lines are not known yet: once more
    wr16(0x8349e44u, (uint32_t)w); wr16(0x8349e46u, (uint32_t)h);     // whole lines
    wr32(0x8349e20u, (uint32_t)((int16_t)rd16(0x8349e40u) + w + tw / 2)); wr32(0x8349e24u, rd16(0x8349e42u)); wr32(0x8349e28u, (uint32_t)bar); wr32(0x8349e2cu, (uint32_t)h);
    static int said; if (!said++) fprintf(stderr, "[help] tiles %dx%d, %dx%d of them, bar %d, article %dx%d\n", tw, th, nx, ny, bar, w, h);
    R->esp += 4;
}
// 805e1e0 draws its four buttons (back, forward, home, close) over the edge of the menu
void help_buttons(CPU *R, void (*orig)(CPU *)) { (void)orig; R->esp += 4; }
// 8104b70 (box) draws the little window over what the cursor points at: who lives in a hut, what a follower is doing. Its place is e, 10, its size 12, 14.
// It stands on top of the thing, which on 240 lines is often above the screen: kept inside
void query_box(CPU *R, void (*orig)(CPU *)) {
    uint32_t b = rd32(R->esp + 4); int x = (int16_t)rd16(b + 0xe), y = (int16_t)rd16(b + 0x10), w = (int16_t)rd16(b + 0x12), h = (int16_t)rd16(b + 0x14);
    if (x > g_mission_w - w - 3) x = g_mission_w - w - 3;
    if (x < 3) x = 3;
    if (y > g_mission_h - h - 3) y = g_mission_h - h - 3;
    if (y < 3) y = 3;
    wr16(b + 0xe, (uint32_t)x); wr16(b + 0x10, (uint32_t)y);
    orig(R);
}
#endif
void game_patch(void) {
    if (!g_mission_w) return;
    int n = rd8(NMODES);
    for (int i = 0; i < n && i < 16; i++) {
        uint32_t m = MODES + 12u * (uint32_t)i;
        if (rd32(m) == 800 && rd32(m + 4) == 600) {
            wr32(m, (uint32_t)g_mission_w); wr32(m + 4, (uint32_t)g_mission_h);
            fprintf(stderr, "mission mode: %dx%d (entry %d)\n", g_mission_w, g_mission_h, i);
        }
        if (rd32(m) == (uint32_t)g_mission_w && rd32(m + 4) == (uint32_t)g_mission_h && rd32(m + 8) == BPP && rd8(MODE_GAME) != i)
            wr8(MODE_GAME, i);
    }
}

// 41c250, "is the sound quality high?". The game starts with low quality: packed effects (soundd2low.SDT) that are
// decoded again every time they play. High quality streams them uncompressed from Soundd2.sdt, which costs hardly any
// CPU time, at 22 kHz instead of 11. The first question comes when the sound starts; the menu option works as usual.
void sound_quality(CPU *R, void (*orig)(CPU *)) {
    static int asked;
    if (!asked++ && access("/3ds/populous/Sound/Soundd2.sdt", F_OK) == 0) wr32(GA(0x87e340u), rd32(GA(0x87e340u)) | 0x4000000);
    orig(R);
}

// 53adc0(type, path, x), describes a sound bank to open. Type 2 loads the whole file, 42 MB for Soundd2.sdt, more than
// an old 3DS has to give; type 1, which the game uses for the music, reads the sounds from the file as they play.
void sound_bank(CPU *R, void (*orig)(CPU *)) {
    const char *p = gstr(rd32(R->esp + 8)); size_t n = strlen(p);
    if (rd32(R->esp + 4) == 2 && n >= 11 && !strcasecmp(p + n - 11, "soundd2.sdt")) wr32(R->esp + 4, 1);
    orig(R);
}

// In a type 1 bank all sounds share one file handle and read from wherever it stands. That works for the music, which
// is alone in its file; effects that play together would read each other's data. So: remember where each
// sound starts and read by position.
#define VOICES 512      // 64 were too few: a long sound outlived its place and was read from the big file again, with the game standing still
static struct { uint32_t base; uint8_t head[40]; } opened[64];
static struct { uint32_t obj, base; int fx; } voice[VOICES];
static uint32_t nopened, nvoice;

// Reading while the game goes on: own handles with reads by position, and the guest lock is given up meanwhile.
typedef struct { const char *path; Handle h; int state; LightLock lk; } SFile;
static SFile sfile[3] = {{"/3ds/populous/Sound/Soundd2.sdt"}, {"/3ds/populous/Sound/PopDrones22.SDT"}, {"/3ds/populous/Sound/music.bin"}};
// The effects packed on the PC (fxpack.c), if they are there: from Soundd2.sdt eight sounds together are 700 KB a second, all that the
// card of an ordinary 3DS can do; missions fell from 31 to 15 frames whenever something happened.
static uint32_t (*fx)[4], nfx;
static void fx_open(void) {
    if (!access("/3ds/populous/nofx.txt", F_OK)) return;      // for comparing: the original file
    FILE *f = fopen("/3ds/populous/Sound/fx.bin", "rb"); uint32_t h[2]; if (!f) return;
    if (fread(h, 1, 8, f) == 8 && h[0] == 0x32415846u && h[1] < 5000 && (fx = malloc(h[1] * 16)) && fread(fx, 16, h[1], f) == h[1]) { nfx = h[1]; sfile[0].path = "/3ds/populous/Sound/fx.bin"; }
    fclose(f); fprintf(stderr, "[snd] packed effects: %lu\n", (unsigned long)nfx);
}
static int fx_find(uint32_t base) { for (uint32_t i = 0; i < nfx; i++) if (fx[i][0] == base) return (int)i; return -1; }
// The packed sounds travel inside the program (romfs) the first time; from there they go to the card once. Before the game starts.
static void install(const char *from, const char *to) {
    struct stat a, b; char tmp[64]; snprintf(tmp, sizeof tmp, "%s.tmp", to);
    if (stat(from, &a) || (!stat(to, &b) && a.st_size == b.st_size)) return;
    FILE *i = fopen(from, "rb"), *o = fopen(tmp, "wb"); char *m = malloc(131072); long done = 0; int ok = i && o && m; uint64_t t = svcGetSystemTick();
    consoleInit(GFX_TOP, NULL); printf("\x1b[12;8HPopulous: preparing the %s,\x1b[13;8Honly this one time.", strstr(to, "music") ? "music" : strstr(to, "lang") ? "texts" : "sounds");
    while (ok && done < a.st_size) { size_t k = fread(m, 1, 131072, i); ok = k && fwrite(m, 1, k, o) == k; done += (long)k; printf("\x1b[16;8H%3ld %%", done / (long)(a.st_size / 100)); gfxFlushBuffers(); }
    if (i) fclose(i); if (o && fclose(o)) ok = 0; free(m);
    if (ok) { remove(to); ok = !rename(tmp, to); } if (!ok) remove(tmp);
    gfxSetDoubleBuffering(GFX_TOP, true);
    fprintf(stderr, "[snd] %s %s, %ld KB in %lu ms\n", to, ok ? "installed" : "NOT installed", done >> 10, (unsigned long)((svcGetSystemTick() - t) / 268111));
}
// Whenever a sound starts the game reads its 40 bytes of header from Soundd2.sdt, standing still meanwhile: 20 to 60 ms on a real console, twice
// a second in a fight, most of the jerks of a mission (measured 2026-12-26). They all come along in memory: "HED1", size of the file, number, then place + 40 bytes, sorted
static uint8_t *heads; static uint32_t nheads; uint32_t g_heads[2];      // from memory, from the card
static void heads_load(void) {
    FILE *f = fopen("romfs:/heads.bin", "rb"); uint32_t h[3]; struct stat st; if (!f) return;
    if (fread(h, 4, 3, f) == 3 && h[0] == 0x31444548u && h[2] < 5000 && !stat("/3ds/populous/Sound/Soundd2.sdt", &st) && (uint32_t)st.st_size == h[1] && (heads = malloc(44 * h[2])) && fread(heads, 44, h[2], f) == h[2]) nheads = h[2];
    fclose(f); fprintf(stderr, "[snd] headers in memory: %lu\n", (unsigned long)nheads);
}
int head_get(const char *path, uint32_t at, void *to) {
    const char *s = path ? strrchr(path, '/') : NULL; if (!nheads || !s || strcasecmp(s, "/soundd2.sdt")) return 0;
    uint32_t a = 0, b = nheads; while (a < b) { uint32_t m = (a + b) / 2, o; memcpy(&o, heads + 44 * m, 4); if (o == at) { memcpy(to, heads + 44 * m + 4, 40); g_heads[0]++; return 1; } if (o < at) a = m + 1; else b = m; }
    return 0;
}
void fx_install(void) {
    if (R_FAILED(romfsInit())) return;
    install("romfs:/fx.bin", "/3ds/populous/Sound/fx.bin"); install("romfs:/music.bin", "/3ds/populous/Sound/music.bin");
    install("romfs:/lang07.dat", "/3ds/populous/language/lang07.dat"); heads_load();
    { void panel_console(FILE *f, int is_new); bool n3 = false; APT_CheckNew3DS(&n3); panel_console(fopen(n3 ? "romfs:/con1.bin" : "romfs:/con0.bin", "rb"), n3); } romfsExit();
}
static void sf_open(SFile *f) {
    if (!f->state) {
        if (f == sfile) fx_open();
        f->state = R_SUCCEEDED(FSUSER_OpenFileDirectly(&f->h, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""), fsMakePath(PATH_ASCII, f->path), FS_OPEN_READ, 0)) ? 1 : -1;
        LightLock_Init(&f->lk);
        if (f->state < 0) fprintf(stderr, "[snd] cannot open %s\n", f->path);
    }
}
void sf_close(void) { for (int i = 0; i < 3; i++) if (sfile[i].state == 1) { sfile[i].state = -1; FSFILE_Close(sfile[i].h); } }
// Pages of both files are kept in memory. The game's sound lock is held while a sound asks for its data, and the game itself
// waits for that lock: with the card read then (30-40 ms on a real console, 8 sounds at once) missions stood still for half of
// the time. So the feeder (sound3ds.c) reads ahead in a thread of its own, without any lock.
#define PG 16384u
#define NPG 64      // 1 MB of the linear heap; the C heap is nearly full in a mission on an old 3DS
static struct { uint32_t key, used, n; int busy; } pg[NPG]; static uint8_t *pgmem; static LightLock pglk; static uint32_t pgclock; static void loader(void *a);
static struct { int f, ch; uint32_t page; } want[64]; static int nwant; uint32_t g_sf[4];      // read ahead, missed, us of both
static LightSemaphore wsem; int snd_chan = -1;           // the channel whose data the feeder is asking for
static int pg_find(uint32_t key) { for (int i = 0; i < NPG; i++) if (pg[i].key == key) return i; return -1; }
static int pg_load(int k, uint32_t page) {      // without the guest lock; 0: nothing there
    SFile *f = &sfile[k]; uint32_t key = (uint32_t)k << 30 | (page + 1); int v = -1, own = 0;
    LightLock_Lock(&f->lk); LightLock_Lock(&pglk);
    if (pg_find(key) >= 0) { LightLock_Unlock(&pglk); LightLock_Unlock(&f->lk); return 1; }
    if (k) for (int i = 0; i < NPG; i++) own += pg[i].key >> 30 != 0;                        // the music needs only a few
    for (int i = 0; i < NPG; i++) if (!pg[i].busy && (own < 6 || pg[i].key >> 30) && (v < 0 || pg[i].used < pg[v].used)) v = i;
    pg[v].key = 0; pg[v].busy = 1; LightLock_Unlock(&pglk);
    u32 got = 0; Result r = FSFILE_Read(f->h, &got, (u64)page * PG, pgmem + (uint32_t)v * PG, PG); if (R_FAILED(r)) got = 0;
    LightLock_Lock(&pglk); pg[v].busy = 0; pg[v].n = got; pg[v].used = ++pgclock; if (got) pg[v].key = key; LightLock_Unlock(&pglk);
    LightLock_Unlock(&f->lk); return got != 0;
}
static int pg_ready(SFile *f) {
    static int state; if (!state) { LightLock_Init(&pglk); LightSemaphore_Init(&wsem, 0, 1000); pgmem = linearAlloc(NPG * PG); state = pgmem ? 1 : -1; if (!pgmem) fprintf(stderr, "[snd] no memory for the effects\n"); else threadCreate(loader, NULL, 8192, 0x1F, -2, true); }
    sf_open(f); return state > 0 && f->state > 0;
}
static void ask(int k, uint32_t off, uint32_t n) {
    if (!pg_ready(&sfile[k]) || !n) return;
    LightLock_Lock(&pglk);
    for (uint32_t p = off / PG; p <= (off + n - 1) / PG; p++) { int i = pg_find((uint32_t)k << 30 | (p + 1)); if (i >= 0) pg[i].used = ++pgclock; else if (nwant < 64) { want[nwant].f = k; want[nwant].ch = snd_chan; want[nwant++].page = p; LightSemaphore_Release(&wsem, 1); } }
    LightLock_Unlock(&pglk);
}
// A thread of its own: the feeder must fill the DSP every few hundredths of a second, also while the card is slow
static void loader(void *a) {
    (void)a;
    for (;;) {
        LightSemaphore_Acquire(&wsem, 1); extern volatile int g_quit, g_leaving; if (g_quit || g_leaving) threadExit(0);
        LightLock_Lock(&pglk); int i = 0; while (i < nwant && !want[i].f) i++; if (i == nwant) i = 0;       // the music first
        int k = want[i].f; uint32_t p = want[i].page; LightLock_Unlock(&pglk);
        if (sfile[k].state > 0) { uint64_t t = svcGetSystemTick(); pg_load(k, p); g_sf[0]++; g_sf[2] += (uint32_t)((svcGetSystemTick() - t) / 268); }
        LightLock_Lock(&pglk); for (i = 0; i < nwant && (want[i].f != k || want[i].page != p); i++) ; if (i < nwant) { nwant--; memmove(want + i, want + i + 1, (size_t)(nwant - i) * sizeof *want); } LightLock_Unlock(&pglk);
    }
}
int sound_waits(int ch, int fresh) {      // is something for this channel still on its way? A new sound does not know its channel yet
    int n = 0; if (!pgmem) return 0; LightLock_Lock(&pglk); for (int i = 0; i < nwant; i++) n += want[i].ch == ch || (fresh && want[i].ch < 0); LightLock_Unlock(&pglk); return n;
}
static int sf_read(SFile *f, void *buf, uint32_t n, uint32_t off) {
    int k = (int)(f - sfile); uint32_t got = 0;
    if (!pg_ready(f)) return 0;
    while (got < n) {
        uint32_t p = off / PG, at = off % PG, m = 0; int end = 0;
        LightLock_Lock(&pglk); int i = pg_find((uint32_t)k << 30 | (p + 1));
        if (i >= 0) { m = pg[i].n > at ? pg[i].n - at : 0; if (m > n - got) m = n - got; memcpy((uint8_t *)buf + got, pgmem + (uint32_t)i * PG + at, m); pg[i].used = ++pgclock; end = !m; }
        LightLock_Unlock(&pglk);
        if (end) break;
        if (i < 0) { uint64_t t = svcGetSystemTick(); gil_unlock(); int ok = pg_load(k, p); gil_lock(); g_sf[1]++; g_sf[3] += (uint32_t)((svcGetSystemTick() - t) / 268); if (!ok) break; }
        got += m; off += m;
    }
    return (int)got;
}

// 541c50(out, index, name) of a type 1 bank: *out = the 40 byte header of a sound. +8 table of offsets, +0xc handle
void bank_sound(CPU *R, void (*orig)(CPU *)) {
    uint32_t bank = R->ecx, out = rd32(R->esp + 4), i = rd32(R->esp + 8);
    orig(R);
    if (R->eax) return;
    uint32_t k = nopened++ % 64;
    opened[k].base = rd32(rd32(bank + 8) + 4 * i) + 40;
    memcpy(opened[k].head, PTR(rd32(out)), 40);
}
// 543ed0(handle, header), constructor of an uncompressed sound that is read from the file
void file_sound(CPU *R, void (*orig)(CPU *)) {
    uint32_t obj = R->ecx, h = rd32(R->esp + 8), base = 0;
    for (uint32_t n = 1; n <= 64 && n <= nopened && !base; n++)
        if (!memcmp(opened[(nopened - n) % 64].head, PTR(h), 40)) base = opened[(nopened - n) % 64].base;
    orig(R);
    uint32_t k = 0; while (k < VOICES && voice[k].obj != obj) k++;
    if (k == VOICES) k = nvoice++ % VOICES;
    sf_open(&sfile[0]); voice[k].obj = obj; voice[k].base = base; voice[k].fx = base && nfx ? fx_find(base) : -1; if (nfx && voice[k].fx < 0) voice[k].base = base = 0;
    if (base && nfx) { uint32_t *x = fx[voice[k].fx], m = x[1]; ask(0, x[2], ((m < 7680 ? m : 7680) + FXN - 1) / FXN * FXB(x[3])); }
    else if (base) { uint32_t len = rd32(obj + 0x3c); ask(0, base, len < 15360 ? len : 15360); }
    if (!base) fprintf(stderr, "[snd] a sound of unknown origin\n");
}
// 543ef0(buffer, bytes, done), its read function; returns 1 at the end. +0x38 position, +0x3c length, +0x44 handle
void file_sound_read(CPU *R, void (*orig)(CPU *)) {
    uint32_t obj = R->ecx, buf = rd32(R->esp + 4), n = rd32(R->esp + 8), done = rd32(R->esp + 12), k = 0;
    while (k < VOICES && voice[k].obj != obj) k++;
    if (k == VOICES || !voice[k].base || sfile[0].state < 0) { static int n_; if (n_++ < 20) fprintf(stderr, "[snd] read by the game itself: %s\n", k == VOICES ? "unknown" : !voice[k].base ? "no place" : "no file"); orig(R); return; }
    uint32_t pos = rd32(obj + 0x38), len = rd32(obj + 0x3c);
    if (n > len - pos) n = len - pos;
    int r;
    if (nfx) {
        uint32_t *x = fx[voice[k].fx], s = pos / 2, m = n / 2, all = x[1], at = x[2], ch = x[3], z = FXB(ch); int16_t *o = (int16_t *)PTR(buf); r = 0;
        while (m && s < all) {
            uint8_t b[FXB(2)]; uint32_t a = s % FXN, c = FXN - a; if (c > m) c = m; if (c > all - s) c = all - s;
            if (sf_read(&sfile[0], b, z, at + s / FXN * z) != (int)z) break;
            ima_block(b, (int)ch, (int)a, (int)c, o); o += c; s += c; m -= c; r += (int)c * 2;
        }
        if (s < all) { uint32_t b0 = s / FXN, b1 = (s + 7680 < all ? s + 7680 : all) / FXN; if (b1 * FXN >= all && b1 > b0) b1--; ask(0, at + b0 * z, (b1 - b0 + 1) * z); }
    } else r = sf_read(&sfile[0], PTR(buf), n, voice[k].base + pos);
    if (r < (int)n) memset(PTR(buf + (r > 0 ? (uint32_t)r : 0)), 0, n - (r > 0 ? (uint32_t)r : 0));
    wr32(done, n); wr32(obj + 0x38, pos + n);
    if (!nfx && pos + n < len) ask(0, voice[k].base + pos + n, len - pos - n < n ? len - pos - n : n);
    R->eax = pos + n >= len; R->esp += 16;
}

// 53cc40(channel, request, x) makes the object that plays a sound. Only with flag 0x20000 in the request does it read
// from the file; without it, it plays the memory behind the header, which a type 1 bank never loads (loud noise).
void sound_object(CPU *R, void (*orig)(CPU *)) {
    uint32_t q = rd32(R->esp + 8), fl = rd32(q + 12), bank = rd32(q + 4);
    int file = bank && rd32(bank) == GA(0x570a78u);
    if (file) wr32(q + 12, fl | 0x20000);
    orig(R);
    if (file) wr32(q + 12, fl);
}

// 544840(buffer, bytes): a packed sound (the music) reads its file. +4 handle, +8 start, +0xc position, -0x14 length.
// It asks for a few hundred bytes at a time.
void music_read(CPU *R, void (*orig)(CPU *)) {
    SFile *f = &sfile[1]; uint32_t o = R->ecx, buf = rd32(R->esp + 4), n = rd32(R->esp + 8), pos = rd32(o + 12), len = rd32(o - 0x14), got = 0;
    if (f->state < 0) { orig(R); return; }
    if (n > len - pos) n = pos < len ? len - pos : 0;
    uint32_t off = rd32(o + 8) + pos;
    sf_open(f);
    if (f->state < 0) { orig(R); return; }
    if (n) { int r = sf_read(f, PTR(buf), n, off); got = r > 0 ? (uint32_t)r : 0; ask(1, off + n, PG); }
    extern uint32_t mus_end; mus_end = got == rd32(R->esp + 8) ? off + got : 0;
    wr32(o + 12, pos + got);
    R->eax = got; R->esp += 12;
}

// The music, decoded beforehand (muspack.c, mus.h): the block of the MPEG frame that lies at this place of PopDrones22.SDT. 0: not there
#include "mus.h"
int music_packed(uint32_t at, int16_t *out) {
    static int state; static uint32_t n, t[16][3];
    if (!state) {
        uint32_t h[2]; state = -1; FILE *f = access("/3ds/populous/nofx.txt", F_OK) ? fopen("/3ds/populous/Sound/music.bin", "rb") : NULL;
        if (f) { if (fread(h, 1, 8, f) == 8 && h[0] == 0x3441554Du && h[1] <= 16 && fread(t, 12, h[1], f) == h[1]) { n = h[1]; state = 1; } fclose(f); }
        fprintf(stderr, "[snd] packed music: %lu tracks\n", (unsigned long)n);
    }
    if (state < 0) return 0;
    for (uint32_t k = 0; k < n; k++) if (at >= t[k][0]) {
        uint32_t d = at - t[k][0], i = (uint32_t)(((uint64_t)d * 22050 + 144u * 112000u / 2) / (144u * 112000u)); if (i >= t[k][1]) continue;
        uint8_t b[MUZ]; uint32_t p = t[k][2] + i * MUZ; if (sf_read(&sfile[2], b, MUZ, p) != MUZ) return 0;
        if (i + 1 < t[k][1]) ask(2, p + MUZ, i + 12 < t[k][1] ? 11 * MUZ : MUZ);
        mus_block(b, out); return 1;
    }
    return 0;
}

// 41fa00, the most frames per second: 60, or by flags 24 (missions), 20, 14 (the demo). Turns of the game are timed
// separately and movement between them is interpolated, so missions may run at 60 as well.
void frame_limit(CPU *R, void (*orig)(CPU *)) {
    static int keep = -1; if (keep < 0) keep = access("/3ds/populous/limit24.txt", F_OK) == 0;
    orig(R);
#ifdef POPTB_D3D
    // 14 is the demo's own pace (856ead4 & 2, one turn for each picture): it has to stay, or the demo runs too fast
    if (R->eax == 24 && !keep) R->eax = 1000;             // plat_present_gpu keeps to 60: the game counts in whole milliseconds and got 53
#else
    if (R->eax == 24 && !keep) R->eax = 60;
#endif
    static int fast = -1; if (fast < 0) fast = access("/3ds/populous/nolimit.txt", F_OK) == 0;
    if (fast) { R->eax = 1000; wr8(GA(0x8853fau), 250); return; }   // for measuring: how fast could it be
    if (!keep && rd8(GA(0x8853fau)) == 40) wr8(GA(0x8853fau), 60);   // DrawFrameRateLimit, for the menus: 40 is the default, 60 the most
}
