// Native versions of small functions of the turn, compared on the PC with build3ds/ref/test.sh
#include "rt.h"
#ifdef PROF      // the measuring build: these functions under numbers of their own
extern volatile uint32_t prof_cur; static inline void prof_out(uint32_t *p) { prof_cur = *p; }
#define PROFILE(n) uint32_t p_ __attribute__((cleanup(prof_out))) = prof_cur; prof_cur = 0x7C00000u + n;
#else
#define PROFILE(n)
#endif

// 80ee580: a thing has moved to new coordinates (a2: x, y, z as three words). The thing is kept in a list per ground cell
// (cell = bits 9..15 of x and y): when the cell changes it is taken out of the old list and put into the new one (+0x20 next,
// +0x22 prev, +0x24 its own handle; handle -> thing through the table at 0x8490390; list heads at ground square +6).
// The move is stored at +0x3d (x, y, z), the delta to the old position at +0x43, +0x45, +0x47 when flag 0x100 is set and 0x200 is not.
// Returns 1 if the cell changed.
#define GROUND 0x84a03e4u
#define HANDLES 0x8490390u
static inline uint32_t ground_of(uint32_t x, uint32_t y) { return GROUND + 4u * (((x & 0xfe00u) >> 7) | (y & 0xfe00u)); }
void thing_cell(CPU *R, void (*orig)(CPU *)) { PROFILE(0xe4)
    uint32_t t = rd32(R->esp + 4), a2 = rd32(R->esp + 8);
    uint32_t eax = 0;
    uint32_t ox = 0, oy = 0, oz = 0;
    if (!(rd8(t + 0x15) & 2)) { ox = rd16(t + 0x3d); oy = rd16(t + 0x3f); oz = rd16(t + 0x41); }
    uint32_t nx = rd16(a2), ny = rd16(a2 + 2);
    if (((nx ^ rd16(t + 0x3d)) & 0xfe00u) || ((ny ^ rd16(t + 0x3f)) & 0xfe00u)) {
        eax = 1;
        uint32_t a = ground_of(rd16(t + 0x3d), rd16(t + 0x3f));
        uint32_t prev = rd16(t + 0x22);
        if (prev) wr16(rd32(HANDLES + 4 * prev) + 0x20, rd16(t + 0x20));
        else wr16(a + 6, rd16(t + 0x20));
        uint32_t next = rd16(t + 0x20);
        if (next) wr16(rd32(HANDLES + 4 * next) + 0x22, rd16(t + 0x22));
        wr32(t + 0xc, rd32(t + 0xc) & 0xfffdffffu);
        uint32_t self = rd16(t + 0x24);
        wr16(t + 0x22, 0);
        uint32_t b = ground_of(nx, ny);
        uint32_t head = rd16(b + 6);
        wr16(t + 0x20, head);
        if (head) wr16(rd32(HANDLES + 4 * head) + 0x22, self);
        wr16(b + 6, self);
        wr32(t + 0xc, rd32(t + 0xc) | 0x20000u);
    }
    wr32(t + 0x3d, rd32(a2));
    wr16(t + 0x41, rd16(a2 + 4));
    uint32_t fl = rd32(t + 0x14);
    if ((fl & 0x100u) && !(fl & 0x200u)) {
        wr16(t + 0x43, (rd16(t + 0x3d) - ox) & 0xffffu);
        wr16(t + 0x45, (rd16(t + 0x3f) - oy) & 0xffffu);
        wr16(t + 0x47, (rd16(t + 0x41) - oz) & 0xffffu);
    }
    R->eax = eax;
    R->esp += 4;
}

// ---- 81178d0: can the thing t stand on / walk into the ground square of the point p? Result in eax (0, 1, 2, 3 or 4) ----
// The game's own calls (804f980: the square's flag test, 8117f10, 80665c0) are made as they are, with the same arguments.
void f_804f980(CPU *R); void f_8117f10(CPU *R); void f_80665c0(CPU *R);
#define RET_ADDR 0x8117d6bu       // the return address the callee never jumps to: only its ret pops it
static uint32_t gcall1(CPU *R, void (*f)(CPU *), uint32_t a) {
    R->esp -= 4; wr32(R->esp, a); R->esp -= 4; wr32(R->esp, RET_ADDR); f(R); R->esp += 4; return R->eax;
}
static uint32_t gcall2(CPU *R, void (*f)(CPU *), uint32_t a1, uint32_t a2) {     // arguments as the game pushes them: a2 first
    R->esp -= 4; wr32(R->esp, a2); R->esp -= 4; wr32(R->esp, a1); R->esp -= 4; wr32(R->esp, RET_ADDR); f(R); R->esp += 8; return R->eax;
}
static inline int map_bit(uint32_t v) { return (rd8(rd32(0x856aa74u) + (v >> 3)) & (1u << (v & 7))) != 0; }
static inline uint32_t sq_tab(uint32_t sq_no) { return rd8(0x81aa328u + 14 * sq_no) ; }   // ecx*2 table of the squares
void tile_walk(CPU *R, void (*orig)(CPU *)) { PROFILE(0xe5)
    uint32_t P = rd32(R->esp + 8), T = rd32(R->esp + 4), res;   // arg2 is the point, arg1 the thing
    uint32_t V = rd8(P + 1) | (rd8(P + 3) << 8);
    uint32_t G = GROUND + 4u * (((V & 0xfeu) << 1) | (V & 0xfe00u));
    uint32_t fl = rd32(T + 0x10);
    if (!(fl & 0x10007u) || (rd8(T + 0xf) & 0x20u)) goto B;
    if (rd8(G) & 4) { orig(R); return; }                 // never ran in the tests: the game does it
    if (!map_bit(V)) { orig(R); return; }                // never ran in the tests
    if (gcall1(R, f_804f980, P)) {                       // the game's flag test on the point
        if (!(rd8(G + 1) & 2)) { res = 0; goto done; }
        res = gcall2(R, f_8117f10, T, G) & 0xffu; goto done;
    }
    if (!(rd8(T + 0x12) & 0x80)) { orig(R); return; }    // UNTESTED branches: the game does them
    if (!(sq_tab(rd8(G + 0xc) & 0xf) & 0x3c)) { orig(R); return; }
    if (gcall1(R, f_80665c0, G)) { orig(R); return; }
    orig(R); return;
B:
    if (rd8(G + 1) & 2) { res = (rd8(T + 0xf) & 0x20u) ? 0 : 1; goto done; }
    if (rd8(G) & 4) { orig(R); return; }                 // UNTESTED
    if (rd8(T + 0x2b) == 1) {
        if ((sq_tab(rd8(G + 0xc) & 0xf) & 0x3c) && !(rd8(G + 3) & 1)) { orig(R); return; }   // UNTESTED
    }
    if (!map_bit(V)) { res = 3; goto done; }
    if ((fl & 0x800000u) && (fl & 0x1000000u)) { orig(R); return; }   // UNTESTED
    res = gcall1(R, f_804f980, P) ? 0 : 4;
done:
    R->eax = res;
    R->esp += 4;
}

// ---- 80e93f0: moves the position at arg1 by an offset along the angle arg4 (11 bits, tables 81ddde8 / 81de5e8), scaled by arg3 ----
// arg2 is the position (x, y, z words, read only); arg1 gets x and z added. Two calls of 804e940 (a distance of two points) give the
// length of the step. The result is left in eax as the game leaves it.
void f_804e940(CPU *R);
void pos_offset(CPU *R, void (*orig)(CPU *)) { PROFILE(0xe6)
    uint32_t E = R->esp;
    uint32_t A1 = rd32(E + 4), A2 = rd32(E + 8), A3 = rd32(E + 0xc), A4 = rd32(E + 0x10);
    uint32_t lx = rd16(A2), ly = rd16(A2 + 2), lz = rd16(A2 + 4);
    if (A3 == 0) { orig(R); return; }                   // UNTESTED: no call of the game had a zero scale
    uint32_t eax = (rd32(A2) & 0xffff0000u) | ly;       // mov ax, [A2+2]
    uint32_t ecx = ((E - 8) & 0xffff0000u) | lx;        // mov cx, [A2]: the upper half is the address of the local copy
    uint32_t r1 = gcall2(R, f_804e940, ecx, eax);
    int32_t b = (int16_t)(uint16_t)r1;                  // movsx ebx, ax
    uint32_t i = A4 & 0x7ffu;
    int32_t v1 = (int32_t)(rd32(0x81ddde8u + 4 * i) << 5) >> 16;
    int32_t v2 = (int32_t)(rd32(0x81de5e8u + 4 * i) << 5) >> 16;
    lx = (lx + (uint16_t)v1) & 0xffffu;                 // add word [local], dx
    ly = (ly + (uint16_t)v2) & 0xffffu;                 // add word [local+2], cx
    ecx = lx | (ly << 16);
    eax = ly | (lz << 16);                              // mov eax, [local+2]: y and z
    uint32_t r2 = gcall2(R, f_804e940, ecx, eax);
    int32_t d = b - (int32_t)(int16_t)(uint16_t)r2;
    int32_t m = d < 0 ? -d : d;
    if (m < 1) m = 1;
    if (m > 0x10) m = 0x10;
    int32_t s = (int32_t)((uint32_t)(m * 16) * A3) >> 8;   // (m << 8) >> 4, imul by arg3, sar 8
    if (d < 0) s = -s;
    int32_t esi = (int32_t)(A3 + (uint32_t)s);
    if (esi < 3) esi = 3;
    int32_t v3 = (int32_t)(rd32(0x81ddde8u + 4 * i) * (uint32_t)esi) >> 16;
    wr16(A1, (rd16(A1) + (uint32_t)v3) & 0xffffu);      // add word [A1], cx
    int32_t v4 = (int32_t)(rd32(0x81de5e8u + 4 * i) * (uint32_t)esi) >> 16;
    wr16(A1 + 4, (rd16(A1 + 4) + (uint32_t)v4) & 0xffffu);   // add word [A1+4], ax
    R->eax = (uint32_t)v4;
    R->esp += 4;
}
