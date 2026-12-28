// Native versions for the animation of a thing, compared on the PC with build3ds/ref/test.sh
#include "rt.h"

#define RET_ADDR 0x8117d6bu       // a return address the callee never jumps to: only its ret pops it
static uint32_t gcall2(CPU *R, void (*f)(CPU *), uint32_t a1, uint32_t a2) {     // pushed as the game does: a2 first, a1 is arg1
    R->esp -= 4; wr32(R->esp, a2); R->esp -= 4; wr32(R->esp, a1); R->esp -= 4; wr32(R->esp, RET_ADDR); f(R); R->esp += 8; return R->eax;
}

void f_80bf740(CPU *R);

// 80bf740: puts the record number arg2 at the position arg1 (x low word, y high word) into the list of its ground cell
// (cell = bits 9..15 of x and y, 128 x 128 cells, 10 bytes each at 85bcfd4). A cell with 1500 records or more gives up its last record.
void anim_list_add(CPU *R, void (*orig)(CPU *)) {
    uint32_t E = R->esp;
    uint32_t pos = rd32(E + 4), ctr = rd32(E + 8);
    uint32_t cell_base = rd32(0x85bcfd4u), rec_base = rd32(0x85bcd90u);
    uint32_t cidx = ((pos & 0xfe00u) >> 9) + ((((pos >> 16) & 0xfe00u) >> 9) << 7);
    uint32_t S = cell_base + 10 * cidx;
    uint32_t ecx = ctr;
    uint32_t rec = rec_base + ecx * 8;
    // Rare paths (never ran in the tests) go to the game before anything is written: a full cell (1500 or more records),
    // a record that is in a list already, and an empty cell.
    if ((int16_t)rd16(S + 8) >= 0x5dc || rd32(rec + 4) != 0xffffffffu || rd32(S) == 0xffffffffu) { orig(R); return; }
    wr32(rec_base + ecx * 8, pos);
    wr32(rec_base + ecx * 8 + 4, 0xfffffffeu);
    uint32_t h = rd32(S);
    wr32(rec_base + h * 8 + 4, ecx); wr32(S, ecx);
    wr16(S + 8, (rd16(S + 8) + 1) & 0xffffu);
    int32_t t2 = (int16_t)rd16(rd32(0x85bcfc8u) + 2 * cidx);
    if (t2 >= 0) {
        uint32_t fb = rd32(0x85bcfd8u) + 8 * (uint32_t)t2;
        wr8(fb + 2, rd8(fb + 2) & 0xfdu);
        wr8(fb + 3, (rd8(fb + 3) + 1) & 0xffu);
        R->eax = rd32(0x85bcfd8u);
    } else R->eax = rd32(0x85bcfc8u);
    R->esp += 4;
}

// 80bf630: four calls of 80bf740 for the position at arg1 and its neighbours 16 units to the left and up, each with the next
// number of the counter 85bcfd0 (0 .. 0xffff, wraps to 0).
void anim_four(CPU *R, void (*orig)(CPU *)) {
    uint32_t A = rd32(R->esp + 4);
    uint32_t pos = rd32(A + 0x3d);
    uint32_t x = pos & 0xffffu, y = pos >> 16;
    for (int k = 0; k < 4; k++) {
        if (k == 1) x = (x - 16) & 0xffffu;                       // sub word [local], 0x10
        if (k == 2) y = (y - 16) & 0xffffu;                       // sub word [local+2], 0x10
        if (k == 3) x = (x + 16) & 0xffffu;                       // add word [local], 0x10
        uint32_t c = rd32(0x85bcfd0u);
        uint32_t nw = c + 1;
        wr32(0x85bcfd0u, ((int32_t)nw >= 0x10000) ? 0 : nw);
        R->eax = gcall2(R, f_80bf740, x | (y << 16), c);
    }
    R->esp += 4;
}
