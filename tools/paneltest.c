// Draws the bottom screen on the PC from a memory dump: paneltest DATA_DIR MEM.BIN TAB OUT.ppm [press x y]...
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "panel3ds.h"
void *linearAlloc(size_t n) { return malloc(n); }
uint8_t *g_mem; static uint32_t last_arg;
uint32_t guest(uint32_t fn, int n, ...) { va_list a; va_start(a, n); printf("call %x(", fn); while (n--) printf("%x ", va_arg(a, uint32_t)); printf(") widget argument %u\n", last_arg); va_end(a); return 0; }
uint32_t guest_alloc(uint32_t n) { (void)n; return 0; }
void guest_set(uint32_t a, uint32_t v) { (void)a; last_arg = v; }
void panel_mods(int m) { printf("mods %d\n", m); }
void panel_key(int dik, int vk) { printf("key %x %x\n", dik, vk); }
uint32_t panel_ms(void) { return 5000; }
void panel_language(uint32_t l) { (void)l; } void help_do(int p) { printf("help %d\n", p); }
int menu_saves(MenuSaves *v) { if (!getenv("SAVES")) return 0; memset(v, 0, sizeof *v); v->saving = atoi(getenv("SAVES")) == 2; v->sel = 1; v->over = 3; v->can = 1; strcpy(v->name[0], "26 dec 00.49"); strcpy(v->name[1], "26 gru 21.20"); strcpy(v->name[2], "26.12 19.07"); return 1; }
void menu_saves_press(int i) { printf("save press %d\n", i); }
int main(int c, char **v) {
    FILE *f = fopen(v[2], "rb"); g_mem = calloc(1, 0x43c000); if (!f || !fread(g_mem, 1, 0x43c000, f)) return 1; fclose(f);
    if (getenv("NEWS")) { G8(0x95216fu) = 0; static const uint8_t k[7][4] = {{5, 0x20, 2, 0}, {8, 0x20, 4, 0}, {6, 0x22, 0, 0}, {4, 2, 3, 3}, {3, 0x12, 0, 0}, {2, 0x12, 0, 0}, {1, 0x12, 0, 0}}; int many = atoi(getenv("NEWS")); for (int i = 0; i < many; i++) { uint8_t *m = GPTR(0x7f919au + 45u * (uint32_t)i); m[0x20] = k[i][0]; m[0x1c] = (uint8_t)(9 - i); m[0x12] = 200; m[0x21] = k[i][1]; m[0x1f] = k[i][2]; m[0x1e] = k[i][3]; } if (many > 3) { for (int t = 1; t < 4; t++) G8(0x885760u + 0xC65u * (uint32_t)t + 0xa2bu) = 3; } }
    if (!panel_load(v[1])) { printf("no graphics\n"); return 1; }
    int tab = atoi(v[3]), m = tab >= 0, r[4]; panel_update(m, 1000, r);
    if (m) for (int k = 0; k < (atoi(v[3]) + 3) % 4; k++) panel_tab_next();
    panel_update(m, m ? 2000 : 1100, r); printf("first %d %d %d %d\n", r[0], r[1], r[2], r[3]);
    printf("again: %d\n", panel_update(m, m ? 2020 : 1120, r));
    for (int i = 5; i + 1 < c; i += 2) { int x = atoi(v[i]), y = atoi(v[i + 1]), h = panel_hit(x, y); printf("tap %d %d: part %d; ", x, y, h); panel_action(h, x, y, 1, 0); panel_action(h, x, y, 0, 0); panel_press(h); }
    panel_update(m, m ? 2100 : 1200, r);
    f = fopen(v[4], "wb"); fprintf(f, "P6 320 240 255\n"); const uint16_t *p = panel_pixels();
    for (int y = 0; y < 240; y++) for (int x = 0; x < 320; x++) { uint16_t q = p[x * 240 + 239 - y]; fputc((q >> 11) << 3, f); fputc((q >> 5 & 63) << 2, f); fputc((q & 31) << 3, f); }
    fclose(f); return 0;
}
