// The menus (640x480), drawn by what changed. The game redraws the whole picture every frame: background, texts, two
// lights blended over it. Here 4df3c0, which does that, is done in C and its three drawing functions only write a list.
// The list is compared with the one before, and only tiles of 16x16 pixels where something differs are drawn again,
// copied to the visible surface (ddraw.c) and put on the screen (plat3ds.c).
#include "ddraw.h"
#include <unistd.h>
#define V(a) rd32(GA(a))

typedef struct { uint32_t spr, data, tab; int16_t x, y, w, h; uint8_t kind, inv; } Item;   // kind 0: light, 1: opaque, 2, 3: blended
#define MAXI 6000
static Item *cur, *old; static int n_cur, n_old, rec, odd;
static uint32_t sum_old;
Tiles g_menu_tiles;         // for ddraw.c: the surface drawn here, and which tiles were touched

static void add(int kind, int inv, uint32_t tab, int x, int y, uint32_t spr) {
    if (n_cur >= MAXI) { odd = 1; return; }
    Item *i = &cur[n_cur++]; memset(i, 0, sizeof *i);
    i->kind = (uint8_t)kind; i->inv = (uint8_t)inv; i->tab = tab; i->x = (int16_t)x; i->y = (int16_t)y;
    i->spr = spr; i->data = rd32(spr); i->w = (int16_t)rd16(spr + 4); i->h = (int16_t)rd16(spr + 6);
}
#define A(n) rd32(R->esp + 4 + 4 * (n))
void menu_light(CPU *R, void (*orig)(CPU *)) {   // 4e0000(x, y, sprite, brighter)
    if (!rec) { orig(R); return; }
    add(0, !A(3), V(0x96cf04u), (int)A(0), (int)A(1), A(2)); R->esp += 4;
}
void menu_shade(CPU *R, void (*orig)(CPU *)) {   // 4e0110(x, y, sprite)
    if (!rec) { orig(R); return; }
    add(0, 0, V(0x96cf08u), (int)A(0), (int)A(1), A(2)); R->esp += 4;
}
void menu_sprite(CPU *R, void (*orig)(CPU *)) {  // 50edd0(x, y, sprite), used everywhere
    if (!rec || V(0x9735ecu) != V(0x96cef8u)) { orig(R); return; }   // the picture of the cursor is made in between, elsewhere
    uint32_t fl = V(0x9735dcu);
    if (fl & 3 || V(0x9735a8u) || V(0x9735acu)) odd = 1;
    int k = fl & 8 ? 2 : fl & 16 ? 3 : 1;
    add(k, 0, k > 1 ? V(0x973610u) : 0, (int)A(0), (int)A(1), A(2)); R->esp += 4;
}

// where the rows of a big sprite start
static struct { uint32_t data; uint32_t *row; int h; } idx[24];
static const uint8_t *rows(const Item *it, int first) {
    const uint8_t *s = PTR(it->data);
    if (it->h > 48) {
        int k = (int)(it->data >> 3) % 24;
        if (idx[k].data != it->data || idx[k].h != it->h) {
            free(idx[k].row); idx[k].row = malloc(4u * (uint32_t)it->h); idx[k].data = it->data; idx[k].h = it->h;
            const uint8_t *p = s;
            for (int y = 0; y < it->h; y++) { idx[k].row[y] = (uint32_t)(p - s); for (int8_t c; (c = (int8_t)*p++); ) if (c > 0) p += c; }
        }
        return s + idx[k].row[first];
    }
    while (first--) for (int8_t c; (c = (int8_t)*s++); ) if (c > 0) s += c;
    return s;
}
static void put(const Item *it, uint8_t *mem, int pitch, int x0, int y0, int x1, int y1) {   // inside x0..x1, y0..y1
    int bot = it->y + it->h; if (!it->kind && bot >= 480) bot = 479;   // the light leaves out the last line of the screen
    if (bot > y1) bot = y1;
    int y = it->y < y0 ? y0 : it->y; if (y >= bot || it->x >= x1 || it->x + it->w <= x0) return;
    const uint8_t *s = rows(it, y - it->y), *tab = it->tab ? PTR(it->tab) : NULL; int kind = it->kind, inv = it->inv;
    for (; y < bot; y++) {
        uint8_t *line = mem + y * pitch; int x = it->x;
        for (int8_t c; (c = (int8_t)*s++); ) {
            if (c < 0) { x -= c; continue; }
            int a = x < x0 ? x0 - x : 0, b = x + c > x1 ? x1 - x : c; uint8_t *d = line + x; x += c;
            if (a < b) {
                const uint8_t *q = s + a, *e = s + b; d += a;
                if (kind == 1) { if (e - q >= 16) memcpy(d, q, (size_t)(e - q)); else while (q < e) *d++ = *q++; }
                else if (kind == 3) for (; q < e; q++, d++) *d = tab[*d << 8 | *q];
                else if (inv) for (; q < e; q++, d++) *d = tab[(63 - (int8_t)*q) * 256 + *d];
                else for (; q < e; q++, d++) *d = tab[(int8_t)*q * 256 + *d];
            }
            s += c;
        }
    }
}

static int touch(Tiles *t, int x, int y, int w, int h) {
    if (x < 0) { w += x; x = 0; } if (y < 0) { h += y; y = 0; }
    if (x + w > 640) w = 640 - x; if (y + h > 480) h = 480 - y;
    if (w <= 0 || h <= 0) return 0;
    uint64_t m = ((2ull << ((x + w - 1) >> 4)) - 1) & ~((1ull << (x >> 4)) - 1);
    for (int r = y >> 4; r <= (y + h - 1) >> 4; r++) t->row[r] |= m;
    return 1;
}
void tiles_add(Tiles *t, int x, int y, int w, int h) { touch(t, x, y, w, h); }
int tiles_next(Tiles *t, int *x, int *y, int *w, int *h) {   // takes the next rectangle out, in pixels; 0: none left
    for (int r = 0; r < 30; r++) if (t->row[r]) {
        uint64_t v = t->row[r]; int a = __builtin_ctzll(v), b = a; while (b < 40 && v >> b & 1) b++;
        uint64_t m = ((1ull << b) - 1) & ~((1ull << a) - 1); int e = r;
        while (e < 30 && (t->row[e] & m) == m) t->row[e++] &= ~m;
        *x = a * 16; *y = r * 16; *w = (b - a) * 16; *h = (e - r) * 16; return 1;
    }
    return 0;
}

static uint32_t sum(uint32_t p, uint32_t len, uint32_t step) { uint32_t s = p; for (uint32_t i = 0; i < len; i += step) s = (s << 5 | s >> 27) ^ rd32(p + (i & ~3u)); return s; }

#define CALL(f, n, ...) guest_call(R, GA(f), n, ##__VA_ARGS__)
static void page(CPU *R) {                       // 4df3c0 without its first loop, which copies the background
    CALL(0x40b060u, 0); wr32(GA(0x96ceccu), 0); CALL(0x4e1980u, 1, V(0x96cec8u));
    CALL(0x40aea0u, 0);
    uint32_t l = V(0x96cf44u); int cx = (int)V(0x96cf50u), cy = (int)V(0x96cf54u);
    int dx = ((int)V(0x5c4d40u) - (rd16(l + 4) >> 1) - cx) >> 5, dy = ((int)V(0x5c4d44u) - (rd16(l + 6) >> 1) - cy) >> 5;
    add(0, 0, V(0x96cf04u), cx - dx, cy - dy, l);
    int glow = V(0x96cfe4u) & 0x20;
    if (glow) {
        uint32_t now = guest_call(R, V(0x97a710u), 0);   // the game's clock
        if (now > V(0x96ce78u) + 100) { wr32(GA(0x96ce78u), now); uint32_t k = V(0x96ce94u) + 1; wr32(GA(0x96ce94u), k >= V(0x96cf68u) ? 0 : k); }
        uint32_t s = V(0x96cf64u) + V(0x96ce94u) * 8, x = V(0x96cfdcu), y = V(0x96cfe0u), r = rd16(s + 4) >> 1;
        add(0, 0, V(0x96cf04u), (int)(x - r), (int)(y - r), s);
        wr32(GA(0x5c4d40u), x); wr32(GA(0x5c4d44u), y);
    }
    uint32_t r = CALL(0x510210u, 0);
    if (!(rd8(GA(0x9787f4u)) & 1)) { wr8(GA(0x9787f4u), rd8(GA(0x9787f4u)) | 1); wr32(GA(0x9787f8u), r); }
    uint32_t f = V(0x96cfe4u); int moved = V(0x9787f8u) != r;
    if (glow) { if (moved || !(f & 0x40)) { CALL(0x5129e0u, 3, V(0x96cf7cu), 0, 0); wr32(GA(0x96cfe4u), V(0x96cfe4u) | 0x40); } }
    else if (moved || f & 0x40) { CALL(0x512b40u, 0); wr32(GA(0x96cfe4u), V(0x96cfe4u) & ~0x40u); }
    wr32(GA(0x9787f8u), r);
    CALL(0x40ab40u, 0);
    uint32_t s = V(0x96cf24u); CALL(0x50edd0u, 3, V(0x96cf30u), V(0x96cf34u), s);
    if (V(0x884202u) != 11) CALL(0x50edd0u, 3, V(0x96cf30u) + rd16(s + 4), V(0x96cf34u), s + 8);
    CALL(0x40b060u, 0);
}

uint32_t g_menu_pages;                       // how many were drawn
void menu_page(CPU *R, void (*orig)(CPU *)) {
    g_menu_pages++;
    static int off = -1, test; static uint32_t frames, bad, tiles;
    if (off < 0) { off = !access("/3ds/populous/oldmenu.txt", F_OK); test = !access("/3ds/populous/menutest.txt", F_OK); cur = malloc(MAXI * sizeof *cur); old = malloc(MAXI * sizeof *old); }
    uint32_t mem = V(0x96cef8u), lang = V(0x884202u); int pitch = (int)V(0x96cefcu);
    Surf *s = g_locked;
    if (off || !cur || !old || !s || s->mem != mem || s->w != 640 || s->h != 480 || pitch != s->pitch || (uint16_t)rd16(GA(0x884c67u)) != 640 || (uint16_t)rd16(GA(0x884c69u)) != 480 || (lang >= 9 && lang <= 11)) { g_menu_surf = NULL; orig(R); return; }
    uint32_t keep[4] = {V(0x5c4d40u), V(0x5c4d44u), V(0x96ce94u), V(0x96ce78u)}, bg = V(0x96cf10u);
    n_cur = 0; rec = 1; odd = 0; page(R); rec = 0;
    if (odd) { off = 1; fprintf(stderr, "[menu] something unusual is drawn, back to the game's own way\n"); g_menu_surf = NULL; wr32(GA(0x5c4d40u), keep[0]); wr32(GA(0x5c4d44u), keep[1]); orig(R); return; }
    // the pictures and tables behind the list are looked at in places only
    uint32_t sm = sum(bg, 640 * 480, 1212) ^ sum(V(0x96cf04u), 16384, 516) ^ sum(V(0x96cf08u), 16384, 516);
    Tiles t = {0};
    if (sm != sum_old || g_menu_surf != s || s->locks != 1) memset(&t, 0xff, sizeof t);
    else {
        int a = 0, b = 0;                        // walk both lists; after a difference look a little ahead for where they meet again
        while (a < n_cur || b < n_old) {
            if (a < n_cur && b < n_old && !memcmp(&cur[a], &old[b], sizeof *cur)) { a++; b++; continue; }
            int na = n_cur - a, nb = n_old - b, k = 1, ia = na, ib = nb;
            for (; k < 80 && (k <= na || k <= nb); k++) {
                int hit = 0;
                for (int i = 0; i <= k && !hit; i++) {
                    if (i < na && k < nb && !memcmp(&cur[a + i], &old[b + k], sizeof *cur)) { ia = i; ib = k; hit = 1; }
                    else if (k < na && i < nb && !memcmp(&cur[a + k], &old[b + i], sizeof *cur)) { ia = k; ib = i; hit = 1; }
                }
                if (hit) break;
            }
            for (; ia > 0; ia--, a++) touch(&t, cur[a].x, cur[a].y, cur[a].w, cur[a].h);
            for (; ib > 0; ib--, b++) touch(&t, old[b].x, old[b].y, old[b].w, old[b].h);
        }
    }
    for (int r = 0; r < 30; r++) { t.row[r] &= (1ull << 40) - 1; tiles += (uint32_t)__builtin_popcountll(t.row[r]); }
    g_menu_surf = s; g_menu_tiles = t; s->locks = 0; sum_old = sm;
    int x, y, w, h; uint8_t *m = PTR(mem);
    while (tiles_next(&t, &x, &y, &w, &h)) {
        for (int r = y; r < y + h; r++) memcpy(m + r * pitch + x, PTR(bg + (uint32_t)(r * 640 + x)), (size_t)w);
        for (int i = 0; i < n_cur; i++) put(&cur[i], m, pitch, x, y, x + w, y + h);
    }
    Item *q = cur; cur = old; old = q; n_old = n_cur;
    if (test) {
        static uint8_t *mine; if (!mine) mine = malloc(640 * 480);
        if (mine) {
            uint32_t last = V(0x96ce78u); int stepped = last != keep[3];
            memcpy(mine, m, 640 * 480);
            for (int i = 0; i < 4; i++) wr32(GA(((uint32_t[]){0x5c4d40u, 0x5c4d44u, 0x96ce94u, 0x96ce78u})[i]), keep[i]);
            wr32(GA(0x96ce78u), stepped ? 0 : 0x7fffff00);   // the original comes later: it must not step to the next picture by itself
            uint32_t sp = R->esp; orig(R); R->esp = sp; wr32(GA(0x96ce78u), last); uint32_t d = 0, first = 0;
            for (uint32_t i = 0; i < 640 * 480; i++) if (mine[i] != m[i]) { if (!d) first = i; d++; }
            if (d && bad < 12) fprintf(stderr, "[menu] picture %lu, was %lu: frame %lu: %lu pixels differ, first at %lu %lu\n", (unsigned long)V(0x96ce94u), (unsigned long)keep[2], (unsigned long)frames, (unsigned long)d, (unsigned long)first % 640, (unsigned long)first / 640);
            bad += d != 0; memcpy(m, mine, 640 * 480);
        }
    }
    if (++frames % 200 == 0) { fprintf(stderr, "[menu] %lu frames, %lu tiles of 1200 per frame, %d things drawn, wrong frames: %ld\n", (unsigned long)frames, (unsigned long)tiles / 200, n_cur, test ? (long)bad : -1l); tiles = 0; }
    R->esp += 4;
}
