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
static struct { uint32_t obj, base, used; int fx; } voice[VOICES];
static uint32_t nopened, nvoice, vclock;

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
    { void panel_console(FILE *f, int is_new); bool n3 = false; APT_CheckNew3DS(&n3); panel_console(fopen(n3 ? "romfs:/con1.bin" : "romfs:/con0.bin", "rb"), n3); }
#ifdef BENCH
    { void bench_files(void); bench_files(); }
#endif
    romfsExit();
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
#define NPG0 64      // 1 MB of the linear heap
#define NPG (NPG0 + 64)      // and 1 MB of the C heap, which has 5 to spare in a mission
#define RUN 4      // pages at once. The card takes about as long for 64 KB as for 16: 130 ms in a fight on an ordinary 3DS, when 6 a second were wanted (2026-12-27)
static struct { uint32_t key, used, n; int busy; } pg[NPG]; static uint8_t *pgmem, *pgmem2, *runbuf[3]; static int npg = NPG0; static uint8_t *pgp(int i) { return i < NPG0 ? pgmem + (uint32_t)i * PG : pgmem2 + (uint32_t)(i - NPG0) * PG; } static LightLock pglk; static uint32_t pgclock; static void loader(void *a);
static struct { int f, ch, soon, more; uint32_t page; } want[64]; static int ask_more;      // soon: the next block needs it, else it is only read ahead
static int ask_far; static int nwant; uint32_t g_sf[5];      // read ahead, missed, us of both, pages read ahead
static LightSemaphore wsem; int snd_chan = -1;           // the channel whose data the feeder is asking for
static int pg_find(uint32_t key) { for (int i = 0; i < npg; i++) if (pg[i].key == key) return i; return -1; }
#ifdef SLOWTEST      // a slow card for the emulator: slowcard.txt = ms for each page, then 1 for the old way (the game waits for the card)
int slow_ms, slow_old;
int old_way(void) { static int k = -1; if (k < 0) k = !access("/3ds/populous/old.txt", F_OK); return k; }      // as 0.2.3 did it, for comparing
void slow_card(void) { static int st; if (!st++) { FILE *f = fopen("/3ds/populous/slowcard.txt", "r"); if (f) { if (fscanf(f, "%d %d", &slow_ms, &slow_old) < 1) slow_ms = 0; fclose(f); } fprintf(stderr, "[slow] %d ms, old way %d\n", slow_ms, slow_old); } if (slow_ms) svcSleepThread(slow_ms * 1000000ll); }
#endif
// The beginning of every packed effect in memory, so that none waits for the card when it starts; the rest comes by pages while it plays. With 80 MB and more (a New 3DS)
// they fit whole, 10.5 MB. An ordinary 3DS has to stay with 64: with 72 or 80 the HOME menu hardly moved, had no icons, and closing the game there took the console down
// (2026-12-28). But 3 MB of its video memory lie idle, also with the wide menus and 3D: 1.5 MB of each bank for the effects leaves 1536 KB, and the targets take 1500.
// The CPU may only read there (exheader, as for every program), so the GPU copies them in. The HOME menu puts its own pictures there: afterwards every effect is checked
static struct { uint8_t *p; uint32_t n; int gpu; } reg[3]; static int nreg;
static uint8_t **whole_p; static uint32_t *whole_n, *whole_sum, whole_i, whole_size, whole_most; static uint8_t *whole_r; static volatile uint8_t *whole_in; static volatile int whole_on; static volatile uint32_t whole_gen;
static uint8_t *stage; static uint32_t whole_bad;
volatile int g_vcopy; void *g_vcopy_from, *g_vcopy_to; uint32_t g_vcopy_n;      // 1: asked for, 2: in the queue of the GPU, 3: done (gpu3ds.c)
uint32_t mem_region_mb(void);
static uint32_t fx_end(uint32_t i) { return i + 1 < nfx ? fx[i + 1][2] : whole_size; }
static int whole_lay(uint32_t most) {      // so many bytes of each at most: does it fit?
    int r = 0; uint32_t used = 0;
    for (uint32_t i = 0; i < nfx; i++) {
        uint32_t z = FXB(fx[i][3]), l = fx_end(i) - fx[i][2], m = most / z * z; if (l > m) l = m; uint32_t room = (l + 15) & ~15u;
        while (r < nreg && used + room > reg[r].n) { r++; used = 0; } if (r == nreg) return 0;
        whole_p[i] = reg[r].p + used; whole_n[i] = l; whole_r[i] = (uint8_t)r; used += room;
    }
    return 1;
}
static void whole_begin(void) {
    struct stat st; uint32_t mb = mem_region_mb(); if (!nfx || stat(sfile[0].path, &st)) return;
#ifdef SLOWTEST
    if (old_way()) return;
#endif
    whole_size = (uint32_t)st.st_size; for (uint32_t i = 0; i < nfx; i++) if (fx_end(i) < fx[i][2] || fx[i][3] - 1 > 1) return;
    whole_p = calloc(nfx, sizeof *whole_p); whole_n = calloc(nfx, 4); whole_sum = calloc(nfx, 4); whole_r = calloc(nfx, 1); whole_in = calloc(nfx, 1); if (!whole_p || !whole_n || !whole_sum || !whole_r || !whole_in) return;
    uint32_t heap = mb >= 80 ? whole_size + 16 * nfx : 1u << 20; if ((reg[0].p = malloc(heap))) reg[nreg++].n = heap;
    if (mb < 80 && access("/3ds/populous/aa.txt", F_OK) && access("/3ds/populous/novram.txt", F_OK) && (stage = linearAlloc(RUN * PG)))
        for (int b = 0; b < 2; b++) if ((reg[nreg].p = vramMemAlignAt(1536 << 10, 128, b ? VRAM_ALLOC_B : VRAM_ALLOC_A))) { reg[nreg].gpu = 1; reg[nreg++].n = 1536 << 10; }
    uint32_t lo = 0, hi = whole_size; if (!nreg) return;
    if (whole_lay(hi)) lo = hi; else while (hi - lo > 64) { uint32_t m = (lo + hi) / 2; if (whole_lay(m)) lo = m; else hi = m; }
    whole_lay(whole_most = lo); uint32_t sum = 0, all = 0; for (uint32_t i = 0; i < nfx; i++) { sum += whole_n[i]; all += whole_n[i] == fx_end(i) - fx[i][2]; }
    whole_on = 1; fprintf(stderr, "[snd] %lu MB, %d places: the first %lu KB of every effect, %lu of %lu whole, %lu KB on their way\n", (unsigned long)mb, nreg, (unsigned long)(lo == whole_size ? 0 : lo >> 10), (unsigned long)all, (unsigned long)nfx, (unsigned long)sum >> 10);
}
static uint32_t summed(const uint8_t *p, uint32_t n) { uint32_t h = n, w; for (uint32_t i = 0; i < n; i += 4) { memcpy(&w, p + i, 4); h = (h ^ w) * 0x01000193u; h ^= h >> 15; } return h; }      // blocks are a multiple of 4
static uint32_t whole_len(int k, uint32_t off, uint32_t n, const uint8_t **p) {      // how much of that piece of the file is in memory, and where
    if (k || !whole_in || !nreg || off < fx[0][2]) return 0;
    uint32_t a = 0, b = nfx; while (b - a > 1) { uint32_t m = (a + b) / 2; if (fx[m][2] <= off) a = m; else b = m; }
    uint32_t at = off - fx[a][2]; if (!whole_in[a] || at >= whole_n[a]) return 0;
    __dmb(); if (p) *p = whole_p[a] + at; return n < whole_n[a] - at ? n : whole_n[a] - at;
}
void fx_away(int back) {      // the HOME menu opens, or has closed: what lies in the video memory counts again when it has been checked
    int g = 0; for (int i = 0; i < nreg; i++) g |= reg[i].gpu; if (!g || !whole_in) return;
    if (!back) { whole_gen++; for (uint32_t i = 0; i < nfx; i++) if (reg[whole_r[i]].gpu) whole_in[i] = 0; }
    whole_on = 1; __dmb(); if (back) LightSemaphore_Release(&wsem, 1);
}
#ifdef SLOWTEST
static void whole_check(void) {      // everything in memory against the file; then once as if the HOME menu had painted over some of it
    static uint8_t t[163840]; static int times; uint32_t bad = 0, n = 0; if (times > 1) return;
    for (uint32_t i = 0; i < nfx; i++) { u32 g = 0; const uint8_t *w = NULL; uint32_t l = whole_len(0, fx[i][2], whole_n[i], &w); FSFILE_Read(sfile[0].h, &g, fx[i][2], t, whole_n[i]); n++; bad += l != whole_n[i] || g != l || memcmp(w, t, l); }
    fprintf(stderr, "[snd] checked %lu effects, wrong %lu, read again %lu\n", (unsigned long)n, (unsigned long)bad, (unsigned long)whole_bad);
    if (!times++ && nreg > 1) { fx_away(0); for (int r = 0; r < nreg; r++) if (reg[r].gpu) memset(reg[r].p + 300000, 0x5a, 500000); fx_away(1); }
}
#endif
#ifdef SLOWTEST
static uint32_t ws_n[4];
#endif
static int whole_step(void) {      // a piece more; 0: nothing left to do
    static uint32_t a, b, gen;
#ifdef SLOWTEST
    { static uint64_t l; uint64_t t = svcGetSystemTick() / 268111; ws_n[g_vcopy ? 1 : 0]++; if (t - l > 3000) { l = t; fprintf(stderr, "[ws] %lu ms: at %lu, reads %lu, waits for the GPU %lu, state %d\n", (unsigned long)t, (unsigned long)whole_i, (unsigned long)ws_n[0], (unsigned long)ws_n[1], g_vcopy); } }
#endif
    if (g_vcopy) {
        void gpu_vcopy_idle(void); if (g_vcopy != 3) gpu_vcopy_idle(); if (g_vcopy != 3) return 1;
        const uint8_t *s = stage; GSPGPU_InvalidateDataCache(g_vcopy_to, g_vcopy_n); int same = !memcmp(g_vcopy_to, stage, g_vcopy_n); g_vcopy = 0;
        if (!same) { static int n; if (++n > 5) { whole_on = 0; fprintf(stderr, "[snd] the GPU does not bring the effects into the video memory\n"); for (int r = 0; r < nreg; r++) reg[r].gpu = 0; return 0; } return 1; }
        for (uint32_t i = a; i < b; i++) { whole_sum[i] = summed(s, whole_n[i]); s += (whole_n[i] + 15) & ~15u; }
        __dmb(); if (gen == whole_gen) for (uint32_t i = a; i < b; i++) whole_in[i] = 1;
        return 1;
    }
    if (gen != whole_gen) { gen = whole_gen; whole_i = 0; }
    while (whole_i < nfx && whole_in[whole_i]) whole_i++;
    if (whole_i >= nfx || sfile[0].state <= 0) {
        whole_on = 0; if (gen != whole_gen) { whole_on = 1; return 1; } fprintf(stderr, "[snd] the effects are in memory, %lu s, %lu read again\n", (unsigned long)(svcGetSystemTick() / 268111856ull), (unsigned long)whole_bad);
#ifdef SLOWTEST
        whole_check(); return whole_on;
#endif
        return 0; }
    a = whole_i; b = a + 1; int r = whole_r[a];
    if (whole_sum[a]) { if (summed(whole_p[a], whole_n[a]) == whole_sum[a]) { __dmb(); if (gen == whole_gen) whole_in[a] = 1; return 1; } whole_bad++; whole_sum[a] = 0; }      // still there after the HOME menu
    uint32_t from = fx[a][2], n = whole_n[a], z = (n + 15) & ~15u; u32 got = 0; uint8_t *to = runbuf[0];
    if (n > RUN * PG) { if (reg[r].gpu) return 0; to = whole_p[a]; }
    else { if (!to) { whole_on = 0; return 0; }
        while (b < nfx && !whole_in[b] && !whole_sum[b] && whole_r[b] == r && fx[b][2] + whole_n[b] - from <= RUN * PG && z + ((whole_n[b] + 15) & ~15u) <= RUN * PG && fx[b][2] - (from + n) <= PG) { n = fx[b][2] + whole_n[b] - from; z += (whole_n[b] + 15) & ~15u; b++; } }
#ifdef SLOWTEST
    { extern int slow_ms; if (slow_ms) svcSleepThread(40000000); }      // 64 KB in a quiet moment
#endif
    LightLock_Lock(&sfile[0].lk);      // runbuf is there for the pages, too
    if (R_FAILED(FSFILE_Read(sfile[0].h, &got, from, to, n)) || got != n) { LightLock_Unlock(&sfile[0].lk); whole_on = 0; fprintf(stderr, "[snd] the rest of the effects cannot be read ahead\n"); return 0; }
    uint32_t at = 0; if (to == runbuf[0]) for (uint32_t i = a; i < b; i++) { memcpy(reg[r].gpu ? stage + at : whole_p[i], to + (fx[i][2] - from), whole_n[i]); at += (whole_n[i] + 15) & ~15u; }
    LightLock_Unlock(&sfile[0].lk);
    if (reg[r].gpu) { GSPGPU_FlushDataCache(stage, z); g_vcopy_from = stage; g_vcopy_to = whole_p[a]; g_vcopy_n = z; __dmb(); g_vcopy = 1; return 1; }
    __dmb(); for (uint32_t i = a; i < b; i++) whole_in[i] = 1; return 1;
}
static int pg_load(int k, uint32_t page, int most) {      // without the guest lock; up to so many pages; returns how many, 0: nothing there
    SFile *f = &sfile[k]; uint32_t key = (uint32_t)k << 30 | (page + 1); int v[RUN], n = 0, own = 0; if (most > RUN || !runbuf[k]) most = runbuf[k] ? RUN : 1;
#ifdef SLOWTEST
    if (old_way()) most = 1;
#endif
    LightLock_Lock(&f->lk); LightLock_Lock(&pglk);
    if (pg_find(key) >= 0) { LightLock_Unlock(&pglk); LightLock_Unlock(&f->lk); return 1; }
    if (k) for (int i = 0; i < npg; i++) own += pg[i].key >> 30 != 0;                        // the music needs only a few
    for (; n < most && (!n || pg_find(key + (uint32_t)n) < 0); n++) {
        int b = -1; for (int i = 0; i < npg; i++) if (!pg[i].busy && (!k || own < 14 || pg[i].key >> 30) && (b < 0 || pg[i].used < pg[b].used)) b = i;
        if (b < 0) break; if (k && !(pg[b].key >> 30)) own++; v[n] = b; pg[b].key = 0; pg[b].busy = 1;
    }
    LightLock_Unlock(&pglk); if (!n) { LightLock_Unlock(&f->lk); svcSleepThread(2000000); return 0; }
#ifdef SLOWTEST
    slow_card(); if (slow_ms) svcSleepThread((n - 1) * 10000000ll);
#endif
    u32 got = 0; uint8_t *to = n > 1 ? runbuf[k] : pgp(v[0]); Result r = FSFILE_Read(f->h, &got, (u64)page * PG, to, (u32)n * PG); if (R_FAILED(r)) got = 0;
    if (n > 1) for (int i = 0; i < n && (uint32_t)i * PG < got; i++) memcpy(pgp(v[i]), to + (uint32_t)i * PG, got - (uint32_t)i * PG < PG ? got - (uint32_t)i * PG : PG);
    LightLock_Lock(&pglk); for (int i = n; i--; ) { uint32_t g = got > (uint32_t)i * PG ? got - (uint32_t)i * PG : 0; if (g > PG) g = PG; pg[v[i]].busy = 0; pg[v[i]].n = g; pg[v[i]].used = ++pgclock; if (g) pg[v[i]].key = key + (uint32_t)i; } LightLock_Unlock(&pglk);
    LightLock_Unlock(&f->lk); return got ? (int)((got + PG - 1) / PG) : 0;
}
static int pg_ready(SFile *f) {
    static int state; if (!state) { LightLock_Init(&pglk); LightSemaphore_Init(&wsem, 0, 1000); pgmem = linearAlloc(NPG0 * PG); if (mem_region_mb() >= 80 && (pgmem2 = malloc((NPG - NPG0) * PG))) npg = NPG;
#ifdef SLOWTEST
    if (old_way()) npg = NPG0;
#endif
    for (int i = 0; i < 3; i++) if (i != 1) runbuf[i] = malloc(RUN * PG); runbuf[1] = runbuf[2]; if (pgmem) { sf_open(&sfile[0]); whole_begin(); } state = pgmem ? 1 : -1; if (!pgmem) fprintf(stderr, "[snd] no memory for the effects\n"); else threadCreate(loader, NULL, 8192, 0x1F, -2, true); }
    sf_open(f); return state > 0 && f->state > 0;
}
static void ask(int k, uint32_t off, uint32_t n) {
    if (!pg_ready(&sfile[k])) return; { uint32_t m = whole_len(k, off, n, NULL); off += m; n -= m; } if (!n) return;
    LightLock_Lock(&pglk);
    for (uint32_t p = off / PG; p <= (off + n - 1) / PG; p++) { int i = pg_find((uint32_t)k << 30 | (p + 1)); if (i >= 0) pg[i].used = ++pgclock; else { int j = 0; while (j < nwant && (want[j].f != k || want[j].page != p || want[j].ch != snd_chan)) j++; if (j < nwant) { if (!ask_far) want[j].soon = 1; if (ask_more > want[j].more) want[j].more = ask_more; continue; } if (nwant == 64) continue; want[nwant].f = k; want[nwant].ch = snd_chan; want[nwant].soon = !ask_far; want[nwant].more = ask_more; want[nwant++].page = p; LightSemaphore_Release(&wsem, 1); } }
    LightLock_Unlock(&pglk);
}
// So many samples of an effect from there on, with the pages after them as far as it goes
static void ask_fx(const uint32_t *x, uint32_t s, uint32_t n, int far) {
    uint32_t z = FXB(x[3]), end = x[2] + (x[1] + FXN - 1) / FXN * z, a = x[2] + s / FXN * z, e = x[2] + (s + n + FXN - 1) / FXN * z; if (e > end) e = end; if (a >= e) return;
    a += whole_len(0, a, e - a, NULL); if (a >= e) return; uint32_t last = (end - 1) / PG - a / PG;
    ask_more = last < RUN - 1 ? (int)last : RUN - 1; ask_far = far; ask(0, a, e - a); ask_far = ask_more = 0;
}
// A thread of its own: the feeder must fill the DSP every few hundredths of a second, also while the card is slow
static void loader(void *a) {
    (void)a;
    for (;;) {
        extern volatile int g_quit, g_leaving; if (whole_on) { while (LightSemaphore_TryAcquire(&wsem, 1)) { if (g_quit || g_leaving) threadExit(0); extern volatile int g_away; if (g_away) { svcSleepThread(100000000); continue; } if (!whole_step()) { LightSemaphore_Acquire(&wsem, 1); break; } svcSleepThread(4000000); } } else LightSemaphore_Acquire(&wsem, 1);
        if (g_quit || g_leaving) threadExit(0);
        LightLock_Lock(&pglk); if (!nwant) { LightLock_Unlock(&pglk); continue; } int i = 0; while (i < nwant && !(want[i].f && want[i].soon)) i++; if (i == nwant) for (i = 0; i < nwant && !want[i].soon; ) i++; if (i == nwant) i = 0;       // the music first, what is only for later last
        int k = want[i].f; uint32_t p = want[i].page; int m = 1 + want[i].more; for (int j = 0; j < nwant; j++) if (want[j].f == k && want[j].page == p + (uint32_t)m && m < RUN) { m++; j = -1; } LightLock_Unlock(&pglk);
        if (sfile[k].state > 0) { uint64_t t = svcGetSystemTick(); int g = pg_load(k, p, m); g_sf[4] += (uint32_t)g; m = g > 0 ? g : 1; g_sf[0]++; g_sf[2] += (uint32_t)((svcGetSystemTick() - t) / 268); }
        LightLock_Lock(&pglk); for (i = 0; i < nwant; ) if (want[i].f == k && want[i].page - p < (uint32_t)m) { nwant--; memmove(want + i, want + i + 1, (size_t)(nwant - i) * sizeof *want); } else i++; LightLock_Unlock(&pglk);
    }
}
int sound_waits(int ch, int fresh) {      // is something for this channel still on its way? A new sound does not know its channel yet
    int n = 0; if (!pgmem) return 0; LightLock_Lock(&pglk); for (int i = 0; i < nwant; i++) n += want[i].soon && (want[i].ch == ch || (fresh && want[i].ch < 0)); LightLock_Unlock(&pglk); return n;
}
// Is all of it in memory? What is not gets asked for. The game's sound lock is held here, and the game waits for that lock: 0.1 to 0.5 s each time
// the card was slow (an ordinary 3DS, 2026-12-27), so a sound without its data is silent for a moment instead
uint32_t g_late;
static int pg_here(SFile *f, uint32_t off, uint32_t n) {
    int k = (int)(f - sfile), all = 1; if (!n || !pg_ready(f)) return 1; { uint32_t m = whole_len(k, off, n, NULL); off += m; n -= m; } if (!n) return 1;
#ifdef SLOWTEST
    if (slow_old) return 1;
#endif
    LightLock_Lock(&pglk); for (uint32_t p = off / PG; p <= (off + n - 1) / PG; p++) if (pg_find((uint32_t)k << 30 | (p + 1)) < 0) all = 0; LightLock_Unlock(&pglk);
    if (!all) { ask(k, off, n); g_late++; }
    return all;
}
static int sf_read(SFile *f, void *buf, uint32_t n, uint32_t off) {
    int k = (int)(f - sfile); uint32_t got = 0;
    if (!pg_ready(f)) return 0;
    { const uint8_t *w; got = whole_len(k, off, n, &w); if (got) memcpy(buf, w, got); off += got; }
    while (got < n) {
        uint32_t p = off / PG, at = off % PG, m = 0; int end = 0;
        LightLock_Lock(&pglk); int i = pg_find((uint32_t)k << 30 | (p + 1));
        if (i >= 0) { m = pg[i].n > at ? pg[i].n - at : 0; if (m > n - got) m = n - got; memcpy((uint8_t *)buf + got, pgp(i) + at, m); pg[i].used = ++pgclock; end = !m; }
        LightLock_Unlock(&pglk);
        if (end) break;
        if (i < 0) { uint64_t t = svcGetSystemTick(); gil_unlock(); int ok = pg_load(k, p, 1); gil_lock(); g_sf[1]++; g_sf[3] += (uint32_t)((svcGetSystemTick() - t) / 268); if (!ok) break; }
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
    if (k == VOICES) { k = 0; if (nvoice < VOICES) k = nvoice++; else for (uint32_t i = 1; i < VOICES; i++) if (voice[i].used < voice[k].used) k = i; }      // the one that has been quiet longest: a loop of the coast outlives 512 others, too
    voice[k].used = ++vclock;
    sf_open(&sfile[0]); voice[k].obj = obj; voice[k].base = base; voice[k].fx = base && nfx ? fx_find(base) : -1; if (nfx && voice[k].fx < 0) voice[k].base = base = 0;
    if (base && nfx) ask_fx(fx[voice[k].fx], 0, 7680, 0);
    else if (base) { uint32_t len = rd32(obj + 0x3c); ask(0, base, len < 15360 ? len : 15360); }
    if (!base) fprintf(stderr, "[snd] a sound of unknown origin\n");
}
// Unpacking the effects takes a tenth of an ordinary 3DS in a fight, and needs no lock once the packed bytes are here: so on the second core
#define FXB_N 10
static struct { uint8_t b[FXB_N][FXB(2)]; struct { short a, c; uint32_t id; } p[FXB_N]; int n, ch, busy; int16_t *o; ImaAt *at; } un;
uint32_t g_unpacked, g_unpack_here, g_unpack_s; static ImaAt un_at[VOICES]; uint64_t g_unpack_t;
static void unpack(void *x) {
    (void)x; uint64_t t = svcGetSystemTick(); int16_t *o = un.o;
    for (int i = 0; i < un.n; i++) { ima_fast(un.b[i], un.ch, un.p[i].a, un.p[i].c, o, un.at, un.p[i].id); g_unpack_s += (uint32_t)un.p[i].c; o += un.p[i].c; }
    un.o = o; g_unpack_t += svcGetSystemTick() - t; g_unpacked += (uint32_t)un.n;
}
void run_aside(void (*f)(void *), void *a);
// 543ef0(buffer, bytes, done), its read function; returns 1 at the end. +0x38 position, +0x3c length, +0x44 handle
void file_sound_read(CPU *R, void (*orig)(CPU *)) {
    uint32_t obj = R->ecx, buf = rd32(R->esp + 4), n = rd32(R->esp + 8), done = rd32(R->esp + 12), k = 0;
    while (k < VOICES && voice[k].obj != obj) k++;
    if (k == VOICES || !voice[k].base || sfile[0].state < 0) { static int n_; if (n_++ < 20) fprintf(stderr, "[snd] read by the game itself: %s\n", k == VOICES ? "unknown" : !voice[k].base ? "no place" : "no file"); orig(R); return; }
    voice[k].used = ++vclock; uint32_t pos = rd32(obj + 0x38), len = rd32(obj + 0x3c);
    if (n > len - pos) n = len - pos;
    int r;
    if (snd_chan >= 0 && n) {       // only the feeder: it comes again for the same place
        static uint32_t who; static int times; uint32_t a = voice[k].base + pos, z = n;
        if (nfx) { uint32_t *x = fx[voice[k].fx], b0 = pos / 2 / FXN, b1 = (pos + n - 1) / 2 / FXN; z = FXB(x[3]); a = x[2] + b0 * z; z *= b1 - b0 + 1; }
        if (pos / 2 < (nfx ? fx[voice[k].fx][1] : len) && !pg_here(&sfile[0], a, z)) {
            if (who != obj) { who = obj; times = 0; }
            if (times++ < 50) { uint32_t all = rd32(R->esp + 8); memset(PTR(buf), 0, all); wr32(done, all); R->eax = 0; R->esp += 16; return; }
        }
    }
    if (nfx) {
        uint32_t *x = fx[voice[k].fx], s = pos / 2, m = n / 2, all = x[1], at = x[2], ch = x[3], z = FXB(ch); int16_t *o = (int16_t *)PTR(buf); r = 0;
        int mine = !un.busy, ok = 1; if (mine) { un.busy = 1; un.ch = (int)ch; un.at = &un_at[k]; }       // sf_read may give up the lock, and somebody else come here
        while (mine && ok && m && s < all) {
            int16_t *to = o; un.n = 0; un.o = o;
            while (un.n < FXB_N && m && s < all) {
                uint32_t a = s % FXN, c = FXN - a; if (c > m) c = m; if (c > all - s) c = all - s;
                if (sf_read(&sfile[0], un.b[un.n], z, at + s / FXN * z) != (int)z) { ok = 0; break; }
                un.p[un.n].a = (short)a; un.p[un.n].id = at + s / FXN * z; un.p[un.n++].c = (short)c; o += c; s += c; m -= c; r += (int)c * 2;
            }
            static int ab = -1; if (ab < 0) ab = !access("/3ds/populous/abtest.txt", F_OK);       // half a minute on each core in turn, for measuring
            if (un.n) { if (ab && svcGetSystemTick() / 268111856ull / 30 % 2) unpack(NULL), g_unpack_here += (uint32_t)un.n; else run_aside(unpack, NULL); }
#ifdef FXCHECK
            { static int16_t w[FXN]; static uint32_t good, bad; for (int i = 0; i < un.n; i++) { ima_block(un.b[i], (int)ch, un.p[i].a, un.p[i].c, w); if (memcmp(w, to, (size_t)un.p[i].c * 2)) bad++; else good++; to += un.p[i].c; } if (good % 50 < 9) fprintf(stderr, "[fxcheck] same %lu, different %lu\n", (unsigned long)good, (unsigned long)bad); }
#endif
            (void)to;
        }
        if (mine) un.busy = 0;
        while (!mine && m && s < all) {
            uint8_t b[FXB(2)]; uint32_t a = s % FXN, c = FXN - a; if (c > m) c = m; if (c > all - s) c = all - s;
            if (sf_read(&sfile[0], b, z, at + s / FXN * z) != (int)z) break;
            ima_block(b, (int)ch, (int)a, (int)c, o); o += c; s += c; m -= c; r += (int)c * 2;
        }
        if (s < all) { ask_fx(x, s, 7680, 0); ask_fx(x, s, 24000, 1); }      // a third of a second is wanted soon, a whole one in good time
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
    if (n) { int r = sf_read(f, PTR(buf), n, off); got = r > 0 ? (uint32_t)r : 0; ask(1, off + n, 2048); ask_far = 1; ask(1, off + n, 3 * PG); ask_far = 0; }
    extern uint32_t mus_end; mus_end = got == rd32(R->esp + 8) ? off + got : 0;
    wr32(o + 12, pos + got);
    R->eax = got; R->esp += 12;
}

// 573c80 of D3DPopTB.exe makes the filter that lets a track of the music fade in, and sets only its loudness (+0x34) to 0. Every change of the volume
// puts in another one without a length: with a clean piece of memory that is 0 and it ends at once. With a used one, as after the rolling demo, the
// length (+0x2c) was whatever lay there: a fade of hours at loudness 0, and the missions had no music.
void fade_new(CPU *R, void (*orig)(CPU *)) { uint32_t o = R->ecx; orig(R); wr32(o + 0x2c, 0); wr32(o + 0x30, 0); wr32(o + 0x38, 0); }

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
        if (i + 1 < t[k][1]) {      // the next block is needed soon; three seconds ahead when there is time: a page took 0.1 s on an ordinary 3DS in a fight
            uint32_t left = t[k][1] - i - 1; ask_more = RUN - 1; ask(2, p + MUZ, (left < 5 ? left : 5) * MUZ); ask_far = 1; ask(2, p + MUZ, (left < 64 ? left : 64) * MUZ); ask_far = 0; ask_more = 0; }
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
    // 20 is for the big bursts (480ea0: a shaman dies): six seconds of it, turning in an empty loop, with time to spare
    if ((R->eax == 24 || R->eax == 20) && !keep) R->eax = 1000;             // plat_present_gpu keeps to 60: the game counts in whole milliseconds and got 53
#else
    if (R->eax == 24 && !keep) R->eax = 60;
#endif
    static int fast = -1; if (fast < 0) fast = access("/3ds/populous/nolimit.txt", F_OK) == 0;
    if (fast) { R->eax = 1000; wr8(GA(0x8853fau), 250); return; }   // for measuring: how fast could it be
#ifdef POPTB_D3D
    // In the menus the game waited for its next picture in an empty loop, the processor at full load for nothing. So it gets no limit, and
    // once in every round of its main loop (80a45a6) it sleeps.
    if (!keep) { wr8(GA(0x8853fau), 250); void plat_menu_pace(void); if (rd32(R->esp - 4) == 0x80a45abu || rd32(R->esp) == 0x80a45abu) plat_menu_pace(); }
#else
    if (!keep && rd8(GA(0x8853fau)) == 40) wr8(GA(0x8853fau), 60);   // DrawFrameRateLimit, for the menus: 40 is the default, 60 the most
#endif
}
