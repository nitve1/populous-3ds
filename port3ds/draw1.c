// The person in the object walk 80673b0 (node kind 13, the game's code at 806895e/8068c37), in C.
// An AT hook: regen_d3d.sh, POPTB_AT: 806895e=walk_person=806c18c   (returns 1: on at 806c18c, the next node)
// Returns 0 before it has done anything for: other kinds (1 and 26 share the entry), and persons with a mark over them
// (effects, own selection), which stay with the game's code.
// The frame of the walk (esp) is used as the game uses it: what later code may see is the same.
#include "rt.h"
#ifdef PROF      // the measuring build: these functions under numbers of their own
extern volatile uint32_t prof_cur; static inline void prof_out(uint32_t *p) { prof_cur = *p; }
#define PROFILE(n) uint32_t p_ __attribute__((cleanup(prof_out))) = prof_cur; prof_cur = 0x7C00000u + n;
#else
#define PROFILE(n)
#endif

extern void f_80de700(CPU *R), f_80de740(CPU *R), f_80de610(CPU *R), f_8076090(CPU *R), f_8125450(CPU *R),
    f_805f4a0(CPU *R), f_805f9d0(CPU *R), f_805efd0(CPU *R), f_808a770(CPU *R);


// a call of a game function: arguments below the walk's frame, R->esp as before afterwards
static inline uint32_t wcall(CPU *R, uint32_t esp, gfn f, int n, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e, uint32_t g, uint32_t h) {
    uint32_t keep = R->esp, v[7] = { a, b, c, d, e, g, h }, s = esp - 4 * (uint32_t)n - 4;
    for (int i = 0; i < n; i++) wr32(s + 4 + 4 * (uint32_t)i, v[i]);
    wr32(s, 0x806895eu); R->esp = s; f(R); R->esp = keep; return R->eax;
}

int walk_person(CPU *R, uint32_t esp, uint32_t esi) {
    PROFILE(0xea) (void)esi;
    uint32_t rec = rd32(esp + 0x14);
    if (rd8(rec) != 13) { return 0; }
    uint32_t t = rd32(rec + 6);
    uint32_t kind = rd8(t + 0x2a), mark = rd8(t + 0x7a);
    if ((rd8(t + 0x15) & 0x90) || (rd8(t + 0x16) & 8) || (rd8(t + 0x11) & 0x40)) { return 0; }
    if (kind == 1 && ((mark & 0x80) || ((mark & 0x7e) && (rd32(0x849d168u) | rd16(0x849d16cu))))) { return 0; }
    
    { uint32_t nx = rd32(rec + 2); if (nx) { __builtin_prefetch(PTR(nx)); __builtin_prefetch(PTR(nx + 32)); } }

    uint32_t type = rd8(t + 0x3a), flags2 = rd32(t + 0x10), row = 0x81a6af8u + type * 11;
    wr32(esp + 0x3c, 0); wr32(esp + 0x20, t); wr32(esp + 0x12c, rd16(t + 0x24));
    wr32(esp + 0x198, flags2 & 0x400000 ? 0 : rd8(t + 0x39));
    uint32_t step; int32_t anim;
    if (flags2 & 0x400000) { step = 0; anim = 0x60; }
    else { step = rd8(t + 0x39); anim = (int16_t)rd16(t + 0x33); }
    uint32_t look = rd16(t + 0x35);
    uint32_t angle = ((uint32_t)((int32_t)(int16_t)rd16(rd32(0x834a350u) + 0x32) - (int32_t)(int16_t)rd16(t + 0x26) - 0x380) & 0x700) >> 8;
    anim += (int32_t)angle;
    uint32_t owner;
    if (flags2 & 0x20) {
        
        if ((wcall(R, esp, f_80de700, 1, t, 0, 0, 0, 0, 0, 0)) && (rd8(0x849d188u) & 2)) owner = (uint32_t)(int32_t)(int8_t)rd8(t + 0x2f);
        else owner = wcall(R, esp, f_80de740, 1, t, 0, 0, 0, 0, 0, 0);
        if (rd8(t + 0x2f) != rd8(0x849c6f0u)) row = 0x81a6ad7u + rd8(t + 0x3a) * 11;
    } else owner = (uint32_t)(int32_t)(int8_t)rd8(t + 0x2f);
    wr32(esp + 0x44, owner); wr32(esp + 0x7c, t + 0x2f);

    uint32_t special = 0, raised = 0;      // special: the shaman (drawn by 805efd0, sizes projected); raised: sizes projected only
    kind = rd8(t + 0x2a);
    if (kind == 1 && rd8(t + 0x2b) == 7) { special = raised = 1; anim += (int32_t)(owner * 8); }
    else if (kind == 0xa && rd8(t + 0x2b) == 0xc && rd8(t + 0x74) == 7) {
        raised = 1;
        if (!rd8(t + 0x78)) { special = 1; anim += (int32_t)(owner * 8); }
    }
    wr8(esp + 0x11, special);
    uint32_t bank = (uint32_t)(anim * 6) + rd32(0x819df44u);
    uint32_t flags = rd8(bank) ? 1 : 0;
    if (look & 0xa000) flags |= 2;
    if (look & 0x4000) flags |= 4;
    uint32_t frame = rd16(rd32(bank + 2) + step * 2);
    uint32_t size = frame * 6 + rd32(0x819df48u);
    int32_t w = (int32_t)rd8(size + 2), h = (int32_t)rd8(size + 3);
    wr32(esp + 0x28, (uint32_t)w); wr32(esp + 0x24, (uint32_t)h);
    int32_t x = (int16_t)rd16(rec + 0xa), y = (int16_t)rd16(rec + 0xc);
    wr32(esp + 0x18, (uint32_t)x); wr32(esp + 0x1c, (uint32_t)y);

    if (raised) {
        
        uint32_t level = 0u - rd32(esp + 0x30);
        wr8(0x849d164u, 1); wr32(esp + 0x3c, 1); wr32(0x849bc86u, level);
        wcall(R, esp, f_8076090, 3, level, esp + 0x28, esp + 0x24, 0, 0, 0, 0);
    } else if (rd32(0x849c669u) & 0x380) {
        
        uint32_t level = rd32(esp + 0x30);
        wr32(0x849bc86u, level); wr8(0x849d164u, 1); wr32(esp + 0x3c, 1);
        wcall(R, esp, f_8076090, 3, level, esp + 0x28, esp + 0x24, 0, 0, 0, 0);
    }
    if ((rd8(0x847ca1cu) & 8) && !(rd8(t + 0x15) & 0x10) && !(rd8(t + 0x11) & 8)
        && rd8(t + 0x2a) == 1 && rd8(0x849c6f0u) == rd8(t + 0x2f) && (int16_t)rd16(t + 0x6c) > (int16_t)rd16(t + 0x6e)) {
              // the bar of health over a hurt own person
        uint32_t up = (uint32_t)((int32_t)(rd32(esp + 0x24) * 24) / 32);
        wcall(R, esp, f_8125450, 3, t, rd32(esp + 0x18), rd32(esp + 0x1c) - up, 0, 0, 0, 0);
    }
    x = (int32_t)rd32(esp + 0x18); y = (int32_t)rd32(esp + 0x1c);
    uint32_t who = special ? 0xffffffffu : owner;
    if (who != 0xffffffffu) {
        if (!rd8(row + 5)) { wcall(R, esp, f_805f4a0, 5, frame, (uint32_t)x, (uint32_t)y, flags, who, 0, 0); }
        else { wcall(R, esp, f_805f9d0, 7, frame, (uint32_t)x, (uint32_t)y, flags, who, rd8(row + 5), rd8(row + 6)); }
    } else { wcall(R, esp, f_805efd0, 4, frame, (uint32_t)x, (uint32_t)y, flags, 0, 0, 0); }
    if (rd8(t + 0x10) & 0x10) { wcall(R, esp, f_808a770, 2, 0xcf, t, 0, 0, 0, 0, 0); }

    w = (int32_t)rd32(esp + 0x28); h = (int32_t)rd32(esp + 0x24);
    x = (int32_t)((uint32_t)x - (uint32_t)(w / 2)); y = (int32_t)((uint32_t)y - (uint32_t)h);
    wr32(esp + 0x18, (uint32_t)x); wr32(esp + 0x1c, (uint32_t)y);
    // is the mouse over it? then it is the thing picked
    uint32_t id = rd32(esp + 0x12c);
    if (!(rd8(0x849c663u) & 0x40)) {
        if (!(rd8(t + 0x35) & 0x80)) return 1;
        int32_t mx = (int16_t)rd16(0x847caa0u), my = (int16_t)rd16(0x847caa2u);
        if (wcall(R, esp, f_80de610, 1, t, 0, 0, 0, 0, 0, 0) & 0xff) return 1;
        if (mx < x || w + x < mx || my < y || h + y < my) return 1;
        
        wr16(0x847caceu, 0);
    } else {
        if (rd16(0x847cac2u) != id) return 1;
        
        wr16(0x847caceu, 0); wr32(0x847ca1cu, rd32(0x847ca1cu) | 0x100);
    }
    wr16(0x847cac2u, id); wr16(0x847cac4u, (uint32_t)x); wr16(0x847cac6u, (uint32_t)y); wr16(0x847cac8u, (uint32_t)w); wr16(0x847cacau, (uint32_t)h);
    return 1;
}

// 805f9d0: the sprite of a person put together from its layers (POPTB_NATIVE=805f9d0=sprite_layers).
// (frame, x, y, flags, tribe, type, variant). Draws each layer of the frame that passes; returns 0.
extern void f_81162e0(CPU *R), f_8116430(CPU *R);
static inline void gcall(CPU *R, uint32_t s, gfn f, int n, const uint32_t *a) {
    for (int i = 0; i < n; i++) wr32(s + 4 + 4 * (uint32_t)i, a[i]);
    wr32(s, 0x805f9d0u); R->esp = s; f(R);
}
void sprite_layers(CPU *R, void (*orig)(CPU *)) {
    PROFILE(0xeb) (void)orig;
    uint32_t esp = R->esp;
    uint32_t frame = rd16(esp + 4), flags = rd8(esp + 16);
    int32_t x = (int16_t)rd16(esp + 8), y = (int16_t)rd16(esp + 12), tribe = (int8_t)rd8(esp + 20), type = (int8_t)rd8(esp + 24), variant = (int8_t)rd8(esp + 28);
    uint32_t mirror = flags & 1, plain = !(flags & 2), extra = (flags & 4) << 1;
    uint32_t list = esp - 0x40, part = rd16(rd32(0x819df48u) + frame * 6) * 10 + rd32(0x819df4cu);
    while (rd32(0x819df4cu) < part) {
        uint32_t attr = rd16(part + 6), t = (attr & 0x1f0) >> 4;
        int take = t == 0 ? (attr >> 8 & 0xfe) != 2 || plain
                 : t == 1 ? tribe == (int32_t)(attr >> 9)
                 : type == (int32_t)t && variant == (int32_t)(attr >> 9);
        uint32_t img;
        if (take && rd32(0x819df18u) < (img = rd16(part) + rd32(0x819df18u))) {
            uint32_t look = (attr & 0xf) | extra, mode = rd8(0x849d164u);
            if (mirror) look ^= 1;
            
            wr32(0x81da074u, look);
            uint32_t oy = rd16(part + 4);
            int32_t dx = (int16_t)(mirror ? 0u - (rd16(part + 2) + rd16(img + 4)) : rd16(part + 2)), dy = (int16_t)oy;
            if (mode == 1) { 
                uint32_t level = rd32(0x849bc86u), px = esp - 8, py = esp - 12, pw = esp - 16, ph = esp - 20;
                wr32(px, (uint32_t)dx); wr32(py, (uint32_t)dy);
                gcall(R, list, f_8076090, 3, (uint32_t[]){ level, px, py });
                level = rd32(0x849bc86u);
                wr32(pw, rd16(img + 4)); wr32(ph, rd16(img + 6));
                gcall(R, list, f_8076090, 3, (uint32_t[]){ level, pw, ph });
                gcall(R, list, f_8116430, 5, (uint32_t[]){ rd32(px) + (uint32_t)x, rd32(py) + (uint32_t)y, img, rd32(pw), rd32(ph) });
            } else if (mode == 2 && (int16_t)rd16(0x849c6cfu) > 0x280) { 
                int32_t sx = (((int16_t)rd16(0x849c6cfu) * 256 / 0x280) * 30) / 32;
                int32_t sy = (((int16_t)rd16(0x849c6d1u) * 256 / 0x1e0) * 30) / 32;
                gcall(R, list, f_8116430, 5, (uint32_t[]){ (uint32_t)(dx * sx / 256 + x), (uint32_t)(dy * sy / 256 + y), img,
                      (uint32_t)((int32_t)(rd16(img + 4) * (uint32_t)sx) / 256), (uint32_t)((int32_t)(rd16(img + 6) * (uint32_t)sy) / 256) });
            } else { gcall(R, list, f_81162e0, 3, (uint32_t[]){ (uint32_t)(dx + x), (uint32_t)(dy + y), img }); }
        }
        part = rd16(part + 8) * 10 + rd32(0x819df4cu);
    }
    wr32(0x81da074u, 0); wr8(0x849d164u, 0);
    R->eax = 0; R->esp = esp + 4;
}
