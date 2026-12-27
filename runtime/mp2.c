// The game's music (MPEG-2 layer II in Sound/PopDrones22.SDT) decoded natively. Takes the place of the guest function
// 53f700, one frame: ecx = decoder object, [esp+4] = output or 0. The allocation, grouping and scale tables are read
// from the game's own data.
// The game plays the music at half rate: it runs the full 32 band synthesis and drops every second sample, so
// everything above 5.5 kHz folds back as noise. Here half rate is a true 16 band synthesis: less work and no folding.
#include "rt.h"
#include <math.h>

#ifdef __3DS__
extern unsigned long long svcGetSystemTick(void);
#define TICK() svcGetSystemTick()
#else
#define TICK() 0ull
#endif
unsigned long long mp2_time;   // ticks spent here
int mp2_exact;   // tools/mp2test.c: fold like the game, to compare the samples

typedef struct { uint32_t obj, used; int pos; float v[2][64][32]; } Synth;   // v[channel][vector element][time, twice]
static Synth syn[3];
static float win[2][32][16];   // [0] 32 bands, [1] 16 bands
static float co[3][16][16];                   // odd outputs of the 32, 16 and 8 point transforms
static float c4[4][4];

static void tables(void) {
    for (int i = 0, n = 32; i < 3; i++, n /= 2)
        for (int p = 0; p < n / 2; p++) for (int k = 0; k < n / 2; k++) co[i][p][k] = (float)cos((2 * p + 1) * (2 * k + 1) * M_PI / (2 * n));
    for (int p = 0; p < 4; p++) for (int k = 0; k < 4; k++) c4[p][k] = (float)cos(p * (2 * k + 1) * M_PI / 8);
    float d[512];
    for (int i = 0; i <= 256; i++) {
        float x = (float)(int32_t)rd32(GA(0x5b6548u) + 4u * (uint32_t)i) / 2;   // 32768 / 65536
        if (i >> 6 & 1) x = -x;   // the table is the smooth prototype, the window changes sign every 64
        d[i] = x; if (i) d[(512 - i) & 511] = i & 63 ? -x : x;
    }
    for (int j = 0; j < 32; j++) for (int t = 0; t < 16; t++) { win[0][j][t] = d[32 * t + j]; if (j < 16) win[1][j][t] = d[(16 * t + j) * 2]; }
}

// X[p] = sum of x[k] cos(p (2k+1) pi / 2n), n = 32 >> lev; x is overwritten
static void dct(float *x, float *X, int n, int lev, int step) {
    for (; n > 4; n /= 2, lev++, step *= 2) {
        float o[16]; int h = n / 2;
        for (int k = 0; k < h; k++) { float a = x[k], b = x[n - 1 - k]; x[k] = a + b; o[k] = a - b; }
        for (int p = 0; p < h; p++) {
            const float *c = co[lev][p]; float s = 0;
            for (int k = 0; k < h; k += 4) s += o[k] * c[k] + o[k + 1] * c[k + 1] + o[k + 2] * c[k + 2] + o[k + 3] * c[k + 3];
            X[(2 * p + 1) * step] = s;
        }
    }
    for (int p = 0; p < 4; p++) X[p * step] = x[0] * c4[p][0] + x[1] * c4[p][1] + x[2] * c4[p][2] + x[3] * c4[p][3];
}

static void synth(float (*v)[32], int pos, float *x, int half, int skip, int16_t *out, int stride) {
    int n = half ? 16 : 32; float X[32];
    dct(x, X, n, half, 1);
    for (int m = 0; m < 2 * n; m++) {
        int p = n / 2 + m;
        float y = p < n ? X[p] : p == n ? 0 : p < 2 * n ? -X[2 * n - p] : -X[p - 2 * n];
        v[m][pos] = v[m][pos + 16] = y;
    }
    for (int j = 0; j < n; j += skip, out += stride) {
        const float *a = v[j] + pos, *b = v[n + j] + pos, *w = win[half][j];
        float s = a[0] * w[0] + b[1] * w[1] + a[2] * w[2] + b[3] * w[3] + a[4] * w[4] + b[5] * w[5] + a[6] * w[6] + b[7] * w[7]
                + a[8] * w[8] + b[9] * w[9] + a[10] * w[10] + b[11] * w[11] + a[12] * w[12] + b[13] * w[13] + a[14] * w[14] + b[15] * w[15];
        *out = s >= 32767 ? 32767 : s <= -32768 ? -32768 : (int16_t)((int)(s + 32768.5f) - 32768);
    }
}

// the input is a ring of 8 KB with its first 4 bytes repeated behind it; positions are in bits and wrap at 16 bits
typedef struct { const uint8_t *p; uint32_t pos; } Bits;
static inline uint32_t get(Bits *b, uint32_t n) {
    uint32_t w; memcpy(&w, b->p + (b->pos >> 3), 4);
    w = __builtin_bswap32(w) << (b->pos & 7) >> (32 - n);
    b->pos = (b->pos + n) & 0xffff;
    return w;
}
static inline int sync(const Bits *b) { const uint8_t *p = b->p + (b->pos >> 3); return p[0] == 0xff && (p[1] & 0xf0) == 0xf0; }

// The sums of one frame: three quarters of the work, and nothing in them needs the lock. The 3DS does them on its second core.
typedef struct { Bits b; Synth *z; int lim, chans, bound, use, h16, half; int16_t *out; const uint8_t (*al)[2]; const uint8_t (*sc)[2][3]; const int16_t *const *at; } Sums;
static void sums(void *a_) {
    Sums *u = a_; unsigned long long t0 = TICK(); Bits b = u->b; Synth *z = u->z; int lim = u->lim, chans = u->chans, bound = u->bound, use = u->use, h16 = u->h16, half = u->half;
    const uint8_t (*al)[2] = u->al; const uint8_t (*sc)[2][3] = u->sc; const int16_t *const *at = u->at;
    const float *mul = (const float *)PTR(GA(0x975b68u));   // [quantiser][scale factor]
    int16_t *out = u->out;
    for (int g = 0; g < 12; g++) {
        float x[3][2][32]; memset(x, 0, sizeof x);
        for (int s = 0; s < lim; s++) for (int c = 0; c < chans; c++) {
            int a = al[s][c]; if (!a) continue;
            uint32_t bits = (uint32_t)at[s][a * 2]; int d = at[s][a * 2 + 1], share = s >= bound && chans == 2;
            float q[3]; int row[3], grp = d > 0;
            if (grp) { const int32_t *e = (const int32_t *)PTR(rd32(GA(0x5b6ab0u) + 4u * (uint32_t)d)) + 3 * get(&b, bits); for (int i = 0; i < 3; i++) row[i] = e[i]; }
            else for (int i = 0; i < 3; i++) q[i] = (float)((int)get(&b, bits) + d);
            if (s < use) for (int k = c; k < (share ? 2 : c + 1); k++) {
                int f = sc[s][k][g >> 2];
                if (grp) for (int i = 0; i < 3; i++) x[i][k][s] = mul[row[i] * 64 + f];
                else { float m = mul[bits * 64 + (uint32_t)f]; for (int i = 0; i < 3; i++) x[i][k][s] = q[i] * m; }
            }
            if (share) break;
        }
        if (out) for (int i = 0; i < 3; i++) {
            z->pos = (z->pos - 1) & 15;
            for (int c = 0; c < chans; c++) synth(z->v[c], z->pos, x[i][c], h16, half && !h16 ? 2 : 1, out + c, chans);
            out += (half ? 16 : 32) * chans;
        }
    }
    u->b = b; mp2_time += TICK() - t0;
}
__attribute__((weak)) void run_aside(void (*f)(void *), void *a) { f(a); }

// On the 3DS the frames are there decoded already (port3ds/gamepatch.c). mus_end: where the last full read of the file ended
uint32_t mus_end, mus_packed;
__attribute__((weak)) int music_packed(uint32_t at, int16_t *out) { return 0; }

void mp2_frame(CPU *R, void (*orig)(CPU *)) {
    uint32_t o = R->ecx, outp = rd32(R->esp + 4);
    if (rd32(o) != GA(0x5712a0u)) { orig(R); return; }   // only the kind of decoder that reads from a file
    uint32_t ring0 = rd16(o + 0x2404) >> 3; mus_end = 0;
    R->esp -= 4; wr32(R->esp, 0); dispatch(R, rd32(rd32(o) + 4));   // refill the ring: 8 KB from here on
    R->esp += 8;   // return address and argument

    unsigned long long t0 = TICK();
    Bits b = {PTR(rd32(o + 0x11bc)), (rd16(o + 0x2404) + 7u) & 0xfff8};
    int n = 0;
    while (n < 8192 && !sync(&b)) b.pos = (b.pos + 8) & 0xffff, n++;
    while (n < 8192 && sync(&b)) b.pos = (b.pos + 8) & 0xffff, n++;
    b.pos = (b.pos + 4) & 0xffff;
    if (n >= 8192) { wr16(o + 0x2404, b.pos); R->eax = 0xffffffff; return; }
    uint32_t hdr = ((b.pos >> 3) - 1) & 8191, where = mus_end ? mus_end - 8192 + ((hdr - ring0) & 8191) : 0;
    get(&b, 1);
    int layer = 4 - (int)get(&b, 2), crc = !get(&b, 1), br = (int)get(&b, 4), fr = (int)get(&b, 2), pad = (int)get(&b, 1);
    get(&b, 1);
    int mode = (int)get(&b, 2), ext = (int)get(&b, 2);
    get(&b, 4);
    int chans = mode == 3 ? 1 : 2, lsf = rd32(o + 0xac) != 0;
    fr += rd32(o + 0xa8) ? 6 : 3 * (int)rd32(o + 0xac);
    wr32(o + 4, layer); wr32(o + 0x11c8, crc); wr32(o + 0x11cc, br); wr32(o + 0x11d0, fr); wr32(o + 0x11d4, pad); wr32(o + 0x11d8, mode); wr32(o + 0x11dc, ext);
    wr32(o + 0x1c, chans); wr32(o + 8, rd32(GA(0x5b6210u) + 4u * (uint32_t)(48 * rd32(o + 0xac) + br)));
    if (crc) get(&b, 16);

    uint32_t t = lsf ? 4 : rd32(GA(0x5b63f8u) + 4u * (uint32_t)((fr * 2 - chans) * 16 + br));
    int lim = (int)rd32(GA(0x5b6510u) + 4 * t), bound = mode == 1 ? ext * 4 + 4 : lim;
    uint32_t tab = rd32(GA(0x5b64f8u) + 4 * t);
    if (t > 4 || lim > 32) { wr16(o + 0x2404, b.pos); R->eax = 0xffffffff; return; }
    if (bound > lim) bound = lim;
    wr32(o + 0xb0, lim); wr32(o + 0xb4, bound);
    if (where && outp && lsf && br == 11 && chans == 2 && !rd32(GA(0x5b1b08u)) && !mp2_exact && music_packed(where, (int16_t *)PTR(outp))) {     // 112 kbit/s, 22050 Hz
        wr16(o + 0x2404, ((hdr + 731 + (uint32_t)pad) * 8) & 0xffff); mp2_time += TICK() - t0; mus_packed++; R->eax = 1; return;
    }

    uint8_t al[32][2], si[32][2], sc[32][2][3]; const int16_t *at[32];
    for (int s = 0; s < lim; s++) {
        const int16_t *a = at[s] = (const int16_t *)PTR(tab); uint32_t nb = (uint32_t)a[0];
        for (int c = 0; c < chans; c++) al[s][c] = c && s >= bound ? al[s][0] : (uint8_t)get(&b, nb);
        tab += 4u << nb;
    }
    for (int s = 0; s < lim; s++) for (int c = 0; c < chans; c++) if (al[s][c]) si[s][c] = (uint8_t)get(&b, 2);
    for (int s = 0; s < lim; s++) for (int c = 0; c < chans; c++) if (al[s][c]) {
        uint8_t *q = sc[s][c]; int k = si[s][c];
        q[0] = (uint8_t)get(&b, 6);
        q[1] = k == 0 || k == 3 ? (uint8_t)get(&b, 6) : q[0];
        q[2] = k == 2 ? q[0] : k == 3 ? q[1] : (uint8_t)get(&b, 6);
    }

    static int ready; if (!ready) { tables(); ready = 1; }
    static uint32_t clock_; Synth *z = &syn[0];
    for (int i = 0; i < 3; i++) { if (syn[i].obj == o) { z = &syn[i]; break; } if (syn[i].used < z->used) z = &syn[i]; }
    if (z->obj != o || !rd32(o + 0x11f4)) { memset(z, 0, sizeof *z); z->obj = o; }
    z->used = ++clock_;
    int half = rd32(GA(0x5b1b08u)) != 0, h16 = half && !mp2_exact, use = h16 ? 16 : 32;
    Sums u = {b, z, lim, chans, bound, use, h16, half, outp ? (int16_t *)PTR(outp) : NULL, (const uint8_t (*)[2])al, (const uint8_t (*)[2][3])sc, at};
    mp2_time += TICK() - t0; run_aside(sums, &u); b = u.b;
    wr16(o + 0x2404, b.pos);
    R->eax = 1;
}
