// Native 80e6d00 (movement of a thing), 80ecac0 (rebuild of the per-kind lists) and 80ea970 (path request).
// Signature: void name(CPU *R, void (*orig)(CPU *)), cdecl. Compile with -DCOUNT to count branches (printed at exit).
#include "rt.h"
#ifdef PROF      // the measuring build: these functions under numbers of their own
extern volatile uint32_t prof_cur; static inline void prof_out(uint32_t *p) { prof_cur = *p; }
#define PROFILE(n) uint32_t p_ __attribute__((cleanup(prof_out))) = prof_cur; prof_cur = 0x7C00000u + n;
#else
#define PROFILE(n)
#endif

extern void f_804e940(CPU *R), f_8186074(CPU *R), f_80e7a10(CPU *R), f_8050450(CPU *R), f_8186000(CPU *R), f_80e9950(CPU *R), f_80e93f0(CPU *R),
    f_81178d0(CPU *R), f_80e9720(CPU *R), f_80e7880(CPU *R), f_80ee580(CPU *R), f_8050610(CPU *R), f_80eadc0(CPU *R);
extern void f_8099d90(CPU *R), f_801af80(CPU *R), f_80513e0(CPU *R), f_801a4f0(CPU *R), f_8020840(CPU *R), f_8050590(CPU *R), f_8066920(CPU *R);

#ifdef COUNT
#include <stdio.h>
#include <stdlib.h>
static unsigned long br[80], scan_sum, scan_max;
static const char *br_name[80] = {
    [1] = "move off (4000)", [2] = "move to orig: air/2000", [3] = "move to orig: falling", [4] = "move to orig: landing", [5] = "move turn", [6] = "move turn to target",
    [7] = "move turn limited", [8] = "move turn over 7e", [9] = "move flag 200", [10] = "move 200 near", [11] = "move speed cut", [12] = "move standing", [13] = "move walking",
    [14] = "move blocked", [15] = "move blocked, e9720 no", [16] = "move set 80000", [17] = "move step back", [18] = "move z to ground", [19] = "move 1c cleared", [20] = "move 1c kept",
    [21] = "move debug block",
    [30] = "lists person", [31] = "lists wild", [32] = "lists type 8", [33] = "lists person 11&8", [34] = "lists own tribe", [35] = "lists near check", [36] = "lists 200 persons",
    [37] = "lists building", [38] = "lists kind 3", [39] = "lists vehicle", [40] = "lists own vehicle", [41] = "lists vehicle near", [42] = "lists kind 5-8", [43] = "lists kind 9",
    [44] = "lists kind 10", [45] = "lists second list count", [46] = "lists grid", [47] = "lists distribution",
    [55] = "path far start", [56] = "path over near place", [57] = "path second try", [58] = "path second place used", [51] = "path recent", [52] = "path no free slot", [53] = "path made", [54] = "path not made",
};
static void br_print(void) {
    for (int i = 0; i < 80; i++) if (br_name[i]) printf("branch %-28s %lu\n", br_name[i], br[i]);
    if (br[53] + br[54] + br[52]) printf("branch slots passed, mean %lu max %lu\n", scan_sum / (br[53] + br[54] + br[52]), scan_max);
}
static void br_hit(int i) { static int on; if (!on) on = 1, atexit(br_print); br[i]++; }
#define B(i) br_hit(i)
#else
#define B(i) ((void)0)
#endif

#define THINGS 0x8490390u
#define GROUND 0x84a03e4u
#define TRIBE(k) (0x849d1c8u + (uint32_t)(k) * 0xc65u)
static inline uint32_t thing_at(uint32_t id) { return rd32(THINGS + id * 4); }
static inline uint32_t square_of(uint32_t x, uint32_t y) { uint32_t w = (x >> 8 & 0xfe) | (y & 0xfe00); return GROUND + ((w & 0xfe) * 2 | (w & 0xfe00)) * 4; }

// calls of game functions: arguments pushed right to left, esp put back afterwards
static inline uint32_t calln(CPU *R, gfn f, int n, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e, uint32_t g) {
    uint32_t sp = R->esp, v[6] = { a, b, c, d, e, g }, s = sp - 4 * (uint32_t)n - 4;
    for (int i = 0; i < n; i++) wr32(s + 4 + 4 * (uint32_t)i, v[i]);
    wr32(s, 0x80d32b0u); R->esp = s; f(R); R->esp = sp; return R->eax;
}
#define C1(f, a) calln(R, f, 1, a, 0, 0, 0, 0, 0)
#define C2(f, a, b) calln(R, f, 2, a, b, 0, 0, 0, 0)
#define C3(f, a, b, c) calln(R, f, 3, a, b, c, 0, 0, 0)
#define C4(f, a, b, c, d) calln(R, f, 4, a, b, c, d, 0, 0)
#define GROUND_AT(p) C2(f_804e940, rd32(p), rd32((p) + 2))

static inline void set32(uint32_t a, uint32_t old, uint32_t v) { if (v != old) wr32(a, v); }

// ---------------------------------------------------------------- 80e6d00
// the original runs for: thing in the air or with flag 0x2000, falling (ground below it), first turn on the ground after that
void move_thing(CPU *R, void (*orig)(CPU *)) { PROFILE(0xe7)
    uint32_t sp0 = R->esp, t = rd32(sp0 + 4);
    uint32_t f = rd32(t + 0xc);
    if (f & 0x4000) { B(1); R->esp = sp0 + 4; return; }
    if (f & 0x82000) { B(2); orig(R); return; }
    if (rd8(t + 0x11) & 4) { B(4); orig(R); return; }
    uint32_t pos = sp0 - 16;                     // x, y, z of the step, on the game's stack
    wr32(pos, rd32(t + 0x3d)); wr16(pos + 4, rd16(t + 0x41));
    R->esp = sp0 - 24;
    if ((int16_t)GROUND_AT(pos) < (int16_t)rd16(pos + 4)) { B(3); R->esp = sp0; orig(R); return; }
    uint32_t limited = 0;
    if (!(rd8(t + 0x2e) & 3)) { f = rd32(t + 0xc); set32(t + 0xc, f, f | 0x1000); }
    f = rd32(t + 0xc);
    if ((f & 0x1000) && !(f & 0x800)) {
        B(5);
        uint32_t want;                            // 16 bits
        if (!(f & 0x80)) {
            if (rd32(t + 0x57) != rd32(pos)) {
                B(6);
                int32_t dx = (uint16_t)(rd16(t + 0x57) - rd16(t + 0x3d)), dy = (uint16_t)(rd16(t + 0x59) - rd16(t + 0x3f));
                if (dx >= 0x8000) dx -= 0x10000;
                if (dy >= 0x8000) dy -= 0x10000;
                want = C2(f_8186074, (uint32_t)dx, (uint32_t)-dy) & 0x7ff;
            } else want = rd16(t + 0x5d);
        } else want = rd16(t + 0x57);
        uint32_t over = rd8(t + 0x7e);
        if (!over) {
            if (!(rd32(t + 0xc) & 0x200800)) {
                int32_t now = (int16_t)rd16(t + 0x5d), d = (int16_t)want - now, a = d < 0 ? -d : d, step = 0;
                if (a > 0x400) a = 0x800 - a;
                a = (int16_t)a;
                if (d) { if ((d < 0 ? -d : d) > 0x400) d = d < 0 ? d + 0x800 : d - 0x800; step = d < 0 ? -1 : 1; }
                int32_t max = (int16_t)rd16(0x81a7b90u + rd8(t + 0x30) * 26);
                if (a > max) { B(7); limited = 1; a = max; }
                want = (uint32_t)(a * step + now) & 0x7ff;
            }
        } else {
            B(8);
            int32_t now = (int16_t)rd16(t + 0x5d), d = (int16_t)want - now, a = d < 0 ? -d : d, step = 0;
            if (a > 0x400) a = 0x800 - a;
            a = (int16_t)a;
            if (d) { if ((d < 0 ? -d : d) > 0x400) d = d < 0 ? d + 0x800 : d - 0x800; step = d < 0 ? -1 : 1; }
            want = (uint32_t)(a / (int32_t)over * step + now);
        }
        wr16(t + 0x5d, want);
        if (!limited) { f = rd32(t + 0xc); set32(t + 0xc, f, f & ~0x1000u); }
    }
    f = rd32(t + 0xc);
    if (!(f & 0x20)) {
        uint32_t a = rd16(t + 0x5d);
        if (f & 0x8000) a = (a + 0x400) & 0x7ff;
        if (rd16(t + 0x26) != a) wr16(t + 0x26, a);
    }
    uint32_t speed = (uint32_t)(int32_t)(int16_t)rd16(t + 0x5f);
    f = rd32(t + 0xc);
    if ((f & 0x200) && !(f & 0x80)) {
        B(9);
        if (C4(f_80e7a10, t + 0x3d, 0x38, t + 0x57, 0x400) & 0xff) {
            B(10);
            int32_t d = (int32_t)C2(f_8050450, t + 0x57, t + 0x3d), s = (int16_t)rd16(t + 0x5f);
            if (s * s > d) { B(11); speed = C1(f_8186000, (uint32_t)d); }
        }
    }
    if (speed) {
        B(13);
        C1(f_80e9950, t);
        wr16(t + 0x49, 0); wr16(t + 0x4d, 0);
        if ((int16_t)rd16(t + 0x4b) < 0) wr16(t + 0x4b, 0);
        C4(f_80e93f0, t + 0x49, pos, speed, (uint32_t)(int32_t)(int16_t)rd16(t + 0x5d));
        uint32_t cls = rd8(t + 0x30) * 26;
        int32_t h = (int16_t)rd16(0x81a7b98u + cls), v = (int16_t)rd16(0x81a7b9au + cls);
        if ((int16_t)rd16(t + 0x49) < -h) wr16(t + 0x49, (uint32_t)-h);
        if ((int16_t)rd16(t + 0x49) > h) wr16(t + 0x49, (uint32_t)h);
        if ((int16_t)rd16(t + 0x4d) < -h) wr16(t + 0x4d, (uint32_t)-h);
        if ((int16_t)rd16(t + 0x4d) > h) wr16(t + 0x4d, (uint32_t)h);
        if ((int16_t)rd16(t + 0x4b) < -v) wr16(t + 0x4b, (uint32_t)-v);
        if ((int16_t)rd16(t + 0x4b) > v) wr16(t + 0x4b, (uint32_t)v);
        wr16(pos, rd16(pos) + rd16(t + 0x49));
        wr16(pos + 4, rd16(pos + 4) + rd16(t + 0x4b));
        wr16(pos + 2, rd16(pos + 2) + rd16(t + 0x4d));
        wr16(pos + 4, GROUND_AT(pos));
        if (C2(f_81178d0, t, pos) & 0xff) {
            B(14);
            if (!limited) {
                if (!(C2(f_80e9720, t, pos) & 0xff)) {
                    B(15);
                    if (C2(f_80e7880, t + 0x3d, t) & 0xff) { B(16); wr32(t + 0xc, rd32(t + 0xc) | 0x80000); }
                }
            } else {
                B(17);
                wr16(pos, rd16(t + 0x3d)); wr16(pos + 2, rd16(t + 0x3f));
                wr16(pos + 4, GROUND_AT(pos));
            }
        }
    } else B(12);
    // the common end: keep the thing on the ground, move it
    if (!(rd8(t + 0xc) & 2)) {
        uint32_t g = GROUND_AT(pos);
        if ((int16_t)rd16(pos + 4) < (int16_t)g) { B(18); wr16(pos + 4, g); }
    }
    uint32_t moved = C2(f_80ee580, t, pos);
    if (rd16(t + 0x1c)) {
        uint32_t sq = square_of(rd16(t + 0x3d), rd16(t + 0x3f)), keep = 0;
        if (rd8(sq + 1) & 2) {
            uint32_t o = thing_at(rd16(sq + 8) & 0x3ff);
            keep = rd16(0x81a724eu + rd8(o + 0x2b) * 76);
        }
        if (!keep) { B(19); wr16(t + 0x1c, 0); } else B(20);
    }
    if ((rd8(0x8495da8u) & 4) && moved && rd8(0x849c6f0u) == rd8(t + 0x2f)) {   // UNTESTED: never ran (translated line by line)
        B(21);
        uint32_t x = rd16(t + 0x3d), y = rd16(t + 0x3f), a = (rd16(t + 0x5d) & 0x7ff) * 4, found = 0;
        uint32_t dx = (uint32_t)((int32_t)(rd32(0x81ddde8u + a) << 9) >> 16), dy = (uint32_t)((int32_t)(rd32(0x81de5e8u + a) << 9) >> 16);
        uint32_t px = x, py = y;
        for (int i = 0; i < 5; i++) {
            if (!(rd8(square_of(px, py)) & 8)) { found = 1; break; }
            px = (px + dx) & 0xffff; py = (py + dy) & 0xffff;
        }
        if (found) C2(f_8050610, 2, (x >> 8 & 0xfe) | (y & 0xfe00) | (y << 16));
    }
    C1(f_80eadc0, t);
    R->esp = sp0 + 4;
}

// ---------------------------------------------------------------- 80ecac0
static inline void inc16(uint32_t a) { wr16(a, rd16(a) + 1); }
static inline void inc32(uint32_t a) { wr32(a, rd32(a) + 1); }
static inline void push_list(uint32_t head, uint32_t t) { wr32(t + 8, rd32(head)); wr32(head, t); }
static inline void last_of(uint32_t s, uint32_t field, uint32_t t) { wr32(t + 8, rd32(s + field)); wr32(s + field, t); }

void lists_rebuild(CPU *R, void (*orig)(CPU *)) { PROFILE(0xe8)
    (void)orig;
    uint32_t sp0 = R->esp, point = sp0 - 8, out = sp0 - 12;
    uint32_t distribute = !(rd8(0x849d17cu) & 0x20) && !(rd32(0x81aa44cu) & rd32(0x849d188u));
    R->esp = sp0 - 16;
    uint32_t local = TRIBE((int32_t)(int8_t)rd8(0x849c6f0u));
    int32_t radius = 0;
    wr32(point, 0);
    if (rd8(local + 0x93d) & 0x80) { radius = 0x2400000; wr16(point, rd16(local + 0x24)); wr16(point + 2, rd16(local + 0x26)); }
    for (uint32_t a = 0x8490338u; a < 0x8490358u; a += 4) wr32(a, 0);
    static const uint32_t zero[] = { 0x8490334, 0x8490358, 0x849035c, 0x8490360, 0x8490364, 0x8490368, 0x849036c, 0x8490370, 0x8490374,
        0x849bc76, 0x849bc7a, 0x849bc7e, 0x849bc82, 0x84922e8 };
    for (unsigned i = 0; i < sizeof zero / 4; i++) wr32(zero[i], 0);
    uint32_t acc[4] = { 0, 0, 0, 0 };
    for (int k = 0; k < 4; k++) {
        uint32_t s = TRIBE(k);
        memset(PTR(s + 0x91d), 0, 4); memset(PTR(s + 0x925), 0, 0x93d - 0x925);      // 925 929 92d 931 935 939
        memset(PTR(s + 0x9ed), 0, 4); memset(PTR(s + 0x881), 0, 0x8a1 - 0x881);
        wr32(s + 0x93d, rd32(s + 0x93d) & ~0x4000u); wr32(s + 0x941, rd32(s + 0x941) & ~0x300u);
        memset(PTR(s + 0xa27), 0, 0xc1f - 0xa27);
    }
    for (uint32_t t = rd32(0x8490324u); t; t = rd32(t + 4)) {
        uint32_t next = rd32(t + 4);
        if (next) { __builtin_prefetch(PTR(next)); __builtin_prefetch(PTR(next + 32)); __builtin_prefetch(PTR(next + 64)); }
        uint32_t bits = rd16(t + 0x35);
        if (bits & 1) wr16(t + 0x35, bits & 0xfffe);
        if (!(rd8(t + 0x13) & 0x20)) continue;
        uint32_t kind = rd8(t + 0x2a), type;
        switch (kind) {
        case 1: {
            type = rd8(t + 0x2b);
            if (type == 1) {
                B(31);
                push_list(0x8490334u, t); inc32(0x849bc76u);
                if (rd8(t + 0x2c) == 0x20) inc32(0x849db01u + rd8(t + 0x85) * 0xc65);
                break;
            }
            uint32_t s = TRIBE((int32_t)(int8_t)rd8(t + 0x2f));
            if (type == 8) { B(32); inc16(s + 0xa27 + type * 2); break; }
            B(30);
            last_of(s, 0x881, t);
            uint32_t state = rd8(t + 0x2c);
            if (state == 0xe) inc32(s + 0x92d);
            inc16(s + 0xa4b + state * 2);
            if (rd8(t + 0x76) & 4) wr32(s + 0x93d, rd32(s + 0x93d) | 0x4000);
            if (rd8(t + 0x7a) & 0x80) inc32(s + 0x931);
            if (rd8(t + 0x11) & 8) { B(33); inc32(s + 0x9ed); break; }
            int32_t n = (int32_t)(rd32(s + 0x91d) + 1);
            wr32(s + 0x91d, (uint32_t)n);
            if (n >= 0xc8) { B(36); C2(f_8099d90, 0x1000000, 0x24f); }
            inc16(s + 0xa27 + rd8(t + 0x2b) * 2);
            if (distribute) {
                C2(f_801af80, t, out);
                int32_t of = (int8_t)rd8(t + 0x2f);
                if (of >= 0 && of < 4) acc[of] += rd32(out);
            }
            if (rd8(t + 0x2b) == 7) wr32(s + 0x89d, t);
            if (rd8(t + 0x2f) != rd8(0x849c6f0u)) break;
            B(34);
            uint32_t r = C1(f_80513e0, t);
            type = rd8(t + 0x2b);
            inc16(s + 0xaa5 + (r + type * 6) * 2);
            if (rd8(t + 0x7a) & 0x80) inc16(s + 0xaa7 + rd8(t + 0x2b) * 12);
            if (!(rd8(s + 0x93d) & 0x80)) break;
            B(35);
            if ((int32_t)C2(f_8050450, t + 0x3d, point) >= radius) break;
            type = rd8(t + 0x2b);
            inc16(s + 0xb11 + (r + type * 6) * 2);
            inc16(s + 0xa39 + rd8(t + 0x2b) * 2);
            if (rd8(t + 0x7a) & 0x80) inc16(s + 0xb13 + rd8(t + 0x2b) * 12);
            break;
        }
        case 2: {
            B(37);
            type = rd8(t + 0x2b);
            if (type == 0x12) { push_list(0x8490360u, t); break; }
            if (type == 0x13) { wr32(0x84922e8u, t); break; }
            uint32_t s = TRIBE((int32_t)(int8_t)rd8(t + 0x2f));
            last_of(s, 0x885, t);
            if (rd8(t + 0x2c) == 2) inc16(s + 0xb7d + rd8(t + 0x2b) * 2);
            inc16(s + 0xbaf + rd8(t + 0x2b) * 2);
            inc32(s + 0x925);
            break;
        }
        case 3:
            B(38);
            push_list(0x8490338u + rd8(t + 0x2b) * 4, t);
            break;
        case 4: {
            B(39);
            uint32_t c = TRIBE(rd8(t + 0xa1));
            inc16(c + 0xba5 + rd8(t + 0x2b) * 2);
            type = rd8(t + 0x2b);
            if (type < 1 || type > 2) { push_list(0x8490364u, t); inc32(0x849bc82u); wr32(c + 0x941, rd32(c + 0x941) | 0x200); }
            else { push_list(0x8490368u, t); inc32(0x849bc7eu); wr32(c + 0x941, rd32(c + 0x941) | 0x100); }
            if (!rd8(t + 0x9e)) break;
            if ((int32_t)rd8(t + 0xa1) != (int32_t)(int8_t)rd8(0x849c6f0u)) break;
            B(40);
            uint32_t p = c + 0xbd7, q = c + 0xbe9;
            if (rd8(0x81a794du + rd8(t + 0x2b) * 23) & 1) p = c + 0xbfb, q = c + 0xc0d;
            uint32_t near = 0;
            if ((rd8(c + 0x93d) & 0x80) && (int32_t)C2(f_8050450, t + 0x3d, point) < radius) near = 1, B(41);
            uint32_t mask = 0;
            int32_t n = (int8_t)rd8(0x81a7940u + rd8(t + 0x2b) * 23);
            for (int i = 0; i < n; i++) {
                uint32_t id = rd16(t + 0x7a + 2 * (uint32_t)i);
                if (!id) continue;
                uint32_t o = thing_at(id);
                if ((rd8(o + 0xc) & 1) || !rd8(o + 0x2a)) continue;
                mask |= 1u << (rd8(o + 0x2b) & 31);
            }
            inc16(p); if (near) inc16(q);
            for (uint32_t j = 1; j < 9; j++) if (mask & (1u << j)) { inc16(p + 2 * j); if (near) inc16(q + 2 * j); }
            break;
        }
        case 5: B(42); if (rd8(t + 0x2b) == 9) push_list(0x8490370u, t); break;
        case 6: B(42); if (rd8(t + 0x2b) == 6) push_list(0x849036cu, t); break;
        case 7: B(42); type = rd8(t + 0x2b); if (type == 0x12) push_list(0x8490374u, t); else if (type == 0x5a) push_list(0x8490360u, t); break;
        case 8: B(42); if (rd8(t + 0x2b) == 6) push_list(0x8490360u, t); break;
        case 9: {
            B(43);
            if (rd16(t + 0x92)) break;
            uint32_t s = TRIBE((int32_t)(int8_t)rd8(t + 0x2f));
            last_of(s, 0x889, t); inc32(s + 0x929);
            break;
        }
        case 10: {
            B(44);
            type = rd8(t + 0x2b);
            uint32_t s = TRIBE((int32_t)(int8_t)rd8(t + 0x2f));
            switch (type) {
            case 1: last_of(s, 0x88d, t); break;
            case 2: last_of(s, 0x895, t); break;
            case 4: if (rd8(t + 0x2d) == 8 && rd16(t + 0x6c)) inc32(0x849bc7au); break;
            case 6: last_of(s, 0x891, t); break;
            case 8: push_list(0x8490358u, t); break;
            case 9: push_list(0x849035cu, t); break;
            case 10: push_list(0x8490360u, t); break;
            case 12: { uint32_t n = rd8(t + 0x2d); if (n <= 3) inc32(s + 0x935); else if (n == 4) inc32(0x849bc7au); break; }
            case 13: last_of(s, 0x899, t); break;
            }
            break;
        }
        }
    }
    for (uint32_t t = rd32(0x8490330u); t; t = rd32(t + 4)) {
        uint32_t bits = rd16(t + 0x35);
        if (bits & 1) wr16(t + 0x35, bits & 0xfffe);
        if (rd8(t + 0x2a) == 0xa && rd8(t + 0x2b) == 0x10 && rd16(t + 0x70)) { B(45); inc16(0x849dd67u + (uint32_t)(int32_t)(int8_t)rd8(0x849c6f0u) * 0xc65); }
    }
    if (!(rd8(0x849d188u) & 7)) {
        B(46);
        memset(PTR(0x84e03e4u), 0, 64);
        for (uint32_t p = rd32(0x8490334u); p; p = rd32(p + 8)) {
            uint32_t a = 0x84e03e4u + ((rd16(p + 0x3f) >> 10) & 0x38) + ((rd16(p + 0x3d) >> 13) & 7);
            wr8(a, rd8(a) + 1);
        }
    }
    wr32(0x849c685u, rd32(0x849bc76u));
    for (int k = 0; k < 4; k++) {
        uint32_t s = TRIBE(k);
        if (distribute) {
            B(47);
            uint32_t m = rd32(rd8(s + 0xc1f) == 2 ? 0x81aa41cu : 0x81aa420u), v = acc[k] * m;
            v += (int32_t)v < 0 ? 0xff : 0;
            v = (uint32_t)((int32_t)v >> 8);
            C3(f_801a4f0, s, v, 0);
            wr32(s + 0x95d, v); wr32(s + 0x961, 0);
        }
        wr32(0x849c685u, rd32(0x849c685u) + rd32(s + 0x91d));
    }
    R->esp = sp0 + 4;
}

// ---------------------------------------------------------------- 80ea970
// the tribe option 0x20: the path first goes to a place near the start (8066920), if the start is far from the goal
static inline uint32_t near_allowed(uint32_t tribe, uint32_t t) { return (rd8(tribe + 0x93d) & 0x20) && !(rd8(t + 0x10) & 8) && !(rd8(t + 0x15) & 0x20); }

// a try over such a place; E is where the original has its frame (E+0x18 the place, E+0x1c the start as a point)
static uint32_t path_over(CPU *R, uint32_t E, uint32_t t, uint32_t from, uint32_t to, uint32_t a4, uint32_t lo, uint32_t hi) {
    wr16(E + 0x1c, ((rd8(from) & 0xfe) + 1) << 8); wr16(E + 0x1e, ((rd8(from + 1) & 0xfe) + 1) << 8);
    uint32_t r = C4(f_8066920, t, E + 0x1c, lo, hi);
    if (!r) return 0;
    wr8(E + 0x18, rd8(r + 0x3e)); wr8(E + 0x19, rd8(r + 0x40));
    if (calln(R, f_8020840, 6, 1, t, from, E + 0x18, a4, 0) == 1) return 0;
    wr32(to, rd32(E + 0x18));      // UNTESTED: never ran. The two upper bytes are what was on the stack, as in the original
    return 1;
}

void path_request(CPU *R, void (*orig)(CPU *)) { PROFILE(0xe9)
    uint32_t sp0 = R->esp, t = rd32(sp0 + 4), from = rd32(sp0 + 8), to = rd32(sp0 + 12), a4 = rd32(sp0 + 16);
    uint32_t tribe = TRIBE((int32_t)(int8_t)rd8(t + 0x2f));
    uint32_t flags = rd32(t + 0x10) & ~0x10000000u;
    uint32_t a = rd16(from) & 0xfefe, b = rd16(to) & 0xfefe;
    for (uint32_t e = 0x8555bd9u, k = 0; k < 8; k++, e += 10)
        if (rd16(e) && rd16(e + 2) == a && rd16(e + 6) == b) {
            B(51);
            set32(t + 0x10, rd32(t + 0x10), flags | 0x10000000u);
            R->eax = 0; R->esp = sp0 + 4; return;
        }
    wr32(t + 0x10, flags);
    (void)orig;
    uint32_t E = sp0 - 0x38;
    uint32_t p = 0x8555c96u + (uint32_t)(int16_t)rd16(0x85557acu) * 109, n;
    for (n = 0; n < 400; n++, p += 109) {
        if (p >= 0x8560679u) p = 0x8555c96u;
        __builtin_prefetch(PTR(p + 6 * 109));
        if (!rd16(p)) break;
    }
#ifdef COUNT
    scan_sum += n; if (n > scan_max) scan_max = n;
#endif
    if (n == 400) { B(52); R->eax = 0; R->esp = sp0 + 4; return; }
    uint32_t id = ((uint32_t)((int32_t)(p - 0x8555c96u) / 109) + 1) & 0xffff;
    wr16(0x85557acu, id);
    if (!id) { R->eax = 0; R->esp = sp0 + 4; return; }
    wr8(0x8555bd8u, 0);
    R->esp = E;
    uint32_t ok = 0, moved = 0;
    if (near_allowed(tribe, t) && !(rd16(t + 0x9f) && !(rd32(t + 0x10) & 0x2000000)) &&
        (int32_t)C2(f_8050590, rd16(from), rd16(to)) > 100) {
        B(55);
        if (path_over(R, E, t, from, to, a4, 0, 0x800)) B(56), ok = moved = 1;
    }
    if (!ok) {
        if (calln(R, f_8020840, 6, 0, t, from, to, a4, near_allowed(tribe, t)) != 1) ok = 1;
        else if (near_allowed(tribe, t)) {
            B(57);
            if (path_over(R, E, t, from, to, a4, 0x800, 0x2800)) B(58), ok = moved = 1;
        }
    }
    if (ok) {
        B(53);
        wr32(p + 4, rd32(0x85557d0u)); wr32(p + 8, rd32(0x85557d4u));
        wr8(p + 2, (rd8(p + 2) & 0xfc) | (moved ? 2 : 0));
        uint32_t len = rd8(0x8555bd8u);
        if (len > 0x17) len = 0x17;
        wr8(p + 0x6c, len);
        for (uint32_t i = 0; i < len; i++) {
            uint32_t src = 0x85557d8u + 4 * i;
            wr32(p + 0xc + 4 * i, rd32(src));
            if (rd8(src + 2)) wr8(p + 2, rd8(p + 2) | 1);
        }
        R->eax = id;
    } else {
        B(54);
        int32_t min = 0xfffffff;
        uint32_t best = 0x8555bd9u;
        for (uint32_t e = 0x8555bd9u, k = 0; k < 8; k++, e += 10) { int32_t v = (int16_t)rd16(e); if (min > v) min = v, best = e; }
        wr16(best, 0x10);
        wr8(best + 2, rd8(from) & 0xfe); wr8(best + 3, rd8(from + 1) & 0xfe);
        wr8(best + 6, rd8(to) & 0xfe); wr8(best + 7, rd8(to + 1) & 0xfe);
        wr32(t + 0x10, rd32(t + 0x10) | 0x10000000);
        R->eax = 0;
    }
    R->esp = sp0 + 4;
}
