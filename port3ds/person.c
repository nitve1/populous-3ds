// Native versions of the per-person functions of the turn (80ec6f0 -> 80ed700 -> 80d32b0).
// Signature: void name(CPU *R, void (*orig)(CPU *)). Arguments at R->esp + 4..., cdecl.
// Written and compared on the PC, on the memory of a real battle (build3ds/ref/README.txt).
#include "rt.h"
#ifdef PROF      // the measuring build: these functions under numbers of their own
extern volatile uint32_t prof_cur; static inline void prof_out(uint32_t *p) { prof_cur = *p; }
#define PROFILE(n) uint32_t p_ __attribute__((cleanup(prof_out))) = prof_cur; prof_cur = 0x7C00000u + n;
#else
#define PROFILE(n)
#endif

extern void f_804e940(CPU *R), f_804f750(CPU *R), f_80ed6f0(CPU *R), f_80ed640(CPU *R), f_80d3ea0(CPU *R), f_80e9d80(CPU *R);
extern void f_80d4690(CPU *R), f_80d9bd0(CPU *R), f_80da2a0(CPU *R);
#ifndef TAIL_4690
#define TAIL_4690 f_80d4690      // the test names the original here, because it hooks f_80d4690
#endif
extern void f_80d32b0(CPU *R), f_8003280(CPU *R), f_8046120(CPU *R), f_8063780(CPU *R), f_80a6480(CPU *R), f_80fa8f0(CPU *R),
    f_810a750(CPU *R), f_80bae30(CPU *R), f_80b81e0(CPU *R), f_8100ec0(CPU *R), f_80c1940(CPU *R);


#define THINGS 0x8490390u
#define GROUND 0x84a03e4u
static inline uint32_t thing_at(uint32_t id) { return rd32(THINGS + id * 4); }
static inline uint32_t type_row(uint32_t type) { return type * 50; }                        // table at 0x81a7060, 50 bytes a type
static inline uint32_t square_of(uint32_t w) { return ((w & 0xfe) * 2 | (w & 0xfe00)) * 4; }   // w = x high byte | y high byte << 8

// calls of game functions: cdecl, arguments pushed right to left, esp put back afterwards
static inline uint32_t call1(CPU *R, gfn f, uint32_t a) {
    uint32_t sp = R->esp; R->esp = sp - 8; wr32(sp - 4, a); wr32(sp - 8, 0x80d32b0u); f(R); R->esp = sp; return R->eax;
}
static inline uint32_t call2(CPU *R, gfn f, uint32_t a, uint32_t b) {
    uint32_t sp = R->esp; R->esp = sp - 12; wr32(sp - 4, b); wr32(sp - 8, a); wr32(sp - 12, 0x80d32b0u); f(R); R->esp = sp; return R->eax;
}
static inline void set_state(CPU *R, uint32_t t, uint32_t state) {
    wr8(t + 0x7d, rd8(t + 0x2c)); call1(R, f_80ed6f0, t); wr8(t + 0x2c, state); call1(R, f_80ed640, t);
}

// 80e9b40
static inline void stop_thing(uint32_t t) {
    uint32_t v = rd32(t + 0xc), n = (v & ~0x20000800u) | 0x1000;
    if (n != v) wr32(t + 0xc, n);
    if (rd16(t + 0x61)) wr16(t + 0x61, 0);
    if (rd8(t + 0x66)) wr8(t + 0x66, 0);
}

// 80d42a0 with 80eefd0 and 80e9b40: complete, no branch needs the original
static inline void step_42a0(CPU *R, uint32_t t) {
    uint32_t type = rd8(t + 0x2b);
    if (rd8(0x81a7090u + type_row(type)) & 0x40) {
        uint32_t c = rd8(t + 0xb2);
        if (c) {
            if (c == 1) { if (!(rd8(t + 0x2e) & 3)) { wr8(t + 0xb2, 0); } }
            else { wr8(t + 0xb2, c - 1); }
        }
    }
    uint32_t m = rd32(t + 0x10);
    if (m & 0x400000) wr32(t + 0x10, m & ~0x400000u);
    uint32_t f = rd32(t + 0xc);
    if (f & 0x482004) { stop_thing(t); f = rd32(t + 0xc); }
    if (f & 0x10) {
        stop_thing(t);
        if (!(rd8(t + 0xe) & 0x10)) {
            uint32_t s;
            wr8(t + 0x7d, rd8(t + 0x2c));
            type = rd8(t + 0x2b);
            if ((rd8(0x849d17cu) & 2) && type == 7) { s = 0x27; }   // UNTESTED: never ran
            else s = rd8(0x81a7064u + type_row(type));
            call1(R, f_80ed6f0, t); wr8(t + 0x2c, s); call1(R, f_80ed640, t);
            wr32(t + 0xc, rd32(t + 0xc) & ~0x10u);
        }
    }
    uint32_t c = rd8(t + 0x7e);
    if (c) {
        wr8(t + 0x7e, c - 1);
        if (c == 1) { call1(R, f_80d3ea0, t); }
    }
    f = rd32(t + 0xc);
    if (f & 0x80000000u) {
        f &= 0x7fffffffu; wr32(t + 0xc, f);
        if (!(f & 0x80)) { call2(R, f_80e9d80, t, t + 0x4f); }
    }
}

// 811fed0: complete
static inline void step_1fed0(uint32_t t) {
    uint32_t f = rd32(t + 0x10);
    if (!(f & 0x100000) || rd8(t + 0x2a) == 0xa) return;
    if (!(rd8(t + 0x2e) & 1)) {
        uint32_t c = rd8(t + 0x31);
        if (!c) { wr32(t + 0x10, f & ~0x300000u); }
        else { wr8(t + 0x31, c - 1); }
    }
    uint32_t c = rd8(t + 0x32);
    if (c) {
        wr8(t + 0x32, c - 1);
        if (c == 1) { if (rd8(t + 0x31)) wr8(t + 0x31, 0); wr32(t + 0x10, rd32(t + 0x10) & ~0x300000u); }
    }
}

// 80e9050: complete (804f750 is called as before); result 0/1
static inline uint32_t step_e9050(CPU *R, uint32_t t) {
    uint32_t f = rd32(t + 0xc), r;
    if (!(f & 0x2004)) return 0;
    uint32_t cls = 0x81a7b90u + rd8(t + 0x30) * 26;
    if (rd8(cls + 0x18) & 8) {
        r = (int32_t)call1(R, f_804f750, t + 0x3d) > (int32_t)(int16_t)rd16(cls + 0x10);   // UNTESTED: never ran
    } else {
        uint32_t n = (rd8(t + 0x40) << 8) + rd8(t + 0x3e);
        r = !(rd8(rd32(0x856aa74u) + (n >> 3)) & (1u << (n & 7)));
    }
    if (r) { wr32(t + 0xc, rd32(t + 0xc) | 0x80000u); }
    return r;
}

// 804f980: read only
static inline uint32_t walk_bit(uint32_t p) {
    uint32_t x = rd16(p), y = rd16(p + 2), row = rd8(GROUND + 0xc + square_of((x >> 8) | (y & 0xff00))) & 0xf;
    uint32_t o = row * 14, c = rd8(0x81aa328u + o);
    if (c & 1) { return 1; }
    if (!(c & 0x3c)) { return 0; }
    uint32_t line = (0xff - ((y & 0x1fe) >> 1)) >> 5;
    return rd8(0x81aa32eu + line + o) & (1u << (7 - ((x >> 6) & 7)));
}

// 80eeff0: result 0/1
static inline uint32_t in_water(CPU *R, uint32_t t) {
    uint32_t f = rd32(t + 0xc);
    if ((f & 0x80002) || (rd8(0x81a7ba8u + rd8(t + 0x30) * 26) & 2)) { return 0; }
    uint32_t x = rd16(t + 0x3d), y = rd16(t + 0x3f);
    if ((int16_t)call2(R, f_804e940, x, y) < (int16_t)rd16(t + 0x41)) { return 0; }
    if (walk_bit(t + 0x3d) & 0xff) {
        uint32_t m = rd32(t + 0x10);
        if (m & 0x1000000) wr32(t + 0x10, m & ~0x1000000u);
        return 0;
    }
    uint32_t m = rd32(t + 0x10);
    if (!(m & 0x800000)) { return 1; }
    if (rd16(t + 0x9f)) { return 0; }
    x = rd16(t + 0x3d), y = rd16(t + 0x3f);
    uint32_t row = rd8(GROUND + 0xc + square_of((x >> 8) | (y & 0xff00))) & 0xf;
    if (rd8(0x81aa328u + row * 14) & 0x3c) {
        if (m & 0x1000000) { return 0; }
        return 1;
    }
    return 1;
}

// 80d43a0: complete
static inline void step_43a0(CPU *R, uint32_t t) {
    if (in_water(R, t)) {
        uint32_t v = rd32(t + 0xc);
        if (v & 0x100000) wr32(t + 0xc, v & ~0x100000u);
        set_state(R, t, 2);
    }
    uint32_t f = rd32(t + 0xc);
    if (f & 0x80000) { return; }
    if (rd8(0x849d17cu) & 0x80) { uint32_t h = rd16(t + 0x6c); if (rd16(t + 0x6e) != h) wr16(t + 0x6e, h); return; }
    int32_t hp = (int16_t)rd16(t + 0x6e);
    if (hp > 0) {
        uint32_t row = type_row(rd8(t + 0x2b));
        if ((rd8(0x81a7090u + row) & 8) && !(rd8(0x849d188u) & 7)) {
            int32_t max = (int16_t)rd16(t + 0x6c);
            if (max <= hp) { wr8(t + 0xb0, 0xff); }
            else { wr16(t + 0x6e, rd8(0x81a707au + row) + (uint32_t)hp); }
            uint32_t v = rd32(t + 0x14), n;
            if ((max >> 2) >= (int16_t)rd16(t + 0x6e)) { n = v | 0x1000; } else { n = v & ~0x1000u; }
            if (n != v) wr32(t + 0x14, n);
        }
        if (f & 8) {
            f &= ~8u;
            uint32_t state = rd8(t + 0x2c);
            wr32(t + 0xc, f);
            if (state != 0x1f && !(f & 0x100000)) { set_state(R, t, 0x1f); }
        }
        return;
    }
    if (f & 0x100000) wr32(t + 0xc, f & ~0x100000u);
    set_state(R, t, 3);
}

// 80def50: complete
static inline void step_def50(uint32_t t) {
    if (rd8(t + 0x2b) != 5 || (rd8(t + 0x2e) & 3)) return;
    uint32_t x = rd16(t + 0x3d), y = rd16(t + 0x3f);
    int32_t side = (int8_t)rd8(t + 0x2f);
    int32_t id = (int16_t)rd16(GROUND + 6 + square_of((x >> 8) | (y & 0xff00)));
    for (uint32_t o = rd32(THINGS + (uint32_t)id * 4); o; o = thing_at(rd16(o + 0x20))) {
        if (rd8(o + 0x2a) == 1 && rd8(o + 0x2b) == 5) {
            uint32_t s = rd8(o + 0x2f);
            if ((int8_t)s != side) { uint32_t n = (s << 6) & 0xff; if (rd8(o + 0xb2) != n) wr8(o + 0xb2, n); }
        }
    }
}

// the early exits of the functions that stay as they are: 1 if the original has to run
static inline int need_e0270(uint32_t t) { return !(rd8(t + 0x2e) & 7) && rd8(t + 0x2b) == 7; }
static inline int need_d4690(uint32_t t) {
    uint32_t mask = rd8(0x81a708fu + type_row(rd8(t + 0x2b)));
    return !(rd8(t + 0x2e) & mask) || (rd32(t + 0x14) & 0x800);
}
static inline int need_d9bd0(uint32_t t) {
    if (rd8(0x849d17cu) & 0x20) return 0;
    if (rd8(t + 0x2b) == 7 || !(rd8(0x81a6f79u + rd8(t + 0x2c) * 5) & 2) || rd16(t + 0x9f)) return 0;
    return rd16(t + 0x87) >= 0x100;
}
static inline int need_da2a0(uint32_t t) {
    if (rd8(t + 0x2e) & 0xf) return 0;
    if (rd32(0x84922dcu) != t && rd8(t + 0x2c) == 0x17) return 0;
    return rd8(t + 0x2f) != 0xff;
}

// ---------------------------------------------------------------- hooks

void person_d42a0(CPU *R, void (*orig)(CPU *)) { (void)orig; step_42a0(R, rd32(R->esp + 4)); R->esp += 4; }
void person_1fed0(CPU *R, void (*orig)(CPU *)) { (void)orig; step_1fed0(rd32(R->esp + 4)); R->esp += 4; }
void person_e9050(CPU *R, void (*orig)(CPU *)) { (void)orig; uint32_t r = step_e9050(R, rd32(R->esp + 4)); R->eax = r; R->esp += 4; }
void person_d43a0(CPU *R, void (*orig)(CPU *)) { PROFILE(0xe2) (void)orig; step_43a0(R, rd32(R->esp + 4)); R->esp += 4; }
void person_eeff0(CPU *R, void (*orig)(CPU *)) { (void)orig; uint32_t r = in_water(R, rd32(R->esp + 4)); R->eax = r; R->esp += 4; }
void person_4f980(CPU *R, void (*orig)(CPU *)) { (void)orig; R->eax = walk_bit(rd32(R->esp + 4)); R->esp += 4; }
void person_def50(CPU *R, void (*orig)(CPU *)) { (void)orig; step_def50(rd32(R->esp + 4)); R->esp += 4; }

int person_step(CPU *R, uint32_t esp, uint32_t esi) { PROFILE(0xe0)      // at 80d32ba, on at 80d32d5: 80d42a0, 811fed0, 80e9050
    R->esp = esp; step_42a0(R, esi); step_1fed0(esi); step_e9050(R, esi); return 1;
}
int person_tail(CPU *R, uint32_t esp, uint32_t esi) { PROFILE(0xe1)      // at 80d3b3e, on at 80d3b62: 80d4690, 80d9bd0, 80def50, 80da2a0
    R->esp = esp; if (need_d4690(esi)) call1(R, TAIL_4690, esi);
    if (need_d9bd0(esi)) call1(R, f_80d9bd0, esi);
    step_def50(esi); if (need_da2a0(esi)) call1(R, f_80da2a0, esi);
    return 1;
}

void person_e0270(CPU *R, void (*orig)(CPU *)) {
    if (need_e0270(rd32(R->esp + 4))) { orig(R); return; }
    R->esp += 4;
}


// 80eadc0: only the two ways out that change nothing: no path, or walking and the next point is still far
void person_eadc0(CPU *R, void (*orig)(CPU *)) { PROFILE(0xe3)
    uint32_t t = rd32(R->esp + 4), n = rd16(t + 0x63);
    if (!n || (rd8(t + 0xe) & 8)) { R->esp += 4; return; }
    if (rd16(t + 0x9f) && (rd8(t + 0x13) & 2)) goto full;
    if (!(rd8(t + 0x2e) & 0xf)) goto full;
    {
        uint32_t p = 0x8555c29u + (uint32_t)(int16_t)n * 109, pts = p + 0xc;
        int32_t i = (int8_t)rd8(t + 0x67), count = (int32_t)rd8(p + 0x6c);
        uint32_t first = count ? rd32(pts + (uint32_t)i * 4) : rd32(p + 4);
        uint32_t fresh = !((first >> 16) & 0xff);      // byte 2 of the point
        uint32_t near_kind, step = 0;
        if (count - 1 > i) { near_kind = fresh ? 1 : 2; if (near_kind == 1 && rd8(pts + (uint32_t)i * 4 + 6)) step = 1; }
        else if (rd8(p + 2) & 2) near_kind = 3;
        else near_kind = fresh ? 1 : 2;
        uint32_t q = count ? pts + (step + (uint32_t)i) * 4 : p + 4;
        int32_t tx = (int16_t)((((rd8(q) & 0xfe) + 1) << 8)), ty = (int16_t)((((rd8(q + 1) & 0xfe) + 1) << 8));
        int32_t tol = (near_kind == 1 ? 0xe0 : 0x240) + 1;
        int32_t dx = (int16_t)rd16(t + 0x3d) - tx; if (dx < 0) dx = -dx; if (dx > 0x7fff) dx = 0xffff - dx;
        int32_t far = dx >= tol;
        if (!far) { int32_t dy = (int16_t)rd16(t + 0x3f) - ty; if (dy < 0) dy = -dy; if (dy > 0x7fff) dy = 0xffff - dy; far = dy >= tol; }
        if (far) { R->esp += 4; return; }
    }
full:
    orig(R);
}

