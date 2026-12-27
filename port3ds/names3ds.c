// The game's texts name the keys of a PC. In memory (never in the files) they get the names of what the 3DS has.
#include "../runtime/rt.h"
#include <unistd.h>
#include <sys/stat.h>
#define TEXTS GA(0x95b140u)                  // pointers to the texts of language/langNN.dat, 16 bits a letter
#define NTEXTS 1319
// From the special to the general: every pair is applied to every text, in this order
static const char *const names[][2] = {
    {"Press Space Bar", "Press A"}, {"Right-click on the Hut to find out", "Move the cursor to the Hut to find out"}, {"Right-click on it to see the number", "Move the cursor to it to see the number"},
    {"Right-click to see how many", "Move the cursor to one to see how many"}, {"|}query", "B for info"}, {"|} query", "B for info"},
    {"Welcome to Populous: The Beginning. You", "Welcome to Populous: The Beginning. The stick moves the cursor, A chooses and gives orders, B lets go. You"},
    {"Begin World: {}start", "A: Begin World"}, {"Shift+|}", "SELECT+B: "}, {"Shift+{}", "SELECT+A: "}, {"Ctrl+{}", "QUEUE+A: "}, {"{}", "A "}, {"|}", "B "},      // {} and |} are little pictures of a mouse
    {"by pressing the Escape key and choosing", "by pressing START and choosing"},
    {"press the Escape Key and Quit", "press START and choose Quit"},
    {"by pressing the cursor keys or by moving your mouse pointer", "with the D-Pad or by moving the cursor"},
    {"by holding down Ctrl and pressing the left and right Cursor Keys", "by pressing L and R"},
    {"by pressing the left and right Cursor Keys", "by pressing L and R"},
    {"Use the Cursor Keys to rotate your view", "Use L and R to rotate your view"},
    {"Use the Cursor Keys to rotate the world and right-click anywhere or press Return", "Use the D-Pad to turn the world and press B anywhere or SELECT"},
    {"press the Return key", "press SELECT"}, {"press Return", "press SELECT"}, {"<b>Return</b>", "<b>SELECT</b>"},
    {"Pressing F1 at any point", "Tapping HELP under ORDERS on the bottom screen"},
    {"move your mouse pointer to the Shaman box on the Control Panel and right-click", "press X"},
    {"Left-click on the message tab at the bottom-right of the Control Panel to read a message again. Shift right-click on a message tab to delete it.",
        "Tap the icon of a message at the foot of the bottom screen to read it again."},
    {"left-click on the Shaman Box on the Control Panel", "tap her picture on the bottom screen"},
    {"from the panel on the left", "on the bottom screen"}, {"from the Spells Panel on the left", "on the bottom screen"},
    {"Move your mouse to the Buildings Panel and select the flashing Hut icon. When you move your mouse over the land", "Tap BUILD on the bottom screen and choose the Hut. When you move the cursor over the land"},
    {"Use the Space Bar to rotate it", "Press X to rotate it"},
    {"Followers and press g.", "Followers and tap GUARD under ORDERS on the bottom screen."}, {"press g again", "tap GUARD again"},
    {"Right-click and turn off some spell icons to increase", "Hold the stylus on some spells to turn them off and increase"},
    {"to left-click Ready", "to press A on Ready"}, {"ress the Escape key", "ress START"}, {"the <b>Space Bar</b>", "<b>X</b>"}, {"the Space Bar", "X"},
    {"<b>Left Clicking</b>", "<b>pressing A</b>"}, {"<b>Right Clicking</b>", "<b>pressing B</b>"},
    {"hold down <b>Ctrl</b>", "switch on <b>QUEUE</b>"}, {"Hold down <b>Ctrl</b>", "Switch on <b>QUEUE</b>"}, {"hold down the <b>Ctrl</b> key", "switch on <b>QUEUE</b>"}, {"Ctrl+", "QUEUE+"},
    {"<b>Shift</b>", "<b>SELECT</b>"}, {"Shift <b>press", "SELECT and <b>press"}, {"Shift right-click", "Hold SELECT and press B"}, {"hold down Shift", "hold down SELECT"},
    {"by clicking on", "by pressing A on"}, {"Click on", "Press A on"}, {"then click on", "then press A on"}, {"and click on", "and press A on"}, {"Cursor Keys", "D-Pad"},
    {"move your mouse pointer", "move the cursor"}, {"Move your mouse pointer", "Move the cursor"}, {"your mouse pointer", "the cursor"}, {"mouse pointer", "cursor"}, {"your mouse", "the cursor"},
    {"left-click", "press A"}, {"Left-click", "Press A"}, {"right-click", "press B"}, {"Right-click", "Press B"},
    {"Control Panel", "bottom screen"},
};
#include "pl3ds.h"
// ---- the language: 9 English, 21 Polish, the numbers of Windows, as the game reads them from the registry ----
#define LANG_FILE "/3ds/populous/language.txt"
#define COUNT(a) (sizeof (a) / sizeof *(a))
extern uint32_t g_language;                  // runtime/fileio.c
static char *cp1250(const char *s) {         // from UTF-8, only what is in pl3ds.h
    static const struct { uint16_t u; uint8_t c; } m[] = {{0x105, 0xb9}, {0x107, 0xe6}, {0x119, 0xea}, {0x142, 0xb3}, {0x144, 0xf1}, {0xf3, 0xf3}, {0x15b, 0x9c}, {0x17a, 0x9f}, {0x17c, 0xbf},
        {0x104, 0xa5}, {0x106, 0xc6}, {0x118, 0xca}, {0x141, 0xa3}, {0x143, 0xd1}, {0xd3, 0xd3}, {0x15a, 0x8c}, {0x179, 0x8f}, {0x17b, 0xaf}};
    char *o = malloc(strlen(s) + 1), *q = o; if (!o) return NULL;
    for (; *s; s++) { uint8_t a = (uint8_t)*s; if (a < 0x80) { *q++ = (char)a; continue; }
        uint32_t u = (a & 31u) << 6 | ((uint8_t)*++s & 63u); char c = '?'; for (size_t i = 0; i < COUNT(m); i++) if (m[i].u == u) c = (char)m[i].c; *q++ = c; }
    *q = 0; return o;
}
int polish(void) { return g_language == 21; }
const char *own_text(const char *en) {       // what we say ourselves, in the language of the game
    static char *pl[COUNT(pl_own)];
    if (g_language != 21) return en;
    for (size_t i = 0; i < COUNT(pl_own); i++) if (!strcmp(en, pl_own[i][0])) { if (!pl[i]) pl[i] = cp1250(pl_own[i][1]); return pl[i] ? pl[i] : en; }
    return en;
}
char upper(char c) {                         // of both languages
    static const uint8_t lo[] = {0xb9, 0xe6, 0xea, 0xb3, 0xf1, 0xf3, 0x9c, 0x9f, 0xbf}, up[] = {0xa5, 0xc6, 0xca, 0xa3, 0xd1, 0xd3, 0x8c, 0x8f, 0xaf};
    if (c >= 'a' && c <= 'z') return (char)(c - 32);
    for (int i = 0; i < 9; i++) if ((uint8_t)c == lo[i]) return (char)up[i];
    return c;
}
static int have_polish;
int language_choice(void) { return have_polish; }
void language_start(void) {                  // before the game reads its texts
    struct stat a; have_polish = !stat("/3ds/populous/language/lang07.dat", &a) && a.st_size > 1000 && !access("/3ds/populous/data/f01t3-0.dat", F_OK) && !access("/3ds/populous/data/f01t4-0.dat", F_OK);
    FILE *f = fopen(LANG_FILE, "r"); int n = 9; if (f) { if (fscanf(f, "%d", &n) != 1) n = 9; fclose(f); }
    if (have_polish && n == 21) g_language = 21;
    fprintf(stderr, "[language] %s; Polish texts %s\n", g_language == 21 ? "Polish" : "English", have_polish ? "there" : "not there");
}
void names_3ds(void); static int changing;   // the game draws a frame while it loads
// 8092ff0(default) asks the registry and loads the texts and the letters again, also those of the menu when it is on the screen
void language_set(CPU *R, uint32_t n) {
    if (changing || n == g_language || (n == 21 && !have_polish)) return;
    { FILE *f = fopen(n == 21 ? "/3ds/populous/language/lang07.dat" : "/3ds/populous/language/lang00.dat", "rb"); if (!f) { fprintf(stderr, "[language] its texts do not open, nothing changed\n"); return; } fclose(f); }      // without them the game goes on with what it has just freed
    changing = 1;
    wr32(0x819d168u, 0xffffffffu);           // whose logo is loaded. The game frees it and, both languages having the same one, would not load it again
    g_language = n; guest_call(R, 0x8092ff0u, 1, 0u); changing = 0; names_3ds();
    FILE *f = fopen(LANG_FILE, "w"); if (f) { fprintf(f, "%lu\n", (unsigned long)n); fclose(f); }
    fprintf(stderr, "[language] now %lu, the game says %lu\n", (unsigned long)n, (unsigned long)rd32(0x849bc6au));
}
static int same(const uint16_t *t, const char *s) { int i = 0; for (; s[i]; i++) if (t[i] != (uint8_t)s[i]) return 0; return i; }
void names_3ds(void) {
    static uint32_t mine; uint32_t p = rd32(TEXTS + 250 * 4);
    if (changing || !p || p == mine || !rd32(TEXTS + (NTEXTS - 1) * 4) || !rd16(p)) return;      // not loaded yet, or done; another language comes with new pointers
    int english = same((const uint16_t *)PTR(p), "Press Space Bar"), n = 0; static uint16_t b[2][16384];
    static char *pl[COUNT(pl_names)][2]; static uint32_t made[NTEXTS]; const char *(*tb)[2] = NULL; size_t nt = 0;
    for (int i = 0; i < NTEXTS; i++) if (made[i]) { gfree(made[i]); made[i] = 0; }        // those of the language before
    if (english) { tb = (const char *(*)[2])names; nt = COUNT(names); }
    else if (g_language == 21) { tb = (const char *(*)[2])pl; nt = COUNT(pl_names); for (size_t k = 0; k < nt; k++) for (int j = 0; j < 2; j++) if (!pl[k][j] && !(pl[k][j] = cp1250(pl_names[k][j]))) nt = 0; }
    for (uint32_t i = 0; i < NTEXTS; i++) {
        uint32_t q = rd32(TEXTS + i * 4); if (!q) continue;
        const uint16_t *t = (const uint16_t *)PTR(q); uint32_t len = 0; while (t[len] && len < 16000) len++;
        if (len >= 15000) continue;
        memcpy(b[0], t, len * 2 + 2); b[0][len] = 0; int w = 0, hit = 0;
        if (!nt) {
            if (i != 250) continue;
            for (const char *c = " = A"; *c; c++) b[0][len++] = (uint16_t)*c; b[0][len] = 0; hit = 1;
        } else for (size_t k = 0; k < nt; k++) {
            const uint16_t *s = b[w]; const char *from = tb[k][0]; uint16_t first = (uint8_t)from[0]; uint32_t at = 0; while (s[at] && !(s[at] == first && same(s + at, from))) at++;
            if (!s[at]) continue;
            uint16_t *o = b[!w]; uint32_t j = 0;
            for (uint32_t x = 0; s[x] && j < 16000; ) { int l = s[x] == first ? same(s + x, from) : 0; if (l) { for (const char *c = tb[k][1]; *c; c++) o[j++] = (uint8_t)*c; x += (uint32_t)l; } else o[j++] = s[x++]; }
            o[j] = 0; len = j; w = !w; hit = 1;
        }
        if (!hit) continue;
        uint32_t g = gmalloc(len * 2 + 2); memcpy(PTR(g), b[w], len * 2 + 2); wr32(TEXTS + i * 4, g); made[i] = g; n++;
    }
    // The R of the small letters (6x10) has a tail below the line, next to the letters of Polish it looks like a mistake: its last row goes
    for (uint32_t k = 0; k < 12 && k < rd32(0x8669048u); k++) {
        uint32_t o = rd32(0x81d5b08u + 48 * k + 32), g = o ? rd32(o + 12) : 0; if (!g || rd32(o + 16) < 96) continue;
        g += 8 * ('R' - 32); if (rd16(g + 4) == 6 && rd16(g + 6) == 10) wr16(g + 6, 9);
    }
    mine = rd32(TEXTS + 250 * 4); fprintf(stderr, "[names] %d texts got the names of the buttons\n", n);
}
