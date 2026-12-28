// The bottom screen (panel3ds.c). Addresses are those of the original exe.
#pragma once
#include <stdint.h>
#ifdef PANEL_PC
extern uint8_t *g_mem;
#define GPTR(a) (g_mem + ((a) - 0x57a000u))
#define GOBJ(g) ((g) >= 0x817a000u && (g) < 0x85b5000u ? g_mem + ((g) - 0x817a000u) : NULL)
#else
#include "rt.h"
#define GPTR(a) ((uint8_t *)PTR((a) + 0x7C00000u))
#define GOBJ(g) ((uint8_t *)PTR(g))
#endif
#define G8(a) (*GPTR(a))
#define G16(a) (*(const uint16_t *)(const void *)GPTR(a))
#define G32(a) panel_rd32(GPTR(a))
static inline uint32_t panel_rd32(const void *p) { uint32_t v; __builtin_memcpy(&v, p, 4); return v; }
enum { PK_TAP, PK_PAD, PK_LEFT, PK_RIGHT };
int panel_load(const char *data);
int panel_update(int in_mission, uint32_t ms, int r[4]);   // 1: r = x0, y0, x1, y1 to copy
const uint16_t *panel_pixels(void);
int panel_hit(int x, int y);
int panel_kind(int h);
int panel_flyby(void);
int panel_skip_part(void);
int panel_click_part(void);
int panel_holds(int h);
int panel_slides(int x, int y);   // inside a mission: sliding from here moves the cursor
int panel_map(int h);
void panel_press(int h);
void panel_action(int h, int x, int y, int down, int held);
void panel_tab_next(void);
void panel_note(const char *big, const char *small);     // instead of everything else
int panel_space(void);            // the map is over and the game waits for the space bar
void panel_go_on(void);
int panel_plan(void);             // a building is being placed
void panel_clicked(void);         // the left button was let go
int panel_order_mods(void);       // the keys to hold with the next click
int panel_order_goes_on(void);    // the keys stay down for the second point
void panel_turn(int d);           // the camera, 2048 for a full circle
int panel_order_off(void);        // was there an order? Not any more
// given by the platform
void panel_mods(int m);           // hold Shift (1), Ctrl (2), Alt (4)
uint32_t guest(uint32_t fn, int n, ...);
uint32_t guest_alloc(uint32_t n);
void guest_set(uint32_t a, uint32_t v);
void panel_key(int dik, int vk);
uint32_t panel_ms(void);
void panel_language(uint32_t n);  // 9 English, 21 Polish
typedef struct { char name[8][28]; int saving, sel, over, can; } MenuSaves;     // the page of saved games: chosen, under the cursor, whether it can be done now
int menu_saves(MenuSaves *v);     // is it open?
void menu_saves_press(int i);     // 0-7 a place, 8 do it, 9 back
int panel_box(int x, int y);      // a page of text waits for OK
int panel_box_part(void);
int panel_sheet(int close);       // the page about the buttons is open
int panel_help(void); int panel_about(void);             // the game's encyclopaedia is open
void help_do(int what);           // its page N (the N of <a N>), -1 back, -2 close
