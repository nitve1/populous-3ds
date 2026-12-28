// The bottom screen in a mission: minimap, shaman, spells, buildings and people, drawn with the game's own graphics.
// Everything shown is read from the game's memory; a tap calls the function the game's own panel would call.
// Only what changed is drawn again. The same file draws on the PC from a memory dump (tools/paneltest.c).
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "panel3ds.h"
#include "power3ds.h"
#include <time.h>

// ---------------- the game's memory (addresses of the original exe) ----------------
extern int show_fps;
#define PL (0x885760u + (uint32_t)G8(0x884c88u) * 0xC65u)      // the player's own tribe
#define P2 (0x948ca2u + (uint32_t)G8(0x884c88u) * 56u)         // its spells and buildings
#define COS(a) ((int32_t)G32(0x5acea0u + 4u * ((a) & 2047)))
#define SIN(a) ((int32_t)G32(0x5ac6a0u + 4u * ((a) & 2047)))

// ---------------- drawing ----------------
static uint16_t cv[320 * 240];              // laid out like the framebuffer: columns, from the bottom up
#define PX(x, y) cv[(x) * 240 + 239 - (y)]
static uint16_t pal[256]; static uint8_t lum[256];
static int cx0, cy0, cx1 = 320, cy1 = 240;  // clip
static int dx0 = 320, dy0 = 240, dx1, dy1;  // drawn since the last flush
#define RGB(r, g, b) (uint16_t)((r) >> 3 << 11 | (g) >> 2 << 5 | (b) >> 3)
typedef struct { uint16_t w, h; uint8_t *d; } Spr;
enum { F_UI, F_UNIT, F_BIG, F_SMALL, NFILE = F_SMALL + 3 };         // the last two: F_BIG and F_SMALL with the letters of Polish
static const char *const fname[NFILE] = {"hfx0-0.dat", "HSPR0-0.DAT", "f00t3-0.dat", "f00t4-0.dat", "f01t3-0.dat", "f01t4-0.dat"};
static struct { FILE *f; uint32_t n, size; uint8_t *head; Spr **s; } files[NFILE];

static void clip(int x, int y, int w, int h) { cx0 = x < 0 ? 0 : x; cy0 = y < 0 ? 0 : y; cx1 = x + w > 320 ? 320 : x + w; cy1 = y + h > 240 ? 240 : y + h; }
static void noclip(void) { cx0 = cy0 = 0; cx1 = 320; cy1 = 240; }
static void touched(int x, int y, int w, int h) {
    if (x < dx0) dx0 = x; if (y < dy0) dy0 = y; if (x + w > dx1) dx1 = x + w; if (y + h > dy1) dy1 = y + h;
}
// file: "PSFB", count, then {u16 w, u16 h, u32 offset}; rows: 0 ends the row, n > 0 pixels follow, n < 0 skips
static uint8_t *units; static uint32_t units_n;      // HSPR0-0.DAT whole: read piece by piece from the card it held the game up for 0.1 s and more per picture
// The same for the signs of hfx0-0.dat, up to 64 pixels: 0.3 of its 1.1 MB. The first message of a fight wanted a few of them, 0.6 to 0.7 s on an ordinary 3DS
static int mission; static uint8_t *signs; static uint32_t *sign_at, signs_n;
static void signs_load(void) {
    uint32_t n = files[F_UI].n, size = files[F_UI].size, sum = 0; uint8_t *all = malloc(size); sign_at = calloc(n, 4);
    for (int pass = 0; all && sign_at && pass < 2; pass++) {
        if (!pass && (fseek(files[F_UI].f, 0, SEEK_SET) || fread(all, 1, size, files[F_UI].f) != size)) break;
        if (pass && !(signs = malloc(sum + 1))) break; uint32_t at = 0;
        for (uint32_t i = 0; i < n; i++) {
            const uint8_t *e = files[F_UI].head + i * 8; uint32_t off = e[4] | e[5] << 8 | e[6] << 16 | (uint32_t)e[7] << 24, w = e[0] | (uint32_t)e[1] << 8, h = e[2] | (uint32_t)e[3] << 8, p = off;
            if (!w || !h || w > 64 || h > 64 || off >= size) continue;
            for (uint32_t y = 0; y < h && p < size; y++) while (p < size) { int c = (int8_t)all[p++]; if (!c) break; if (c > 0) p += (uint32_t)c; }
            if (p > size) p = size; if (pass) { memcpy(signs + at, all + off, p - off); sign_at[i] = at + 1; } at += p - off;
        }
        sum = at; if (pass) signs_n = sum;
    }
    free(all);
}
static const Spr *spr(int f, int i) {
    static const Spr none; 
    if (!files[f].f || i < 0 || (uint32_t)i >= files[f].n) return &none;
    if (files[f].s[i]) return files[f].s[i];
    const uint8_t *e = files[f].head + i * 8;
    uint32_t off = e[4] | e[5] << 8 | e[6] << 16 | (uint32_t)e[7] << 24;
    int w = e[0] | e[1] << 8, h = e[2] | e[3] << 8;
    Spr *s = calloc(1, sizeof *s); uint32_t most = (uint32_t)(w * 2 + 2) * (uint32_t)h;
    if (!s) return &none;
    files[f].s[i] = s;
    if (off >= files[f].size || !most) return s;
    if (off + most > files[f].size) most = files[f].size - off;
    uint8_t *raw = malloc(most); s->d = calloc((size_t)w, (size_t)h);   // unpacked; 0 = transparent
    int have = f == F_UNIT && units && off + most <= units_n; if (have && raw) memcpy(raw, units + off, most);
    if (f == F_UI && raw && signs && sign_at[i]) { uint32_t a = sign_at[i] - 1, k = signs_n - a; if (k > most) k = most; memset(raw, 0, most); memcpy(raw, signs + a, k); have = 1; }
#ifndef PANEL_PC
    if (!have && mission && f == F_UI) { static int said; if (said++ < 40) fprintf(stderr, "[panel] from the card: %d of %d, %d x %d\n", i, f, w, h); }
#ifdef SLOWTEST
    if (!have && mission && f == F_UI) { void slow_card(void); slow_card(); }
#endif
#endif
    if (raw && s->d && (have || (!fseek(files[f].f, (long)off, SEEK_SET) && fread(raw, 1, most, files[f].f) == most))) {
        uint32_t p = 0; s->w = (uint16_t)w; s->h = (uint16_t)h;
        for (int y = 0; y < h; y++) for (int x = 0; p < most; ) {
            int c = (int8_t)raw[p++];
            if (!c) break;
            if (c < 0) { x -= c; continue; }
            for (; c-- && p < most; x++, p++) if (x < w) s->d[y * w + x] = raw[p] ? raw[p] : 255;
        }
    }
    if ((f == F_SMALL || f == F_SMALL + 2) && i == 'R' - 32 && s->d && w == 6 && h == 10) {     // the game's R has a tail below its right leg; here, much bigger, it looks like a letter with an ogonek
        memset(s->d + 9 * 6, 0, 6); memcpy(s->d + 8 * 6 + 4, s->d + 8 * 6, 2);
    }
    free(raw); return s;
}
// ink >= 0: the letters engraved, dark with a light lower edge
static void blit(const Spr *s, int x, int y, int ink) {
    int a = x < cx0 ? cx0 - x : 0, b = y < cy0 ? cy0 - y : 0, c = x + s->w > cx1 ? cx1 - x : s->w, d = y + s->h > cy1 ? cy1 - y : s->h;
    for (int i = a; i < c; i++) {
        const uint8_t *q = s->d + b * s->w + i; uint16_t *o = &PX(x + i, y + b);
        for (int j = b; j < d; j++, q += s->w, o--) if (*q) *o = ink ? (lum[*q] ? RGB(58, 22, 10) : RGB(250, 226, 150)) : pal[*q];
    }
}
static void bounds(const Spr *s, int *x, int *y, int *w, int *h) {
    int a = s->w, b = s->h, c = 0, d = 0;
    for (int j = 0; j < s->h; j++) for (int i = 0; i < s->w; i++) if (s->d[j * s->w + i]) { if (i < a) a = i; if (i >= c) c = i + 1; if (j < b) b = j; if (j >= d) d = j + 1; }
    *x = a; *y = b; *w = c - a; *h = d - b;
}
static void put(int f, int i, int mx, int my) {   // centred on its visible part
    const Spr *s = spr(f, i); int x, y, w, h;
    if (!s->d) return;
    bounds(s, &x, &y, &w, &h); blit(s, mx - w / 2 - x, my - h / 2 - y, 0);
}
// The game's animations: VSTART (first frame, mirrored or not), VFRA (first element, next frame), VELE (sprite * 6,
// x, y, flags, next element). Flags: 1 mirrored, >> 4 & 31 a layer of clothes, >> 9 which one; layer 0 and 1 is the shadow.
static uint16_t *a_st; static uint8_t *a_fr, *a_el; static uint32_t n_st, n_fr, n_el;
static uint32_t le16(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }
static void *whole(const char *dir, const char *name, uint32_t *n, uint32_t each) {
    char p[1100]; snprintf(p, sizeof p, "%s/%s", dir, name);
    FILE *f = fopen(p, "rb"); if (!f) return NULL;
    fseek(f, 0, SEEK_END); long k = ftell(f); rewind(f);
    void *d = k > 0 ? malloc((size_t)k) : NULL;
    if (d && fread(d, 1, (size_t)k, f) != (size_t)k) { free(d); d = NULL; }
    fclose(f); *n = d ? (uint32_t)k / each : 0; return d;
}
static uint32_t anim_frame(uint32_t a, uint32_t step) {   // the frame after so many steps
    if (a >= n_st) return 0;
    uint32_t f = a_st[a * 2];
    for (step &= 255; step-- && f < n_fr; ) f = le16(a_fr + f * 8 + 6);
    return f < n_fr ? f : 0;
}
static void anim(uint32_t a, uint32_t step, int x, int y, uint32_t layer, uint32_t what) {   // x, y: between the feet
    uint32_t f = anim_frame(a, step); if (!f) return;
    int mir = a_st[a * 2 + 1] != 0, guard = 32;
    for (uint32_t e = le16(a_fr + f * 8); e && e < n_el && guard--; e = le16(a_el + e * 10 + 8)) {
        const uint8_t *q = a_el + e * 10; uint32_t fl = le16(q + 6), l = fl >> 4 & 31, t = fl >> 9;
        if (l ? l != layer || t != what : t == 1) continue;
        const Spr *s = spr(F_UNIT, (int)(le16(q) / 6)); if (!s->d) continue;
        int ex = (int16_t)le16(q + 2), ey = (int16_t)le16(q + 4), flip = (int)(fl & 1) ^ mir;
        if (mir) ex = -(ex + s->w);
        for (int j = 0; j < s->h; j++) for (int i = 0; i < s->w; i++) {
            uint8_t c = s->d[j * s->w + (flip ? s->w - 1 - i : i)]; int px = x + ex + i, py = y + ey + j;
            if (c && px >= cx0 && px < cx1 && py >= cy0 && py < cy1) PX(px, py) = pal[c];
        }
    }
}
static void rect(int x, int y, int w, int h, uint16_t c) {
    for (int i = x < cx0 ? cx0 : x; i < x + w && i < cx1; i++) for (int j = y < cy0 ? cy0 : y; j < y + h && j < cy1; j++) PX(i, j) = c;
}
static void frame(int x, int y, int w, int h, uint16_t in, uint16_t out) { rect(x, y, w, h, out); rect(x + 1, y + 1, w - 2, h - 2, in); }
static void dark(int x, int y, int w, int h, int f) {   // f / 256
    for (int i = x; i < x + w; i++) for (int j = y; j < y + h; j++) {
        uint32_t c = PX(i, j); PX(i, j) = (uint16_t)(((c >> 11) * f >> 8) << 11 | ((c >> 5 & 63) * f >> 8) << 5 | ((c & 31) * f >> 8));
    }
}
static void fill(int x, int y, int w, int h, int tile) {
    const Spr *t = spr(F_UI, tile);
    if (!t->w || !t->h) return;
    int a = cx0, b = cy0, c = cx1, d = cy1;
    clip(x, y, w, h); if (cx0 < a) cx0 = a; if (cy0 < b) cy0 = b; if (cx1 > c) cx1 = c; if (cy1 > d) cy1 = d;
    for (int i = 0; i < w; i += t->w) for (int j = 0; j < h; j += t->h) blit(t, x + i, y + j, 0);
    cx0 = a; cy0 = b; cx1 = c; cy1 = d;
}
// a stone plate: texture, then a 4 pixel border cut from the game's nine pieces (4 corners, top, bottom, left, right)
static void slab(int x, int y, int w, int h, int base, int tex) {
    fill(x + 2, y + 2, w - 4, h - 4, tex);
    clip(x + 4, y, w - 8, 4);          for (int i = 4; i < w - 4; i += 8) blit(spr(F_UI, base + 4), x + i, y, 0);
    clip(x + 4, y + h - 4, w - 8, 4);  for (int i = 4; i < w - 4; i += 8) blit(spr(F_UI, base + 5), x + i, y + h - 8, 0);
    clip(x, y + 4, 4, h - 8);          for (int j = 4; j < h - 4; j += 8) blit(spr(F_UI, base + 6), x, y + j, 0);
    clip(x + w - 4, y + 4, 4, h - 8);  for (int j = 4; j < h - 4; j += 8) blit(spr(F_UI, base + 7), x + w - 8, y + j, 0);
    for (int k = 0; k < 4; k++) { int r = k & 1, b = k >> 1; clip(r ? x + w - 4 : x, b ? y + h - 4 : y, 4, 4); blit(spr(F_UI, base + k), r ? x + w - 8 : x, b ? y + h - 8 : y, 0); }
    noclip();
}
#ifdef PANEL_PC
static const char *own_text(const char *s) { return s; } static char upper(char c) { return c >= 'a' && c <= 'z' ? (char)(c - 32) : c; } static int polish(void) { return 0; } static int language_choice(void) { return 1; } static uint32_t g_menu_pages = 1;
#else
const char *own_text(const char *s); char upper(char c); int polish(void), language_choice(void); extern uint32_t g_menu_pages;      // names3ds.c, runtime/menu.c
#endif
#define T own_text
static int letters(int f) { return polish() && files[f + 2].f ? f + 2 : f; }
static int width(int f, const char *s) { f = letters(f); int n = 0; for (; *s; s++) n += spr(f, (uint8_t)*s - 32)->w; return n; }
static void text(int f, int x, int y, const char *s, int ink) { int g_ = letters(f); if (g_ == F_SMALL + 2) y--; f = g_; for (; *s; s++) { const Spr *g = spr(f, (uint8_t)*s - 32); if (g->d) blit(g, x, y, ink); x += g->w; } }
static void textc(int f, int x, int y, const char *s, int ink) { text(f, x - width(f, s) / 2, y, s, ink); }
static void ground(int x, int y, int w, int h) { fill(x, y, w, h, 700); dark(x, y, w, h, 108); }

// ---------------- what is on the screen ----------------
enum { TAB_BUILD, TAB_SPELLS, TAB_PEOPLE, TAB_ORDERS, NTAB, TAB_HELP = NTAB };
// The encyclopaedia: its chapters are here, with the D-pad one goes from link to link (plat3ds.c)
static const struct { const char *name; int page; } helps[10] = {{"THE SCREEN", 63}, {"THE WORLD", 2}, {"BUILDINGS", 12}, {"SPELLS", 22}, {"FOLLOWERS", 39}, {"COMMANDS", 46}, {"BACK", -1}, {"CLOSE", -2}, {"CONTROLS", -3}, {"SETTINGS", -4}};
static volatile int tab_was;
static volatile int tab = TAB_SPELLS; static int mission; static volatile int pressed = -1;
enum { H_MAP = 0, H_SHAMAN, H_WORLD, H_BASE, H_PAUSE, H_MENU, H_TAB, H_CELL = H_TAB + NTAB, H_PAD = H_CELL + 24, H_LEFT, H_RIGHT, H_BACK, H_SKIP, H_CLICK, H_NEWS, H_TEXT, H_OLDER, H_PLACE, H_DELETE, H_CLOSE, H_MSG, H_TRIBE = H_MSG + 7, H_FPS = H_TRIBE + 3, H_LANG, H_LANG2, H_KEYS, H_SHEET, H_SLOT, H_DO = H_SLOT + 8, H_UNDO, H_OK, H_CHARGE, H_SETS, H_ROW, H_BATTERY = H_ROW + 4, NHIT };
typedef struct { int16_t x, y, w, h; } Hit; static Hit hit[NHIT];
static uint32_t was[NHIT + 2];              // what each part showed when it was drawn last
#define WAS_STRIP was[NHIT]
#define H_PIC (NHIT + 1)
static struct { uint8_t id, state; } cell[24]; static int ncell;

static const char *const spell_name[22] = {"", "Burn", "Blast", "Lightning", "Whirlwind", "Swarm", "Invisibility", "Hypnotism", "Firestorm", "Ghost Army",
    "Erode", "Swamp", "Land Bridge", "Angel of Death", "Earthquake", "Flatten", "Volcano", "Convert", "Armageddon", "Shield", "Bloodlust", "Teleport"};
static const struct { uint8_t model, icon; const char *name; } bld[9] = {{1, 0, "HUT"}, {4, 1, "GUARD TOWER"}, {7, 2, "WARRIOR CAMP"}, {5, 4, "TEMPLE"}, {6, 5, "SPY CAMP"},
    {8, 3, "FIREWARRIOR CAMP"}, {13, 6, "BOAT HOUSE"}, {15, 7, "BALLOON HUT"}, {17, 8, "GATHER POINT"}};
static const struct { uint8_t type, layer, what; } people[6] = {{2, 0, 0}, {3, 2, 2}, {4, 3, 1}, {5, 2, 3}, {6, 2, 1}, {7, 0, 0}};   // clothes on the brave
#define A_STAND 48                          // animations: a man standing, the shaman standing (one set of 8 directions per tribe)
#define A_SHAMAN 424

static int spell_state(int s) {             // 497090 and 497160: 0 hidden, 1 to 3 usable, 4 still to be learnt
    uint32_t b = 1u << s;
    if (G32(P2) & b || G8(P2 + 0x14 + (uint32_t)s) & 15) return 1;
    return G32(0x95301au) & b ? 4 : 0;
}
static int charging(int s) { return !(G32(P2 + 0x10) >> (s - 1) & 1); }   // 496b20: switched on
static int bld_state(int m) {               // 435ec0 and 435f30
    uint32_t b = 1u << m;
    if (m == 17 && G8(0x884c00u) & 4) return 0;
    if ((G32(P2 + 4) | G32(P2 + 8) | G32(P2 + 12)) & b) return 1;
    return G32(0x95301eu) & b ? 4 : 0;
}
static int sel_spell(void) { return G8(0x884c7fu) == 13 ? G8(0x885419u) : 0; }
static int sel_bld(void) { return G8(0x884c7fu) == 7 ? G16(0x5a1638u + 18u * G8(0x87e378u)) : 0; }
// What the units can be told, besides a plain click: the keys the game has for it. The groups are tapped to call them, held to set them.
enum { O_ATTACK, O_GUARD, O_PATROL, O_QUEUE, O_RELEASE, O_HELP, O_GROUP };
static const struct { const char *name; int icon, lit; } orders[9] = {{"ATTACK", 659, 660}, {"GUARD HER", 649, 650}, {"PATROL", 672, 673},
    {"QUEUE", 641, 642}, {"RELEASE", 589, 589}, {"HELP", 1027, 1027}, {"GROUP 1", 0, 0}, {"GROUP 2", 0, 0}, {"GROUP 3", 0, 0}};
static volatile int order = -1;             // O_ATTACK, O_PATROL or O_QUEUE while the next clicks mean that
static volatile int points; static volatile uint32_t t_nobody;      // how many the order has got; "choose people first"
// The keys are held only while A is down, for a patrol from its first point to its second, else the game forgets the first (plat3ds.c). Held all the time they stayed when the player had long gone on to something else: with
// Ctrl the game moves the map where L and R should turn it, and every click was one more point of the patrol
static void set_order(int o) { order = o; points = 0; }
int panel_order_mods(void) { return order == O_ATTACK ? 1 : order == O_PATROL ? 6 : order == O_QUEUE ? 2 : 0; }
int panel_order_goes_on(void) { return order == O_PATROL && points; }
void panel_turn(int d) { *(uint16_t *)(void *)GPTR(PL + 0x32) = (uint16_t)((G16(PL + 0x32) + d) & 0x7ff); }
int panel_order_off(void) { int o = order >= 0; set_order(-1); return o; }
void panel_clicked(void) { if (order >= 0) { points++; if (order == O_ATTACK || (order == O_PATROL && points == 2)) set_order(-1); } }
static int chg;                             // the spell cards are switches now: which ones get mana
void panel_go_on(void) { set_order(-1); panel_key(0x39, 0x20); }       // with nothing else held, or the game does not take it
int panel_plan(void) { return sel_bld() != 0; }
// A page of text with buttons is open (the tutorial, the story): 849bb81 is 2, its buttons are at 849bbbf (x0, y0, x1, y1), what each does at
// 849bbef (0 is OK), how many at 849bbf2. x, y: the cursor; 2 when it is on one of the buttons, which is then the one that A means.
static int box_ok = -1;
int panel_box(int x, int y) {
    const uint8_t *p = GOBJ(0x849bb81u); int n, on = 0; box_ok = -1; if (!p || *p != 2) return 0;
    n = *GOBJ(0x849bbf2u); if (n < 1 || n > 3) return 0;
    for (int i = 0; i < n; i++) {
        const uint8_t *r = GOBJ(0x849bbbfu + 16u * (uint32_t)i); if (!*GOBJ(0x849bbefu + (uint32_t)i)) box_ok = i;
        if (x >= (int)panel_rd32(r) && x <= (int)panel_rd32(r + 8) && y >= (int)panel_rd32(r + 4) && y <= (int)panel_rd32(r + 12)) on = 1;
    }
    return box_ok < 0 ? 0 : 1 + on;
}
int panel_box_part(void);
int panel_space(void) { return !(G8(0x884bfeu) & 2) && (G32(0x884bf9u) & 0x6000000u); }       // won or lost: "press the space bar". 884c01 & 0x20, the big page of 523fa0 (D3D exe), is not there after an ordinary map

// The game's messages: 32 of 45 bytes. 1c number, 10 icon, 12 text, 14 place, 20 kind (0: free), 21 flags: 2 read, 10 has a text, 20 has a place
#define MSG 0x7f919au
#define TEXTS 0x95b140u
typedef struct { uint8_t slot, kind, spell, team; uint16_t num, text, x, z, turn; uint32_t flags; } News;
static News news[32], cur; static int nnews, reading; static volatile int at_part;
static const char *const kinds[10] = {"NEWS", "THE STORY", "OBJECTIVE", "INFORMATION", "SPELL CAST", "BATTLE", "WORSHIP", "RETURN", "BATTLE", "BATTLE"};
static void gather(void) {                   // the newest first
    nnews = 0;
    for (uint32_t i = 0; i < 32; i++) {
        uint32_t m = MSG + i * 45; if (!G8(m + 0x20)) continue;
        News e = {(uint8_t)i, G8(m + 0x20), G8(m + 0x1e), G8(m + 0x1f), G16(m + 0x1c), G16(m + 0x12), G16(m + 0x14), 0, G16(m + 0x16), G32(m + 0x21)}; int k = nnews++;
        for (; k && (int16_t)(news[k - 1].num - e.num) < 0; k--) news[k] = news[k - 1];
        news[k] = e;
    }
}
// Is the cursor on something with a page in the encyclopaedia, with no followers, spell or building chosen? As 805ed10 looks for it:
// 87cac2, 87cace the person and the thing under the cursor, else the building of the piece of land (87caba, 87cabc & 1)
static const uint8_t *thing(uint32_t n) {
    if (!n || n > 2000) return NULL;
    uint32_t p = G32(0x878928u + 4 * n); const uint8_t *o = p ? PTR(p) : NULL; return o && !(o[0xc] & 1) && o[0x2a] ? o : NULL;
}
int panel_about(void) {
    if (sel_spell() || sel_bld() || order >= 0 || GOBJ(0x858db2cu)[0] || GOBJ(0x858db2cu)[1] || G32(PL + 0x931)) return 0;      // 931: how many are chosen
    const uint8_t *o = thing(*(const uint16_t *)GOBJ(0x847cac2u)); if (!o) o = thing(*(const uint16_t *)GOBJ(0x847caceu));
    if (!o && GOBJ(0x847cabcu)[0] & 1) {
        uint32_t c = *(const uint16_t *)GOBJ(0x847cabau); const uint8_t *l = GOBJ(0x84a03e4u + 4u * ((c & 0xfe) * 2 | (c & 0xfe00)));
        if (panel_rd32(l) & 0x200) o = thing(*(const uint16_t *)(l + 8) & 0x3ff);
    }
    if (!o) return 0;
    int k = o[0x2a], m = o[0x2b]; return k == 1 ? m >= 1 && m <= 7 : k == 2 ? m >= 1 && m <= 18 : k == 3 || k == 4 || (k == 5 && ((m >= 1 && m <= 6) || m == 9 || m == 11));
}
int panel_help(void) { return mission && GOBJ(0x81a21d9u)[0] & 1; }
int panel_flyby(void) { return mission && (G8(0x95216fu) & 0x51) == 0x11; }   // 4da960: under way (1), may be skipped (0x10), not yet being skipped (0x40)
static int count_of(int type) {
    int n = (int16_t)G16(PL + ((G32(PL + 0x93d) & 0x80) ? 0xa39u : 0xa27u) + (uint32_t)type * 2);
    return n < 0 ? 0 : n;
}
static void place(int h, int x, int y, int w, int hh) { hit[h].x = (int16_t)x; hit[h].y = (int16_t)y; hit[h].w = (int16_t)w; hit[h].h = (int16_t)hh; }

// ---------------- minimap ----------------
#define MX 2
#define MY 2
#define MW 100
#define MH 99
static uint16_t land[128 * 128];
static uint8_t span0[MW], span1[MW];         // the opening of the stone mount
static struct { uint8_t x, z, c, big; } dot[512]; static int ndot, zoom;   // zoom: screen pixels per 2 map cells
static int land_row, land_n, land_cnt;

static void map_rows(int n) {                // the land may change at any time, so a few rows are read again every frame
    while (n--) {
        const uint8_t *c = GPTR(0x888980u + 2048u * (uint32_t)land_row), *d = GPTR(0x888980u + 2048u * (uint32_t)((land_row + 1) & 127));
        uint16_t *o = land + land_row * 128;
        for (int x = 0; x < 128; x++) {
            int h = *(const uint16_t *)(c + x * 16);
            if (!h) { o[x] = RGB(34, 92, 112); continue; }
            land_n++;
            int s = h - *(const uint16_t *)(d + ((x + 1) & 127) * 16), k = h > 420 ? 256 : h * 256 / 420, f = s * 256 / 110;
            f = 256 + (f < -115 ? -115 : f > 115 ? 115 : f);
            int r = h < 60 ? 150 - (60 * k >> 8) : 92 + (60 * k >> 8), g = h < 60 ? 118 - (10 * k >> 8) : 100 + (30 * k >> 8), b = h < 60 ? 72 - (40 * k >> 8) : 40 + (40 * k >> 8);
            r = r * f >> 8; g = g * f >> 8; b = b * f >> 8;
            o[x] = RGB(r > 255 ? 255 : r, g > 255 ? 255 : g, b > 255 ? 255 : b);
        }
        if (++land_row == 128) { land_row = 0; land_cnt = land_n; land_n = 0; if (!zoom) zoom = land_cnt < 2500 ? 4 : 2; }
    }
}
static void map_dots(void) {                 // people and buildings: objects 1 to 2000, type +0x2a, tribe +0x2f, position +0x3d
    
    ndot = 0;
    for (uint32_t i = 1; i <= 2000 && ndot < 512; i++) {
        uint32_t a = G32(0x878928u + 4 * i);
        if (!a) continue;
        const uint8_t *o = GOBJ(a);
        if (!o || o[0x0c] & 1 || (o[0x2a] != 1 && o[0x2a] != 2) || o[0x2f] > 3) continue;
        if (o[0x2a] == 2 && o[0x2b] == 18) continue;
        dot[ndot].x = o[0x3e]; dot[ndot].z = o[0x40]; dot[ndot].big = o[0x2a] == 2; dot[ndot++].c = o[0x2f];
    }
}
static void map_draw(void) {
    uint32_t p = PL + 0x24; int ang = G16(PL + 0x32) & 2047, camx = G16(p), camz = G16(p + 2);
    // the way the camera looks is up, as in the game: map = right * (C, -S) + up * (S, C)
    int C = COS(ang) >> 1, S = SIN(ang) >> 1, q = 2 * 65536 / (zoom ? zoom : 2);   // 1/256 cells in 16.16 per pixel
    int ux = (int)((int64_t)C * q >> 23), uz = (int)((int64_t)S * q >> 23);         // cells in 8.8
    int bx = (camx >> 1), bz = (camz >> 1);
    for (int x = 0; x < MW; x++) {
        int r = x - MW / 2, y = span0[x], u = MH / 2 - y;
        int32_t mx = (bx + r * ux + u * uz) << 8, mz = (bz - r * uz + u * ux) << 8; int sx = uz << 8, sz = ux << 8;
        uint16_t *o = &PX(MX + x, MY + y);
        for (; y < span1[x]; y++, mx -= sx, mz -= sz) *o-- = land[(mz >> 16 & 127) * 128 + (mx >> 16 & 127)];
    }
    static const uint16_t col[4] = {RGB(110, 140, 255), RGB(235, 60, 45), RGB(250, 215, 60), RGB(70, 220, 90)};
    for (int pass = 1; pass >= 0; pass--) for (int i = 0; i < ndot; i++) {
        if (dot[i].big != pass) continue;
        int dx = (int8_t)(dot[i].x - (camx >> 8)), dz = (int8_t)(dot[i].z - (camz >> 8)), z = zoom ? zoom : 2;   // half cells
        int r = (int)(((int64_t)dx * C - (int64_t)dz * S) * z >> 17), u = (int)(((int64_t)dx * S + (int64_t)dz * C) * z >> 17);
        int x = MW / 2 + r, y = MH / 2 - u, n = pass ? 3 : 2;
        for (int a = x; a < x + n; a++) for (int b = y; b < y + n; b++) if (a >= 0 && a < MW && b >= span0[a] && b < span1[a]) PX(MX + a, MY + b) = pass ? (col[dot[i].c] >> 1 & 0x7BEF) : col[dot[i].c];
    }
    for (int k = 0; k < 7; k++) {             // where the camera looks
        rect(MX + 50 - k, MY + 49 - 9 - k, 1, 1, 0xFFFF); rect(MX + 50 + k, MY + 49 - 9 - k, 1, 1, 0xFFFF);
    }
    rect(MX + 50, MY + 49, 1, 1, 0xFFFF);
    touched(MX, MY, MW, MH);
}
static uint32_t grab;                        // where the camera was when the stylus took hold of the map
static uint32_t cam(void) { return G16(PL + 0x24) | (uint32_t)G16(PL + 0x26) << 16; }
static void map_go(uint32_t c, int r, int u) {   // r, u: pixels to the right and up from place c; the same sums as 46a2a0
    int ang = G16(PL + 0x32) & 2047, z = zoom ? zoom : 2;
    int64_t C = COS(ang), S = SIN(ang);
    int dx = (int)((r * C + u * S) * 2 / z >> 16), dz = (int)((u * C - r * S) * 2 / z >> 16);   // cells
    uint32_t px = ((c & 0xffff) + (uint32_t)dx * 512) & 0xffff, pz = ((c >> 16) + (uint32_t)dz * 512) & 0xffff;
    // 422ac0(place, angle or -1, at once): what the game's own "go to" keys call; the order 46a2a0 sends would be lost here
    static uint32_t at; if (!at) at = guest_alloc(16);
    guest_set(at, (px & 0xfe00) | (pz & 0xfe00) << 16); guest(0x422ac0u, 3, at, 0xffffffffu, 0u);
}

// ---------------- parts ----------------
static void button(int h, const char *s, int icon) {
    int x = hit[h].x, y = hit[h].y, w = hit[h].w, on = pressed == h;
    slab(x, y, w, hit[h].h, on ? 812 : 794, on ? 700 : 706);
    uint16_t in = on ? RGB(255, 246, 214) : RGB(60, 26, 8), out = on ? RGB(60, 26, 8) : RGB(255, 226, 140);
    if (icon) put(F_UI, icon + (on && icon != 875), x + w / 2, y + 15);
    else if (h == H_PAUSE) for (int k = 0; k < 2; k++) frame(x + 17 + 9 * k, y + 8, 6, 14, in, out);
    else for (int k = 0; k < 3; k++) frame(x + 14, y + 8 + 6 * k, 21, 3, in, out);
    textc(F_SMALL, x + w / 2 + 1, y + 27, T(s), !on);
    touched(x, y, w, hit[h].h);
}
// She stands facing us. The game's own panel shows what she does, seen from the camera: at this size that only flickered. Of the
// five pictures of the animation the fourth is wrong in the game's files (another direction, once even the red shaman).
static const uint8_t calm[4] = {0, 1, 2, 1};
static void shaman_pic(int there, uint32_t st) {
    int x = 6, y = 107;
    slab(x, y, 40, 40, 812, 700); dark(x + 4, y + 4, 32, 32, 120);
    clip(x + 3, y + 1, 34, 37);
    if (there) anim(A_SHAMAN + 8u * G8(0x884c88u), calm[st & 3], x + 20, y + 35, 0, 0);
    noclip(); touched(x, y, 40, 40);
}
static void shaman(int hp) {                 // 0 to 45, or -1: not there
    int x = 2, y = 104, on = pressed == H_SHAMAN;
    slab(x, y, 100, 46, on ? 812 : 803, on ? 700 : 712);
    rect(x + 47, y + 6, 47, 7, RGB(40, 18, 6));
    if (hp >= 0) { uint16_t c = hp > 22 ? RGB(70, 170, 60) : hp > 10 ? RGB(230, 180, 50) : RGB(215, 60, 40);
        rect(x + 48, y + 7, hp, 5, c); rect(x + 48, y + 7, hp, 1, (uint16_t)(c | 0x39E7)); }
    touched(x, y, 100, 46);
}
// The other tribes in this world (the original's "Enemy Tribes Icons"): a bar in the colour of each, below hers. It blinks when one of
// that tribe's people is dying; tapped, the selected spies dress up as that tribe
#define TR(t) (0x885760u + (uint32_t)(t) * 0xC65u)
#define TEAM_COLOUR(t) pal[G8(0x5a17a3u + 5u * ((uint32_t)(t) + 1))]
static int tribe[3], ntribe;
static int tribe_dying(int t) { int n = (int)G32(TR(t) + 0x949); return G8(TR(t) + 0xc20) && n > 0 && n < 0x60; }     // 4242b0
static void find_tribes(void) {
    int n = 0;
    for (int t = 0; t < 4; t++) { int all = 0; if (t == G8(0x884c88u)) continue; for (int k = 1; k < 9; k++) all += G16(TR(t) + 0xa27u + (uint32_t)k * 2); if (all) tribe[n++] = t; }
    ntribe = n; for (int i = 0; i < 3; i++) place(H_TRIBE + i, 50 + (n ? 47 * i / n : 0), 126, i < n ? 47 / n - (n > 1) : 0, 20);
}
static void tribes(uint32_t dim) {     // dim: a bit for each that is dark at the moment. Raised keys, as in the original
    fill(49, 125, 47, 22, 712);
    for (int i = 0; i < ntribe; i++) {
        int x = hit[H_TRIBE + i].x - 1, w = hit[H_TRIBE + i].w, on = pressed == H_TRIBE + i, off = dim >> i & 1; uint16_t c = TEAM_COLOUR(tribe[i]), lo = (uint16_t)((c >> 1) & 0x7BEF), hi = (uint16_t)(((c >> 1) & 0x7BEF) + 0x7BEF);
        rect(x, 126, w, 20, RGB(40, 18, 6)); rect(x + 1, 127, w - 2, 18, on ? lo : hi); rect(x + 2, 128, w - 3, 17, on ? hi : lo); rect(x + 2, 128, w - 4, 16, off ? RGB(58, 30, 14) : c);
        if (!off) for (int k = 3; k < w - 4; k += 3) PX(x + k, 129 + k * 7 % 13) = lo;      // rough, like the stone around it
    }
    touched(49, 125, 47, 22);
}
static void mana_bar(int mana) {       // 0 to 62: white stripes, as at the foot of the old panel
    rect(49, 120, 47, 5, RGB(40, 18, 6)); for (int i = 0; i < mana * 45 / 62; i++) rect(50 + i, 121, 1, 3, i & 1 ? RGB(180, 160, 120) : RGB(255, 250, 226)); touched(49, 120, 47, 5);
}
static void tabs(void) {
    static const char *const n[NTAB] = {"BUILD", "SPELLS", "PEOPLE", "ORDERS"}; static const int ic[NTAB][2] = {{676, 677}, {678, 679}, {680, 681}, {659, 660}};
    ground(105, 0, 215, 36); slab(105, 32, 213, 206, 794, 700); dark(110, 38, 203, 195, 141);
    for (int k = 0, x = 105; k < NTAB; k++) {        // the open one with its name
        int on = k == tab, w = on ? 81 : 44;
        slab(x, 2, w - 1, on ? 33 : 28, on ? 803 : 794, on ? 712 : 700);
        put(F_UI, ic[k][!on], x + (on ? 18 : 21), 17); if (on) textc(F_SMALL, x + 53, 12, T(n[k]), on);
        place(H_TAB + k, x, 0, w, 36); x += w;
    }
    touched(105, 0, 215, 240);
}
static void pips(int x, int y, int n, int full, int part, int w, int h, int step, int on) {   // part: 0 to w - 2, the charge under way
    for (int q = 0; q < n; q++, x += step) {
        frame(x, y, w, h, q < full ? RGB(70, 150, 235) : on ? RGB(90, 50, 20) : RGB(130, 30, 24), RGB(40, 18, 6));
        if (q < full) rect(x + 1, y + 1, w - 2, 1, RGB(170, 215, 255)); else if (q == full && part) rect(x + 1, y + 1, part, h - 2, RGB(66, 100, 140));
    }
}
static void spell_card(int i, int sel) {
    int s = cell[i].id, x = hit[H_CELL + i].x, y = hit[H_CELL + i].y, w = hit[H_CELL + i].w, h = hit[H_CELL + i].h;
    int lit = sel || pressed == H_CELL + i, unknown = cell[i].state == 4;
    uint32_t t = 0x5a0eb0u + 62u * (uint32_t)s, cost = G32(t + 4), got = G32(PL + 0x969 + 4u * (uint32_t)s);
    int full = G8(P2 + 0x14 + (uint32_t)s) & 15, most = G8(t + 0x2d), pw = w > 100 ? 8 : 3, part = cost ? (int)((uint64_t)got * (uint32_t)pw / cost) : 0;
    if (most < full) most = full; if (part > pw) part = pw;
    int icon = G16(t + (lit ? 0x14 : 0x10)), empty = !full && !lit;
    if (unknown) { slab(x, y, w, h, 794, 700); if (w > 100) { slab(x + 6, y + h / 2 - 20, 40, 40, 812, 700); textc(F_BIG, x + 26, y + h / 2 - 9, "?", 0); text(F_SMALL, x + 57, y + h / 2 - 5, T("STILL TO LEARN"), 0); } else textc(F_BIG, x + w / 2, y + h / 2 - 9, "?", 0); }
    else {
        slab(x, y, w, h, lit ? 812 : 803, lit ? 700 : empty ? 706 : 712);
        if (w > 100) {
            slab(x + 6, y + h / 2 - 20, 40, 40, lit ? 812 : 803, lit ? 700 : 712); put(F_UI, icon, x + 26, y + h / 2);
            text(F_BIG, x + 56, y + h / 2 - 14, T(spell_name[s]), !lit); pips(x + 57, y + h / 2 + 7, most, full, part, 10, 7, 13, charging(s));
        } else { put(F_UI, icon, x + w / 2, y + h / 2 - 4); pips(x + w / 2 - most * 7 / 2, y + h - 10, most, full, part, 5, 5, 7, charging(s)); }
    }
    if (!unknown && (chg || !charging(s))) {      // what gets no mana is dark; the switches say it with a light as well
        int on = charging(s); if (!on) dark(x + 3, y + 3, w - 6, h - 6, 120);
        if (chg) { int r = h > 40 ? 6 : 4, cx = x + w - r - 5, cy = y + r + 5; for (int j = -r - 1; j <= r + 1; j++) for (int k = -r - 1; k <= r + 1; k++) { int d = j * j + k * k; if (d <= (r + 1) * (r + 1)) PX(cx + k, cy + j) = d > r * r ? RGB(40, 18, 6) : on ? RGB(70, 220, 70) : RGB(170, 40, 30); } }
    }
    touched(x, y, w, h);
}
static void bld_card(int i, int sel) {
    int b = cell[i].id, x = hit[H_CELL + i].x, y = hit[H_CELL + i].y, w = hit[H_CELL + i].w, h = hit[H_CELL + i].h, lit = sel || pressed == H_CELL + i;
    if (cell[i].state == 0 || cell[i].state == 4) { slab(x, y, w, h, 794, 700); dark(x + 4, y + 4, w - 8, h - 8, 170); if (cell[i].state) textc(F_BIG, x + w / 2, y + h / 2 - 9, "?", 0); }
    else { slab(x, y, w, h, lit ? 812 : 803, lit ? 700 : 712); put(F_UI, (lit ? 1046 : 1028) + bld[b].icon, x + w / 2, y + h / 2); }
    touched(x, y, w, h);
}
static void people_pic(int i, int n, uint32_t step) {
    int x = hit[H_CELL + i].x + 5, y = hit[H_CELL + i].y + 4, h = hit[H_CELL + i].h - 8, c = cell[i].id;
    slab(x, y, 38, h, 812, 700); clip(x + 2, y + 2, 34, h - 4);
    if (c == 5) anim(A_SHAMAN + 8u * G8(0x884c88u), calm[step / 2 & 3], x + 19, y + h / 2 + 16, 0, 0);
    else anim(A_STAND, step % 6, x + 19, y + h / 2 + 15, people[c].layer, people[c].what);
    noclip(); if (!n) dark(x + 4, y + 4, 30, h - 8, 90);
    touched(x, y, 38, h);
}
static void people_card(int i, int n) {
    int x = hit[H_CELL + i].x, y = hit[H_CELL + i].y, w = hit[H_CELL + i].w, h = hit[H_CELL + i].h, lit = pressed == H_CELL + i; char s[12];
    slab(x, y, w, h, lit ? 812 : n ? 803 : 794, lit ? 700 : n ? 712 : 706);
    people_pic(i, n, 0);
    snprintf(s, sizeof s, "%d", n); textc(F_BIG, x + 68, y + h / 2 - 9, s, !lit); touched(x, y, w, h);
}
static void strip(const char *a, const char *b, int on) {      // what is going on, and what to press
    slab(110, 200, 203, 33, on ? 812 : 803, on ? 700 : 712); touched(110, 200, 203, 33);
    if (!*b) { textc(F_BIG, 211, 208, a, !on); return; }
    textc(F_SMALL, 211, 205, a, !on); textc(F_SMALL, 211, 218, b, !on);
}
// The game's messages as it shows them at the edge of its own screen: a sign for each kind, a white corner when there is a place to go to and
// a bar in the colour of the tribe it is about. New ones hop and light up until they are read
#define KIND(k) (0x599bb0u + 28u * (k))
static void msg_icon(int i, uint32_t step) {
    const News *e = &news[i]; int h = H_MSG + i, x = hit[h].x, w = hit[h].w, y = 200, fresh = !(e->flags & 2), open = reading && cur.slot == e->slot && cur.num == e->num;
    int lit = pressed == h || open || (fresh && (step & 4)); static const int8_t hop[8] = {0, -2, -3, -2, 0, 0, 0, 0}; int dy = fresh ? hop[step & 7] : 0;
    slab(x, y, w, 33, lit ? 812 : 803, lit ? 700 : 712); touched(x, y, w, 33); int last = tab == TAB_SPELLS && ncell > 0 && !reading ? 3 : 6; if (i == last && nnews > last + 1) { char s[8]; snprintf(s, sizeof s, "+%d", nnews - last); textc(F_BIG, x + w / 2, y + 8, s, !lit); return; }
    uint32_t k = KIND(e->kind), how = G32(k + 13); clip(x + 1, y + 1, w - 2, 31);
    if (how == 2) { put(F_UI, (int16_t)G16(0x5a0eb0u + 62u * e->spell + (lit ? 0x14 : 0x10)), x + w / 2, y + 16 + dy); }
    else if (how == 3) put(F_UI, (int16_t)G16(k + (lit ? 19 : 17)), x + w / 2, y + (e->team ? 14 : 16) + dy);
    else { char s[2] = {(char)G8(k + 12), 0}; textc(F_BIG, x + w / 2, y + 8 + dy, s[0] ? s : "!", !lit); }
    noclip(); if (e->flags & 0x20) blit(spr(F_UI, 177), x + w - 11, y + 1, 0);
    if (e->team) { rect(x + 3, y + 26, w - 6, 5, RGB(40, 18, 6)); rect(x + 4, y + 27, w - 8, 3, pal[G8(0x5a17a3u + 5u * e->team)]); }
}
static void order_card(int i, int on) {
    int o = cell[i].id, x = hit[H_CELL + i].x, y = hit[H_CELL + i].y, w = hit[H_CELL + i].w, h = hit[H_CELL + i].h, lit = on || pressed == H_CELL + i;
    slab(x, y, w, h, lit ? 812 : 803, lit ? 700 : 712);
    if (o >= O_GROUP) { char s[2] = {(char)('1' + o - O_GROUP), 0}; textc(F_BIG, x + w / 2, y + 9, s, !lit); } else put(F_UI, lit ? orders[o].lit : orders[o].icon, x + w / 2, y + 18);
    textc(F_SMALL, x + w / 2, y + h - 16, T(orders[o].name), !lit); touched(x, y, w, h);
}
static void help_card(int i) {
    int x = hit[H_CELL + i].x, y = hit[H_CELL + i].y, w = hit[H_CELL + i].w, h = hit[H_CELL + i].h, lit = pressed == H_CELL + i, low = i >= 6;
    slab(x, y, w, h, lit ? 812 : low ? 794 : 803, lit ? 700 : low ? 706 : 712); textc(F_SMALL, x + w / 2, y + h / 2 - 5, T(helps[cell[i].id].name), !lit); touched(x, y, w, h);
}
// ---- one message, over the cards ----
static void small_button(int h, int x, int w, const char *s) {
    int on = pressed == h; place(h, x, 172, w, 25); slab(x, 172, w, 25, on ? 812 : 803, on ? 700 : 712); textc(F_SMALL, x + w / 2, 179, T(s), !on);
}
static void show_news(void) {
    static int part, more; if (at_part < 0) part = 0; else if (at_part) part = more; at_part = 0;
    fill(111, 42, 201, 156, 700); dark(111, 42, 201, 156, 110); touched(111, 42, 201, 156);
    for (int i = 0; i < 24; i++) place(H_CELL + i, 0, 0, 0, 0);
    place(H_TEXT, 111, 42, 201, 128);
    text(F_BIG, 118, 45, T(kinds[cur.kind < 10 ? cur.kind : 0]), 0); rect(116, 65, 190, 1, RGB(170, 110, 50));
    char line[64]; int n = 0, y = 70, last = -1; uint32_t t = cur.flags & 0x10 ? G32(TEXTS + 4u * cur.text) : 0; const uint16_t *s = t ? (const uint16_t *)(const void *)GOBJ(t) : NULL;
#ifdef PANEL_PC
    if (!s) s = (const uint16_t *)u"Tap BUILD on the bottom screen and choose the Hut. When you move the cursor over the land, you will see that you are holding a Plan.  Move the Plan next to the other Huts and press A to place it down. The arrow on the Plan indicates the entrance of the Hut. Rotate the Plan by pressing X. This goes on for a little while to see the second page.";
#endif
    if (!s) text(F_SMALL, 118, y, T(cur.flags & 0x20 ? "TAP SEE IT TO GO THERE" : "NOTHING MORE TO READ"), 0);
    else {
        int k = part, start; more = 0;
        while (s[k] && !more) {             // a line: as many words as fit
            while (s[k] == ' ' || s[k] == '\n' || s[k] == '\r') k++;
            start = k; n = 0; last = -1;
            for (;; k++) {
                int c = s[k]; line[n] = 0;
                if (!c || c == '\n' || c == ' ') { if (width(F_SMALL, line) > 186) break; last = n; if (c != ' ') break; }
                if (n > 60) break;
                line[n++] = c < 256 ? (char)c : '?';
            }
            if (last <= 0) last = n > 28 ? 28 : n; line[last] = 0; k = start + last; if (!line[0]) break;
            text(F_SMALL, 118, y, line, 0); y += 11; if (y > 158) { while (s[k] == ' ') k++; if (s[k]) more = k; else break; }
        }
        if (more || part) { const char *m = T(more ? "TAP: MORE" : "THE END"); text(F_SMALL, 304 - width(F_SMALL, m), 51, m, 0); }
    }
    small_button(H_OLDER, 111, 48, "OLDER"); if (cur.flags & 0x20) small_button(H_PLACE, 160, 54, "SEE IT"); else place(H_PLACE, 0, 0, 0, 0);
    small_button(H_DELETE, 215, 50, "DELETE"); small_button(H_CLOSE, 266, 46, "CLOSE");
}
static void close_news(void) { reading = 0; for (int h = H_TEXT; h <= H_CLOSE; h++) place(h, 0, 0, 0, 0); was[H_TAB] = 0; ncell = -1; }
static void read_news(int i) {
    if (i < 0 || i >= nnews) { close_news(); return; }
    cur = news[i]; reading = 1; at_part = -1; was[H_TEXT] = 0; *GPTR(MSG + cur.slot * 45u + 0x21) |= 2;
}
void panel_note(const char *big, const char *small) {
    dx0 = 320; dy0 = 240; dx1 = dy1 = 0; ground(0, 0, 320, 240); slab(20, 80, 280, 80, 812, 700); textc(F_BIG, 160, 98, T(big), 0); textc(F_SMALL, 160, 128, T(small), 0); memset(was, 0, sizeof was);
}
static void cells(void) {                    // which cards there are, and where
    int n = 0, cols, cards[24][2];
    if (tab == TAB_SPELLS) for (uint32_t k = 0; k < 20 && n < 24; k++) { int s = G8(0x7fda58u + k), st = s && s < 22 ? spell_state(s) : 0; if (st) { cards[n][0] = s; cards[n++][1] = st; } }
    else if (tab == TAB_ORDERS || tab == TAB_HELP) for (int k = 0; k < (tab == TAB_HELP ? 10 : 9); k++) { cards[n][0] = k; cards[n++][1] = 1; }
    else for (int k = 0; k < (tab == TAB_BUILD ? 9 : 6); k++) { cards[n][0] = k; cards[n++][1] = tab == TAB_BUILD ? bld_state(bld[k].model) : 1; }
    int same = n == ncell;
    for (int i = 0; i < n && same; i++) same = cards[i][0] == cell[i].id && cards[i][1] == cell[i].state;
    if (same && was[H_TAB]) return;
    cols = tab == TAB_BUILD || tab == TAB_ORDERS || tab == TAB_HELP ? 3 : tab == TAB_PEOPLE ? 2 : n <= 3 ? 1 : n <= 6 ? 2 : n <= 9 ? 3 : 4;
    ncell = n; int rows = n ? (n + cols - 1) / cols : 1; if (rows < 3) rows = 3;
    fill(111, 42, 201, 156, 700); dark(111, 42, 201, 156, 141); touched(111, 42, 201, 156);
    for (int i = 0; i < 24; i++) { was[H_CELL + i] = 0; place(H_CELL + i, 0, 0, 0, 0);
        if (i < n) { cell[i].id = (uint8_t)cards[i][0]; cell[i].state = (uint8_t)cards[i][1]; place(H_CELL + i, 111 + i % cols * 201 / cols, 42 + i / cols * 156 / rows, tab == TAB_HELP && i == 9 ? 199 : 201 / cols - 2, 156 / rows - 2); } }
}

static int changed(int h, uint32_t v) { v = v << 1 | 1; if (was[h] == v) return 0; was[h] = v; return 1; }

// ---- pages over the whole screen: the saved games, and what the buttons do ----
static int sheet; static MenuSaves sv; static int page_was;
int panel_sheet(int close) { int s = sheet; if (close) sheet = 0; return s; }
static void ball(int cx, int cy, int r, uint16_t in, uint16_t out) {
    for (int y = -r; y <= r; y++) for (int x = -r; x <= r; x++) { int d = x * x + y * y; if (d <= r * r) PX(cx + x, cy + y) = d > (r - 1) * (r - 1) ? out : in; }
}
static void lead(int x0, int x1, int y, int ey, const char *s) {      // a line from the control at x1 to its words at x0
    uint16_t c = RGB(250, 226, 150); int l = x0 < x1, a = l ? x0 : x1, b = l ? x1 : x0; rect(a, y, b - a, 1, c); if (ey != y) rect(x1, y < ey ? y : ey, 1, (y < ey ? ey - y : y - ey) + 1, c);
    ball(x1, ey, 1, c, c); text(F_SMALL, l ? x0 - 3 - width(F_SMALL, s) : x0 + 4, y - 5, s, 0);
}
// a photograph of the console the game runs on (port3ds/cia/consoles.py): size, where its controls are, colours, how solid
enum { C_L, C_STICK, C_CROSS, C_SELECT, C_R, C_X, C_A, C_B, C_Y, C_START, NCTL };
static struct { uint16_t w, h; int16_t at[NCTL][2]; } con; static uint16_t *con_px; static int con_new;
void panel_console(FILE *f, int is_new) {
    if (!f) return;
    con_new = is_new; if (fread(&con, sizeof con, 1, f) == 1 && con.w <= 200 && con.h <= 200 && (con_px = malloc(con.w * con.h * 3u)) && fread(con_px, con.w * con.h * 3u, 1, f) != 1) { free(con_px); con_px = NULL; }
    fclose(f);
}
static void keys_page(void) {
    ground(0, 0, 320, 240); slab(2, 2, 316, 236, 794, 700); dark(6, 6, 308, 228, 120); textc(F_BIG, 160, 9, T("CONTROLS"), 0);
    int X = 160 - con.w / 2, Y = 31; if (con_px) for (int y = 0; y < con.h; y++) for (int x = 0; x < con.w; x++) {
        uint32_t a = ((const uint8_t *)(con_px + con.w * con.h))[y * con.w + x], c = con_px[y * con.w + x], d = PX(X + x, Y + y), i = 255 - a;
        PX(X + x, Y + y) = (uint16_t)(((c >> 11) * a + (d >> 11) * i + 127) / 255 << 11 | ((c >> 5 & 63) * a + (d >> 5 & 63) * i + 127) / 255 << 5 | ((c & 31) * a + (d & 31) * i + 127) / 255);
    }
#define LEAD(k, y, s) lead(con.at[k][0] * 2 < con.w && !(con_new && k == C_SELECT) ? 90 : 230, X + con.at[k][0], y, Y + con.at[k][1], T(s))
    LEAD(C_L, 92, "L: TURN"); LEAD(C_STICK, 116, "STICK: CURSOR"); LEAD(C_CROSS, 140, "D-PAD: MAP"); LEAD(C_SELECT, con_new ? 170 : 163, "SELECT: WORLD");
    LEAD(C_R, 88, "R: TURN"); LEAD(C_X, 102, "X: SHAMAN"); LEAD(C_A, 116, "A: CHOOSE, GO"); LEAD(C_B, 130, "B: DESELECT"); LEAD(C_Y, 143, "Y: NEXT TAB"); LEAD(C_START, con_new ? 156 : 163, "START: MENU");
    static const char *const more[5] = {"SELECT + UP OR DOWN: ZOOM", "B ON A PERSON OR BUILDING: ENCYCLOPAEDIA", "PEOPLE TAB: TAP A PICTURE TO CHOOSE ONE,", "HOLD IT TO CHOOSE EVERYONE OF THAT KIND", "TAP TO CLOSE"};
    for (int i = 0; i < 5; i++) textc(F_SMALL, 160, 177 + 11 * i + (i == 4 ? 3 : 0), T(more[i]), 0);
    place(H_SHEET, 0, 0, 320, 240); touched(0, 0, 320, 240);
}
static void saves_page(uint32_t ms) {
    uint32_t h = (uint32_t)sv.saving << 1 | 1; for (int i = 0; i < 8; i++) for (const char *c = sv.name[i]; *c; c++) h = h * 31 + (uint8_t)*c + (uint32_t)i;
    if (was[H_SHEET] != (h | 1)) {
        memset(was, 0, sizeof was); was[H_SHEET] = h | 1; ground(0, 0, 320, 240); slab(2, 2, 316, 236, 794, 700); dark(6, 6, 308, 228, 141); touched(0, 0, 320, 240);
        textc(F_BIG, 160, 9, T(sv.saving ? "SAVE THE GAME" : "LOAD A GAME"), 0);
        for (int i = 0; i < 8; i++) place(H_SLOT + i, 8 + 153 * (i & 1), 31 + 39 * (i >> 1), 151, 37);
        place(H_DO, 8, 190, 200, 42); place(H_UNDO, 212, 190, 100, 42);
    }
    for (int i = 0; i < 8; i++) {
        int lit = i == sv.sel || pressed == H_SLOT + i, over = i == sv.over && ms / 250 & 1, mine = sv.saving && i == 7 && g_set[SET_AUTO], none = mine || !sv.name[i][0] || sv.name[i][0] == '('; const Hit *b = &hit[H_SLOT + i];
        if (!changed(H_SLOT + i, (uint32_t)lit | (uint32_t)over << 1)) continue;
        char n[4]; snprintf(n, sizeof n, "%d", i + 1); slab(b->x, b->y, b->w, b->h, lit ? 812 : none ? 794 : 803, lit ? 700 : none ? 706 : 712); if (none && !lit) dark(b->x + 4, b->y + 4, b->w - 8, b->h - 8, 130); if (over) { rect(b->x + 4, b->y + 4, b->w - 8, 1, RGB(255, 246, 214)); rect(b->x + 4, b->y + b->h - 5, b->w - 8, 1, RGB(255, 246, 214)); }
        textc(F_BIG, b->x + 18, b->y + 11, n, !lit && !none); text(F_SMALL, b->x + 36, b->y + 13, mine ? T("AUTOSAVE") : none ? T("EMPTY") : sv.name[i], !lit && !none); touched(b->x, b->y, b->w, b->h);
    }
    int can = sv.can, at = sv.over == 8 && ms / 250 & 1; if (changed(H_DO, (uint32_t)can << 1 | (uint32_t)(pressed == H_DO) | (uint32_t)at << 2)) { int on = can && pressed != H_DO && !at; slab(8, 190, 200, 42, on ? 803 : 812, on ? 712 : 700); textc(F_BIG, 108, 203, T(sv.saving ? "SAVE HERE" : "LOAD"), on); touched(8, 190, 200, 42); }
    { int on = pressed == H_UNDO || (sv.over == 9 && ms / 250 & 1); if (changed(H_UNDO, on)) { slab(212, 190, 100, 42, on ? 812 : 803, on ? 700 : 712); textc(F_SMALL, 262, 206, T("BACK"), !on); touched(212, 190, 100, 42); } }
}
// The settings of this version (power3ds.c)
static void settings_page(uint32_t ms) {
    static const char *const say[4][3] = {{"OFF", "EVERY 3 MIN"}, {"OFF", "ON"}, {"NEVER", "AFTER 30 S", "AFTER 2 MIN"}, {"OFF", "ON"}}, *const name[4] = {"AUTOSAVE TO SLOT 8", "SAVE THE BATTERY", "BOTTOM SCREEN GOES DARK", "FRAME COUNTER"};
    if (!was[H_SHEET]) {
        was[H_SHEET] = 1; ground(0, 0, 320, 240); slab(2, 2, 316, 236, 794, 700); dark(6, 6, 308, 228, 141); touched(0, 0, 320, 240);
        textc(F_BIG, 160, 9, T("SETTINGS"), 0); for (int i = 0; i < 4; i++) place(H_ROW + i, 8, 31 + 32 * i, 304, 30);
        textc(F_SMALL, 160, 176, T("THE BATTERY LASTS LONGEST WITH A DARKER"), 0); textc(F_SMALL, 160, 187, T("SCREEN AND NO WI-FI: HOME MENU, TOP LEFT"), 0);
        place(H_UNDO, 212, 202, 100, 32);
    }
    for (int i = 0; i < 4; i++) {
        int v = i < NSET ? g_set[i] : show_fps != 0, on = v != 0, p = pressed == H_ROW + i, y = 31 + 32 * i; if (!changed(H_ROW + i, (uint32_t)v << 1 | (uint32_t)p)) continue;
        slab(8, y, 304, 30, p ? 812 : 803, p ? 700 : 712); text(F_SMALL, 18, y + 10, T(name[i]), !p);
        slab(206, y + 3, 102, 24, on ? 812 : 794, on ? 700 : 706); textc(F_SMALL, 257, y + 10, T(say[i][v]), !on); touched(8, y, 304, 30);
    }
    time_t t = time(NULL); struct tm *tm = localtime(&t); static int mn; mn = tm->tm_hour * 60 + tm->tm_min; (void)ms;
    if (changed(H_BATTERY, (uint32_t)(g_bat + 1) << 13 | (uint32_t)g_charging << 12 | (uint32_t)mn)) {
        char b[64]; int k = snprintf(b, sizeof b, "%d:%02d", mn / 60, mn % 60); if (g_bat >= 0) snprintf(b + k, sizeof b - (size_t)k, "   %s %d%%%s", T("BATTERY"), g_bat, g_charging ? " +" : "");
        ground(8, 202, 200, 32); dark(8, 202, 200, 32, 141); textc(F_SMALL, 108, 213, b, 0); touched(8, 202, 200, 32);
    }
    if (changed(H_UNDO, pressed == H_UNDO)) { int on = pressed == H_UNDO; slab(212, 202, 100, 32, on ? 812 : 803, on ? 700 : 712); textc(F_SMALL, 262, 213, T("BACK"), !on); touched(212, 202, 100, 32); }
}
int plat_menu_open(void);
int panel_needed(void) { return page_was || panel_box(-1, -1) || panel_space() || plat_menu_open() || (g_bat_low && panel_ms() - (uint32_t)g_bat_low < 15000); }      // this screen has something to say
static int full_page(uint32_t ms) {
    int p = menu_saves(&sv) ? 1 : sheet ? 1 + sheet : 0;
    if (p != page_was) { page_was = p; memset(was, 0, sizeof was); pressed = -1; ncell = 0; for (int i = 0; i < NHIT; i++) place(i, 0, 0, 0, 0); if (p == 2) keys_page(); }
    if (p == 1) saves_page(ms); else if (p == 3) settings_page(ms);
    return p;
}

static void pad_screen(uint32_t ms) {               // menus and films: the stylus moves the cursor
    if (!was[H_PAD]) {
        for (int i = 0; i < NHIT; i++) place(i, 0, 0, 0, 0);
        ground(0, 0, 320, 240); place(H_PAD, 6, 6, 308, 182); place(H_LEFT, 6, 194, 100, 40); place(H_RIGHT, 110, 194, 100, 40); place(H_BACK, 214, 194, 100, 40);
        slab(6, 6, 308, 182, 812, 700); dark(10, 10, 300, 174, 150);
        touched(0, 0, 320, 240); was[H_PAD] = 1;
    }
    // While the main menu is there: controls, frame counter and, with the Polish texts on the card, the language
    static uint32_t pages, t_page; if (g_menu_pages != pages) { pages = g_menu_pages; t_page = ms | 1; }
    int menu = t_page && (ms | 1) - t_page < 500, lang = menu && language_choice();
    if (changed(H_LANG, (uint32_t)menu | (uint32_t)polish() << 1 | (uint32_t)(pressed == H_LANG) << 2 | (uint32_t)(pressed == H_LANG2) << 3 | (uint32_t)(pressed == H_KEYS) << 4 | (uint32_t)(pressed == H_FPS) << 6)) {
        fill(10, 10, 300, 174, 700); dark(10, 10, 300, 174, 150); touched(10, 10, 300, 174); place(H_KEYS, 62, 88, menu ? 97 : 0, 30); place(H_FPS, 161, 88, menu ? 97 : 0, 30);
        textc(F_BIG, 160, menu ? 38 : 74, "Populous", 0); textc(F_SMALL, 160, menu ? 62 : 104, T("SLIDE TO MOVE THE CURSOR, TAP TO CLICK"), 0);
        if (menu) for (int k = 0; k < 2; k++) { int on = pressed == (k ? H_FPS : H_KEYS), x = 62 + 99 * k; slab(x, 88, 97, 30, on ? 812 : 803, on ? 700 : 712); textc(F_SMALL, x + 48, 98, T(k ? "SETTINGS" : "CONTROLS"), !on); }
        for (int k = 0; k < 2; k++) {
            int x = 62 + 99 * k, on = k == polish() || pressed == H_LANG + k; place(H_LANG + k, x, 146, lang ? 97 : 0, 30); if (!lang) continue;
            slab(x, 146, 97, 30, on ? 812 : 803, on ? 700 : 712); textc(F_SMALL, x + 48, 156, k ? "POLSKI" : "ENGLISH", !on);
        }
        if (lang) textc(F_SMALL, 160, 131, T("LANGUAGE"), 0);
    }
    static const char *const n[3] = {"CLICK", "RIGHT CLICK", "BACK"};
    for (int k = 0; k < 3; k++) if (changed(H_LEFT + k, pressed == H_LEFT + k)) {
        int on = pressed == H_LEFT + k, x = hit[H_LEFT + k].x;
        slab(x, 194, 100, 40, on ? 812 : 803, on ? 700 : 712); textc(F_SMALL, x + 50, 208, T(n[k]), !on); touched(x, 194, 100, 40);
    }
}

int panel_load(const char *data) {           // the graphics, once
    char p[1100]; snprintf(p, sizeof p, "%s/pal0-0.dat", data);
    FILE *f = fopen(p, "rb"); uint8_t c[1024];
    if (!f) return 0;
    if (fread(c, 1, 1024, f) != 1024) { fclose(f); return 0; }
    fclose(f);
    for (int i = 0; i < 256; i++) { pal[i] = RGB(c[i * 4], c[i * 4 + 1], c[i * 4 + 2]); lum[i] = c[i * 4] + c[i * 4 + 1] + c[i * 4 + 2] > 330; }
    for (int i = 0; i < NFILE; i++) {
        snprintf(p, sizeof p, "%s/%s", data, fname[i]); uint8_t h[8];
        if (!(f = fopen(p, "rb")) || fread(h, 1, 8, f) != 8) return 0;
        uint32_t n = h[4] | h[5] << 8 | (uint32_t)h[6] << 16;
        files[i].head = malloc(n * 8); files[i].s = calloc(n, sizeof(Spr *)); 
        if (!files[i].head || !files[i].s || fread(files[i].head, 8, n, f) != n) return 0;
        fseek(f, 0, SEEK_END); files[i].size = (uint32_t)ftell(f); files[i].n = n; files[i].f = f;
        // a console opens only 15 files at once for a program (runtime/fileio.c): the small ones are read whole, only the two big ones stay open
#ifndef PANEL_PC
        if (files[i].size <= 65536) { char *m = malloc(files[i].size); FILE *k = NULL; rewind(f); if (m && fread(m, 1, files[i].size, f) == files[i].size && (k = fmemopen(m, files[i].size, "rb"))) { fclose(f); files[i].f = k; } else free(m); }
#endif
    }
    { extern void *linearAlloc(size_t); uint32_t n = files[F_UNIT].size; units = linearAlloc(n);
      if (units && !fseek(files[F_UNIT].f, 0, SEEK_SET)) units_n = (uint32_t)fread(units, 1, n, files[F_UNIT].f); }
#ifdef SLOWTEST
    { int old_way(void); if (!old_way()) signs_load(); }
#else
    signs_load();
#endif
    static const uint16_t need[][2] = {{354, 413}, {676, 681}, {690, 693}, {700, 700}, {706, 706}, {712, 712}, {794, 820}, {875, 875}, {1028, 1054}};
    for (size_t k = 0; k < sizeof need / sizeof need[0]; k++) for (int i = need[k][0]; i <= need[k][1]; i++) spr(F_UI, i);
    if (!(a_st = whole(data, "VSTART-0.ANI", &n_st, 4)) || !(a_fr = whole(data, "VFRA-0.ANI", &n_fr, 8)) || !(a_el = whole(data, "VELE-0.ANI", &n_el, 10))) return 0;
    for (int i = 0; i < 96; i++) for (int k = 0; k < 4; k++) spr(F_BIG + k, i);
    return 1;
}

// once per frame, in the game's thread; returns 1 and the rectangle that changed
int panel_update(int in_mission, uint32_t ms, int r[4]) {
    if (!files[NFILE - 1].f) return 0;
    if (in_mission != mission || (!in_mission && !page_was && !was[H_PAD])) { mission = in_mission; memset(was, 0, sizeof was); pressed = -1; ncell = 0; land_row = land_n = zoom = 0; reading = 0; if (order >= 0) set_order(-1);
        sheet = in_mission && GOBJ(0x849c6ddu) && *GOBJ(0x849c6ddu) == 0x4f; }      // the tutorial begins with what the buttons do
    dx0 = 320; dy0 = 240; dx1 = dy1 = 0;
    if (full_page(ms)) ;
    else if (!mission) pad_screen(ms);
    else {
        static uint32_t t_dots, t_map; int fresh = !was[H_MAP];
        if (!was[H_MAP]) {
            for (int i = 0; i < NHIT; i++) place(i, 0, 0, 0, 0);
            ground(0, 0, 320, 240);
            memset(land, 0, sizeof land); map_rows(128);
            for (int k = 0; k < 4; k++) blit(spr(F_UI, 690 + k), k & 1 ? 52 : 2, k & 2 ? 51 : 2, 0);
            // the opening is where the four pieces are transparent
            for (int x = 0; x < MW; x++) {
                int a = MH, b = 0;
                for (int y = 0; y < MH; y++) { int k = (x >= 50) + 2 * (y >= 49); const Spr *s = spr(F_UI, 690 + k); int sx = x - 50 * (k & 1), sy = y - 49 * (k >> 1);
                    if (s->d && sx < s->w && sy < s->h && !s->d[sy * s->w + sx]) { if (y < a) a = y; b = y + 1; } }
                span0[x] = (uint8_t)(a > b ? b : a); span1[x] = (uint8_t)b;
            }
            place(H_MAP, MX, MY, MW, MH); place(H_SHAMAN, 2, 104, 100, 46); place(H_WORLD, 2, 152, 49, 42); place(H_BASE, 53, 152, 49, 42); place(H_PAUSE, 2, 196, 49, 42); place(H_MENU, 53, 196, 49, 42);
            touched(0, 0, 320, 240); t_dots = t_map = ms - 1000;
        }
        map_rows(2);
        if (ms - t_dots >= 700) { t_dots = ms; map_dots(); was[H_MAP] = 0; }
        if (ms - t_map >= 120 && (changed(H_MAP, G32(PL + 0x24) ^ (uint32_t)G16(PL + 0x32) << 8) || ms - t_map >= 700)) { t_map = ms; map_draw(); }
        if (!was[H_MAP]) was[H_MAP] = 1;
        uint32_t s = G32(PL + 0x89d); const uint8_t *o = s ? GOBJ(s) : NULL; int hp = -1; if (o && (o[0x2a] != 1 || o[0x2b] != 7 || o[0x2f] != G8(0x884c88u))) o = NULL;
        if (o) { int m = *(const int16_t *)(o + 0x6c), c = *(const int16_t *)(o + 0x6e); hp = m > 0 && c > 0 ? c >= m ? 45 : c * 45 / m : 0; }
        find_tribes(); if (changed(H_SHAMAN, (uint32_t)(hp + 1) * 2 + (pressed == H_SHAMAN))) { shaman(hp); was[H_PIC] = was[H_TRIBE] = was[H_BACK] = 0; }
        { uint32_t v = 0, dim = 0; for (int i = 0; i < ntribe; i++) { dim |= (uint32_t)(tribe_dying(tribe[i]) && (ms / 160 & 1)) << i; v = v << 3 | (uint32_t)tribe[i] << 1 | 1; } if (changed(H_TRIBE, v << 8 | dim << 4 | (uint32_t)(pressed >= H_TRIBE && pressed < H_TRIBE + 3 ? pressed - H_TRIBE + 1 : 0))) tribes(dim); }
        uint32_t sst = ms / 350 & 3; if (changed(H_PIC, o ? calm[sst] : 9u)) shaman_pic(o != NULL, sst);
        if (changed(H_WORLD, pressed == H_WORLD)) button(H_WORLD, "WORLD", 875);
        if (changed(H_BASE, pressed == H_BASE)) button(H_BASE, "BASE", 676);
        if (changed(H_PAUSE, pressed == H_PAUSE)) button(H_PAUSE, "PAUSE", 0);
        if (changed(H_MENU, pressed == H_MENU)) button(H_MENU, "MENU", 0);
        { int hp_ = panel_help(); if (hp_ && tab != TAB_HELP) { tab_was = tab; tab = TAB_HELP; } else if (!hp_ && tab == TAB_HELP) tab = tab_was; }
        if (was[H_TAB] != (uint32_t)tab * 2 + 1) { tabs(); was[H_TAB] = 0; WAS_STRIP = 0; cells(); was[H_TAB] = (uint32_t)tab * 2 + 1; reading = 0; for (int h = H_TEXT; h <= H_CLOSE; h++) place(h, 0, 0, 0, 0); }
        gather();
        // something was won: its page opens, and the strip tells its name
        static uint32_t had_s, had_b; static uint32_t t_won; static char won[32]; uint32_t hs = 0, hb = 0;
        for (int i = 1; i < 22; i++) if (spell_state(i) == 1) hs |= 1u << i;
        for (int i = 0; i < 9; i++) if (bld_state(bld[i].model) == 1) hb |= 1u << i;
        if (fresh) t_won = 0; else if (hs & ~had_s || hb & ~had_b) {
            t_won = ms | 1; int k = 0; const char *nm; if (hs & ~had_s) { while (!((hs & ~had_s) >> k & 1)) k++; nm = spell_name[k]; tab = TAB_SPELLS; } else { while (!((hb & ~had_b) >> k & 1)) k++; nm = bld[k].name; tab = TAB_BUILD; }
            nm = T(nm); int i = 0; for (; nm[i] && i < 24; i++) won[i] = upper(nm[i]); won[i] = 0;
        }
        had_s = hs; had_b = hb; if (t_won && ms - t_won > 8000) t_won = 0;
        if (reading) {
            if (changed(H_TEXT, (uint32_t)(pressed >= H_TEXT && pressed <= H_CLOSE ? pressed : 0) | (uint32_t)cur.num << 8) || at_part) show_news();
        } else cells();
        int ss = sel_spell(), sb = sel_bld(), box = panel_box(-1, -1); static uint32_t t_pic; int step = ms / 160 != t_pic; t_pic = ms / 160;
        for (int i = 0; i < ncell && !reading; i++) {
            uint32_t p = pressed == H_CELL + i; int c = cell[i].id;
            if (tab == TAB_SPELLS) {
                uint32_t t = 0x5a0eb0u + 62u * (uint32_t)c, cost = G32(t + 4), part = cost ? (uint32_t)((uint64_t)G32(PL + 0x969 + 4u * (uint32_t)c) * (hit[H_CELL + i].w > 100 ? 8u : 3u) / cost) : 0;
                if (changed(H_CELL + i, p | (uint32_t)(c == ss) << 1 | (uint32_t)(G8(P2 + 0x14 + (uint32_t)c) & 15) << 2 | part << 9 | (uint32_t)charging(c) << 6 | (uint32_t)chg << 7)) spell_card(i, c == ss);
            } else if (tab == TAB_BUILD) { int on = sb && bld[c].model == sb; if (changed(H_CELL + i, p | (uint32_t)on << 1)) bld_card(i, on); }
            else if (tab == TAB_HELP) { if (changed(H_CELL + i, p)) help_card(i); }
            else if (tab == TAB_ORDERS) { if (changed(H_CELL + i, p | (uint32_t)(c == order) << 1)) order_card(i, c == order); }
            else { int n = count_of(people[c].type); if (changed(H_CELL + i, p | (uint32_t)n << 1)) people_card(i, n); else if (n && step) people_pic(i, n, ms / 160); }
        }
        int most = (int)G32(PL + 0x961), now = (int)G32(PL + 0x95d), mana = most > 0 && now > 0 ? (int)((int64_t)now * 62 * 256 / ((int64_t)most * 456)) : 0; if (mana > 62) mana = 62; if (changed(H_BACK, (uint32_t)mana)) mana_bar(mana);
        char a[32], b[32];
        if (tab != TAB_SPELLS || reading) chg = 0;
        if (t_nobody && ms - t_nobody > 2500) t_nobody = 0;
        int save_busy(void); extern volatile int g_save_failed; extern int g_home_waits; int bad = g_save_failed && ms - (uint32_t)g_save_failed < 15000, saving = bad || save_busy();
        int low = g_bat_low && ms - (uint32_t)g_bat_low < 15000; if (low) saving = 1;
        int nobody = t_nobody != 0, fly = panel_flyby(), end = panel_space(), plain = !box && !fly && !end && tab != TAB_HELP && order < 0 && !t_won && !chg && !nobody && !saving, clk = pressed == H_CLICK || pressed == H_CHARGE;
        int sp = plain && tab == TAB_SPELLS && !reading && ncell > 0, most_msg = sp ? 4 : 7;      // the switch for the mana stands at the right of the messages
        place(H_SKIP, 110, 200, fly ? 203 : 0, 33); place(H_CLICK, 110, 200, fly || plain || box || chg || nobody ? 0 : 203, 33); if (chg && !fly && !box && !end) place(H_CHARGE, 110, 200, 203, 33); else place(H_CHARGE, 228, 200, sp ? 85 : 0, 33); place(H_OK, 110, 200, box ? 203 : 0, 33); int opts = !box && !fly && !end && tab != TAB_HELP && plat_menu_open(); place(H_SETS, 110, 200, opts ? 203 : 0, 33); if (opts) { place(H_CLICK, 0, 0, 0, 0); place(H_CHARGE, 0, 0, 0, 0); plain = 0; }
        for (int i = 0; i < 7; i++) place(H_MSG + i, 110 + 29 * i, 200, plain && i < nnews && i < most_msg ? 28 : 0, 33);
        const char *tap = ""; b[0] = 0;
        if (end) { snprintf(a, sizeof a, "%s", T("THE MAP IS OVER")); tap = "TAP OR A"; }
        else if (tab == TAB_HELP) { snprintf(a, sizeof a, "%s", T("HELP")); tap = "D-PAD: LINKS, A: OPEN"; }
        else if (fly) { snprintf(a, sizeof a, "%s", T("FLYBY")); tap = "X OR TAP TO SKIP"; }
        else if (order == O_ATTACK) { snprintf(a, sizeof a, "%s", T("ATTACK")); tap = "A ON THE ENEMY"; }
        else if (order == O_PATROL) { snprintf(a, sizeof a, "%s", T("PATROL")); tap = points ? "A: ONE MORE POINT, B: DONE" : "A: WHERE TO, B: CANCEL"; }
        else if (order == O_QUEUE) { snprintf(a, sizeof a, "%s", T("QUEUE")); tap = points ? "A: THE NEXT ONE, B: DONE" : "A ON EACH TARGET"; }
        else if (low && !bad && !chg) { snprintf(a, sizeof a, T("BATTERY: %d%%"), g_bat); tap = save_busy() ? "SAVING, DO NOT SWITCH OFF YET" : "TIME FOR THE CHARGER"; }
        else if (saving && !chg) { snprintf(a, sizeof a, "%s", T(bad ? "THE GAME IS NOT SAVED" : "SAVING")); tap = bad ? "IS THE CARD FULL?" : g_home_waits ? "THEN COMES THE HOME MENU" : "DO NOT SWITCH OFF YET"; }
        else if (nobody) { snprintf(a, sizeof a, "%s", T("CHOOSE PEOPLE FIRST")); }
        else if (chg) { snprintf(a, sizeof a, "%s", T("TAP A SPELL: CHARGE IT OR NOT")); tap = "TAP HERE WHEN DONE"; }
        else if (t_won) { snprintf(a, sizeof a, T("NEW: %s"), won); tap = ""; }
        else a[0] = 0;
        snprintf(b, sizeof b, "%s", *tap ? T(tap) : "");
        uint32_t v = (uint32_t)fly << 31 ^ (uint32_t)clk << 30 ^ (uint32_t)(order + 1) << 27 ^ (uint32_t)end << 26 ^ (t_won ? 0x155u << 14 : 0) ^ (tab == TAB_HELP ? 0x2a5u << 13 : 0) ^ (uint32_t)points * 0x101u ^ (chg ? 0x3u << 10 : 0) ^ (nobody ? 0x5u << 10 : 0) ^ (low ? 0x77u << 12 ^ (uint32_t)save_busy() << 11 : 0) ^ (saving ? bad ? 0x37u << 9 : g_home_waits ? 0x35u << 9 : 0x33u << 9 : 0); if (!v) v = 1;
        static uint32_t step_was; uint32_t mst = ms / 110; int hopping = mst != step_was; step_was = mst;
        if (box) {
            uint32_t p = 0x50000000u | (uint32_t)(pressed == H_OK) << 1 | (ms / 500 & 1) << 2 | 1; int on = pressed == H_OK || (ms / 500 & 1);
            if (WAS_STRIP != p) { WAS_STRIP = p; ground(110, 200, 203, 33); slab(110, 200, 203, 33, on ? 812 : 803, on ? 700 : 712); textc(F_BIG, 211, 208, T("A: GO ON"), !on); touched(110, 200, 203, 33); }
        } else if (opts) {
            uint32_t p = 0x60000000u | (uint32_t)(pressed == H_SETS) << 1 | 1; int on = pressed == H_SETS;
            if (WAS_STRIP != p) { WAS_STRIP = p; ground(110, 200, 203, 33); slab(110, 200, 203, 33, on ? 812 : 803, on ? 700 : 712); textc(F_BIG, 211, 208, T("SETTINGS"), !on); touched(110, 200, 203, 33); }
        } else if (plain) {         // nothing to say about a spell or an order: the messages
            uint32_t p = 0x40000000u | (uint32_t)sp << 9 | (uint32_t)nnews << 1 | 1; if (WAS_STRIP != p) { WAS_STRIP = p; ground(110, 200, 203, 33); touched(110, 200, 203, 33); for (int i = 0; i < 7; i++) was[H_MSG + i] = 0; was[H_CHARGE] = 0; if (!nnews) textc(F_SMALL, sp ? 168 : 211, 211, T("NO MESSAGES"), 0); }
            if (sp && changed(H_CHARGE, clk)) { slab(228, 200, 85, 33, clk ? 812 : 803, clk ? 700 : 712); textc(F_SMALL, 270, 211, T("CHARGING"), !clk); touched(228, 200, 85, 33); }
            for (int i = 0; i < most_msg && i < nnews; i++) { int fresh = !(news[i].flags & 2); if (changed(H_MSG + i, (uint32_t)news[i].num << 8 | (uint32_t)news[i].slot << 3 | (uint32_t)fresh << 2 | (uint32_t)(pressed == H_MSG + i) << 1 | (uint32_t)(reading && cur.slot == news[i].slot)) || (fresh && hopping)) msg_icon(i, mst); }
        } else if (WAS_STRIP != v) { WAS_STRIP = v; strip(a, b, clk); }
    }
    if (dx1 <= dx0) return 0;
    r[0] = dx0 < 0 ? 0 : dx0; r[1] = dy0 < 0 ? 0 : dy0; r[2] = dx1 > 320 ? 320 : dx1; r[3] = dy1 > 240 ? 240 : dy1; return 1;
}
const uint16_t *panel_pixels(void) { return cv; }

// ---------------- stylus ----------------
int panel_skip_part(void) { return H_SKIP; }
int panel_box_part(void) { return H_OK; }
int panel_click_part(void) { return H_CLICK; }
int panel_hit(int x, int y) {                // the gaps belong to the nearest part
    enum { TOP = H_KEYS - H_TRIBE + 1 }; for (int k = 0; k < NHIT + TOP; k++) { int i = k < TOP ? H_TRIBE + k : k - TOP; if (hit[i].w && x >= hit[i].x - 1 && x <= hit[i].x + hit[i].w && y >= hit[i].y - 1 && y <= hit[i].y + hit[i].h) return i; }
    return -1;
}
int panel_kind(int h) { return h == H_PAD ? PK_PAD : h == H_LEFT || h == H_CLICK ? PK_LEFT : h == H_RIGHT ? PK_RIGHT : PK_TAP; }
int panel_slides(int x, int y) { return mission && !page_was && x >= 105 && y >= 37; }   // the stylus moves the cursor from here
int panel_map(int h) { return h == H_MAP; }
int panel_holds(int h) { return (tab == TAB_SPELLS || tab == TAB_ORDERS || tab == TAB_PEOPLE) && h >= H_CELL && h < H_PAD; }
void panel_press(int h) { pressed = h == H_MAP || (h >= H_TAB && h < H_CELL) ? -1 : h; }

static void widget_call(uint32_t fn, uint32_t arg) {   // the game's click functions only read the argument of their widget
    static uint32_t w; if (!w) w = guest_alloc(0x80);
    guest_set(w + 0x63, arg); guest(fn, 1, w);
}
void panel_tab_next(void) { if (mission && tab != TAB_HELP) { set_order(-1); tab = (tab + 1) % NTAB; } }
// what a tap does; in the game's thread between two frames. down: on touching, otherwise on letting go. held: for a while
void panel_action(int h, int x, int y, int down, int held) {
    if (h == H_BACK) { if (!down) panel_key(0x01, 0x1B); return; }
    if (h == H_OK) {
        if (!down && panel_box(-1, -1)) { const uint8_t *r = GOBJ(0x849bbbfu + 16u * (uint32_t)box_ok); guest(0x469460u, 2, (panel_rd32(r) + panel_rd32(r + 8)) / 2, (panel_rd32(r + 4) + panel_rd32(r + 12)) / 2); }
        return;
    }
    if (h == H_SHEET) { if (!down) sheet = 0; return; }
    if (h >= H_SLOT && h <= H_UNDO && !(h == H_UNDO && page_was == 3)) { if (!down) menu_saves_press(h == H_DO ? 8 : h == H_UNDO ? 9 : h - H_SLOT); return; }
    if (h == H_KEYS) { if (!down) sheet = 1; return; }
    if (h == H_FPS || h == H_SETS) { if (!down) sheet = 2; return; }
    if (h >= H_ROW && h < H_ROW + 4) { if (!down) { if (h - H_ROW < NSET) set_next(h - H_ROW); else show_fps = !show_fps; } return; }      // plat3ds.c remembers the counter
    if (h == H_UNDO) { if (!down) sheet = 0; return; }
    if (h == H_LANG || h == H_LANG2) { if (!down) { panel_language(h == H_LANG2 ? 21 : 9); memset(was, 0, sizeof was); } return; }
    if (!mission) return;
    if (h == H_SKIP) { if (!down && panel_flyby()) guest(0x4da960u, 0); return; }
    if (h == H_MAP) {                        // held: x, y are how far the map has been pulled
        if (down) grab = cam(); else if (held) map_go(grab, -x, y); else map_go(cam(), x - MX - MW / 2, MH / 2 - (y - MY));
        return;
    }
    if (order >= 0 && h != H_CLICK && !(tab == TAB_ORDERS && h >= H_CELL && h < H_PAD) && h != H_WORLD && h != H_BASE) set_order(-1);      // the player has gone on to something else
    if (h >= H_TAB && h < H_CELL) { if (down) { if (reading) close_news(); if (tab == TAB_HELP) { tab_was = h - H_TAB; help_do(-2); } else tab = h - H_TAB; } return; }
    if (down) return;
    static uint32_t t_sh;
    switch (h) {
    case H_SHAMAN: { uint32_t t = panel_ms(); if (t - t_sh < 700) panel_key(0x34, 0xBE); else widget_call(0x4051f0u, 7); t_sh = t; break; }   // twice: go to her
    case H_CHARGE: chg = !chg; break;
    case H_WORLD: panel_key(0x1C, 0x0D); break;
    case H_BASE: panel_key(0x23, 0x48); break;
    case H_PAUSE: panel_key(0x19, 0x50); break;
    case H_MENU: panel_key(0x01, 0x1B); break;
    case H_NEWS: if (reading) close_news(); else { int i = 0; while (i < nnews && news[i].flags & 2) i++; read_news(i < nnews ? i : 0); } break;     // the newest unread one
    case H_MSG: case H_MSG + 1: case H_MSG + 2: case H_MSG + 3: case H_MSG + 4: case H_MSG + 5: case H_MSG + 6: { int i = h - H_MSG; if (i >= nnews || (reading && cur.slot == news[i].slot)) close_news(); else read_news(i); break; }
    case H_TRIBE: case H_TRIBE + 1: case H_TRIBE + 2: { int t = h - H_TRIBE; if (t < ntribe) widget_call(0x401750u, (uint32_t)(tribe[t] < G8(0x884c88u) ? tribe[t] + 1 : tribe[t])); break; }      // the game counts the others from 1
    case H_TEXT: at_part = 1; break;
    case H_OLDER: { int i = 0; while (i < nnews && (int16_t)(news[i].num - cur.num) >= 0) i++; read_news(i < nnews ? i : 0); break; }
    case H_CLOSE: close_news(); break;
    case H_DELETE: { uint32_t m = MSG + cur.slot * 45u; if (G8(m + 0x20) && G16(m + 0x1c) == cur.num) guest(0x48dd30u, 1, (uint32_t)cur.slot); close_news(); break; }
    case H_PLACE: {
        static uint32_t at; if (!at) at = guest_alloc(8);
        guest_set(at, (uint32_t)((cur.x & 0xfe) + 1) << 8 | (uint32_t)((cur.x >> 8 & 0xfe) + 1) << 24); guest(0x422ac0u, 3, at, (uint32_t)cur.turn, 0u); break; }
    default: {
        int i = h - H_CELL;
        if (i < 0 || i >= ncell || cell[i].state == 4 || !cell[i].state) break;
        if (tab == TAB_SPELLS) { uint32_t slot = 0; while (slot < 20 && G8(0x7fda58u + slot) != cell[i].id) slot++; widget_call(held || chg ? 0x402910u : 0x402880u, slot); }   // held: charge it or not
        else if (tab == TAB_BUILD) widget_call(0x401bd0u, bld[cell[i].id].model);
        else if (tab == TAB_HELP) { if (helps[cell[i].id].page < -2) sheet = -2 - helps[cell[i].id].page; else help_do(helps[cell[i].id].page); }
        else if (tab == TAB_ORDERS) { int o = cell[i].id;
            if (o == O_ATTACK || o == O_PATROL || o == O_QUEUE) { if (order == o) set_order(-1); else if (!G32(PL + 0x931)) { set_order(-1); t_nobody = panel_ms() | 1; } else set_order(o); }
            else if (order >= 0 && (set_order(-1), 0)) ;
            else if (o == O_GUARD) panel_key(0x22, 0x47); else if (o == O_RELEASE) panel_key(0x31, 0x4E); else if (o == O_HELP) panel_key(0x3B, 0x70);
            else { int g = o - O_GROUP; if (held) { set_order(-1); panel_mods(1); } panel_key(2 + g, 0x31 + g); if (held) panel_mods(0); }
        }
        else if (held) { if (G16(0x884c59u) != 2) guest(0x46a080u, 4, 1u, 0u, (uint32_t)people[cell[i].id].type, 0u); }       // all of them, as with Shift in the original
        else widget_call(0x4051f0u, people[cell[i].id].type);
    } }
}
