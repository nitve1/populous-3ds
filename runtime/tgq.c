// The game's movies (EA TGQ files): pictures of 320 pixels in MPEG-1 style blocks, every one complete by itself, and
// sound in EA's ADPCM. Written for the ARM11 of the 3DS: integers only, whole words of bits, empty blocks cut short.
#include "tgq.h"
#include <string.h>

// ---- tables of MPEG-1 (ISO 11172-2, tables B.5 and B.14) ----
static const uint8_t zigzag[64] = {0,1,8,16,9,2,3,10,17,24,32,25,18,11,4,5,12,19,26,33,40,48,41,34,27,20,13,6,7,14,21,28,35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,51,58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63};
static const uint8_t intra[64] = {8,16,19,22,26,27,29,34,16,16,22,24,27,29,34,37,19,22,26,27,29,34,34,38,22,22,26,27,29,34,37,40,22,26,27,29,32,35,40,48,26,27,29,32,35,40,48,58,26,27,29,34,38,46,56,69,27,29,35,38,46,56,69,83};
static const uint8_t dcl[9][2] = {{4,3},{0,2},{1,2},{5,3},{6,3},{14,4},{30,5},{62,6},{126,7}};
static const uint8_t dcc[9][2] = {{0,2},{1,2},{2,2},{6,3},{14,4},{30,5},{62,6},{126,7},{254,8}};
// code, bits, run, level (the sign follows the code)
static const uint16_t ac[][4] = {
    {3,2,0,1},{3,3,1,1},{4,4,0,2},{5,4,2,1},{5,5,0,3},{7,5,3,1},{6,5,4,1},{6,6,1,2},{7,6,5,1},{5,6,6,1},{4,6,7,1},
    {6,7,0,4},{4,7,2,2},{7,7,8,1},{5,7,9,1},{38,8,0,5},{33,8,0,6},{37,8,1,3},{36,8,3,2},{39,8,10,1},{35,8,11,1},{34,8,12,1},{32,8,13,1},
    {10,10,0,7},{12,10,1,4},{11,10,2,3},{15,10,4,2},{9,10,5,2},{14,10,14,1},{13,10,15,1},{8,10,16,1},
    {29,12,0,8},{24,12,0,9},{19,12,0,10},{16,12,0,11},{27,12,1,5},{20,12,2,4},{28,12,3,3},{18,12,4,3},{30,12,6,2},{21,12,7,2},{17,12,8,2},{31,12,17,1},{26,12,18,1},{25,12,19,1},{23,12,20,1},{22,12,21,1},
    {26,13,0,12},{25,13,0,13},{24,13,0,14},{23,13,0,15},{22,13,1,6},{21,13,1,7},{20,13,2,5},{19,13,3,4},{18,13,5,3},{17,13,9,2},{16,13,10,2},{31,13,22,1},{30,13,23,1},{29,13,24,1},{28,13,25,1},{27,13,26,1},
    {31,14,0,16},{30,14,0,17},{29,14,0,18},{28,14,0,19},{27,14,0,20},{26,14,0,21},{25,14,0,22},{24,14,0,23},{23,14,0,24},{22,14,0,25},{21,14,0,26},{20,14,0,27},{19,14,0,28},{18,14,0,29},{17,14,0,30},{16,14,0,31},
    {24,15,0,32},{23,15,0,33},{22,15,0,34},{21,15,0,35},{20,15,0,36},{19,15,0,37},{18,15,0,38},{17,15,0,39},{16,15,0,40},{31,15,1,8},{30,15,1,9},{29,15,1,10},{28,15,1,11},{27,15,1,12},{26,15,1,13},{25,15,1,14},
    {19,16,1,15},{18,16,1,16},{17,16,1,17},{16,16,1,18},{20,16,6,3},{26,16,11,2},{25,16,12,2},{24,16,13,2},{23,16,14,2},{22,16,15,2},{21,16,16,2},{31,16,27,1},{30,16,28,1},{29,16,29,1},{28,16,30,1},{27,16,31,1}};
enum { ESC = 62, END = 63 };
// Two steps: the first 9 bits, and for codes that begin with at least 7 zeros the 9 bits after those. bits | run << 8 | level << 16
static uint32_t t1[512], t2[1024]; static uint8_t dct[2][512]; static int ready;
void tgq_tables(void) {
    for (unsigned i = 0; i < sizeof ac / sizeof *ac; i++) {
        uint32_t code = ac[i][0], n = ac[i][1], v = n | ac[i][2] << 8 | (uint32_t)ac[i][3] << 16;
        if (n <= 9) for (uint32_t k = 0; k < 1u << (9 - n); k++) t1[code << (9 - n) | k] = v;
        else for (uint32_t k = 0; k < 1u << (16 - n); k++) t2[code << (16 - n) | k] = v;
    }
    for (int k = 0; k < 128; k++) t1[2 << 7 | k] = 2 | END << 8;
    for (int k = 0; k < 8; k++) t1[1 << 3 | k] = 6 | ESC << 8;
    for (int c = 0; c < 2; c++) for (int s = 0; s < 9; s++) { const uint8_t *d = (c ? dcc : dcl)[s]; for (int k = 0; k < 1 << (9 - d[1]); k++) dct[c][d[0] << (9 - d[1]) | k] = (uint8_t)(d[1] | s << 4); }
    ready = 1;
}

// ---- the transform, as the decoders of EA's movies do it (AAN, scaling is part of the quantiser) ----
static void quant(int32_t *qt, int q) {
    static const uint16_t aan[64] = {
        4096,2953,3135,3483,4096,5213,7568,14846,2953,2129,2260,2511,2953,3759,5457,10703,3135,2260,2399,2666,3135,3990,5793,11363,3483,2511,2666,2962,3483,4433,6436,12625,
        4096,2953,3135,3483,4096,5213,7568,14846,5213,3759,3990,4433,5213,6635,9633,18895,7568,5457,5793,6436,7568,9633,13985,27432,14846,10703,11363,12625,14846,18895,27432,53809};
    int64_t s = (215 - 2 * q) * 5;
    qt[0] = (aan[0] * intra[0]) >> 11;
    for (int i = 1; i < 64; i++) qt[i] = (int32_t)((aan[i] * intra[i] * s + 32) >> 14);
}
#define ASQRT 181   // 1/sqrt(2) << 8
#define A4 669      // cos(pi/8) * sqrt(2) << 9
#define A2 277      // sin(pi/8) * sqrt(2) << 9
#define A5 196      // sin(pi/8) << 9
#define TRANSFORM(s, S, PUT) do { \
    int a1 = s[1 * S] + s[7 * S], a7 = s[1 * S] - s[7 * S], a5 = s[5 * S] + s[3 * S], a3 = s[5 * S] - s[3 * S]; \
    int a2 = s[2 * S] + s[6 * S], a6 = (ASQRT * (s[2 * S] - s[6 * S])) >> 8, a0 = s[0] + s[4 * S], a4 = s[0] - s[4 * S]; \
    int m = (ASQRT * (a1 - a5)) >> 8, n = ((A4 - A5) * a7 - A5 * a3) >> 9, o = ((A2 + A5) * a3 + A5 * a7) >> 9; \
    int b0 = n + a1 + a5, b1 = n + m, b2 = o + m, e0 = a0 + a2 + a6, e1 = a4 + a6, e2 = a4 - a6, e3 = a0 - a2 - a6; \
    PUT(0, e0 + b0); PUT(1, e1 + b1); PUT(2, e2 + b2); PUT(3, e3 + o); PUT(4, e3 - o); PUT(5, e2 - b2); PUT(6, e1 - b1); PUT(7, e0 - b0); } while (0)
#ifdef __arm__
static inline uint32_t clip4(int v) { uint32_t r; __asm__("usat %0, #8, %1, asr #4" : "=r"(r) : "r"(v)); return r; }
#else
static inline uint32_t clip4(int v) { v >>= 4; return v < 0 ? 0 : v > 255 ? 255 : (uint32_t)v; }
#endif
static void fill(uint8_t *d, int stride, uint32_t c) { c |= c << 8; c |= c << 16; for (int y = 0; y < 8; y++, d += stride) { ((uint32_t *)(void *)d)[0] = c; ((uint32_t *)(void *)d)[1] = c; } }
static void idct(int32_t *b, uint8_t *d, int stride, uint32_t cols, uint32_t below) {   // cols: columns with anything, below: with anything under row 0
    b[0] += 4;
    for (int c = 0; c < 8; c++) {
        int32_t *s = b + c;
        if (below >> c & 1) {
#define COL(i, v) s[(i) * 8] = (v)
            int32_t t[8]; for (int i = 0; i < 8; i++) t[i] = s[i * 8];
            TRANSFORM(t, 1, COL);
        } else if (s[0]) for (int i = 1; i < 8; i++) s[i * 8] = s[0];
    }
    if (cols <= 1) { for (int y = 0; y < 8; y++, d += stride) { uint32_t c = clip4(b[y * 8]); c |= c << 8; c |= c << 16; ((uint32_t *)(void *)d)[0] = c; ((uint32_t *)(void *)d)[1] = c; } return; }
    for (int y = 0; y < 8; y++, b += 8, d += stride) {
        uint32_t w0 = 0, w1 = 0;
#define ROW(i, v) do { if ((i) < 4) w0 |= clip4(v) << (((i) & 3) * 8); else w1 |= clip4(v) << (((i) & 3) * 8); } while (0)
        TRANSFORM(b, 1, ROW);
        ((uint32_t *)(void *)d)[0] = w0; ((uint32_t *)(void *)d)[1] = w1;
    }
}

int tgq_size(const void *data, int *w, int *h) { const uint16_t *p = data; *w = p[0]; *h = p[1]; return *w && *h && !(*w & 15) && !(*h & 15) && *w <= 640 && *h <= 352; }

// The stream is made of 32-bit little-endian words, read from the top bit down: just the order of a register.
#define PEEK (words[pos >> 5] << (pos & 31) | words[(pos >> 5) + 1] >> 1 >> (~pos & 31))
int tgq_picture(TgqState *S, const void *data, int len, uint8_t *yp, uint8_t *cb, uint8_t *cr, int stride) {
    int w, h; if (!ready) tgq_tables();
    if (len < 12 || !tgq_size(data, &w, &h)) return 0;
    int q = ((const uint8_t *)data)[4] + 1; int32_t *qt = S->qt, *blk = S->blk; if (q != S->q) { quant(qt, q - 1); S->q = q; }
    const uint32_t *words = (const uint32_t *)(const void *)((const uint8_t *)data + 8); uint32_t pos = 0, end = (uint32_t)(len - 8) * 8;      // to the last bit (the caller leaves 8 bytes of zeros behind): 32 less left the colour of the last block to the picture before
    int dc[3] = {0, 0, 0};
    for (int my = 0; my < h; my += 16) for (int mx = 0; mx < w; mx += 16) for (int n = 0; n < 6; n++) {
        if (pos >= end) return 1;                // cut short: the rest keeps the picture before
        int c = n < 4 ? 0 : n - 3; uint32_t v = PEEK, e = dct[c > 0][v >> 23], sz = e >> 4; pos += e & 15;
        if (sz) { uint32_t x = PEEK >> (32 - sz); pos += sz; dc[c] += x >> (sz - 1) ? (int)x : (int)x - (1 << sz) + 1; }
        uint8_t *d = n < 4 ? yp + (my + (n >> 1) * 8) * stride + mx + (n & 1) * 8 : (n == 4 ? cb : cr) + my / 2 * (stride / 2) + mx / 2;
        int st = n < 4 ? stride : stride / 2, i = 0; uint32_t cols = 1, below = 0; int32_t d0 = dc[c] * qt[0];
        for (;;) {
            v = PEEK; e = v >> 26 ? t1[v >> 23] : t2[v >> 16];
            uint32_t bits = e & 255, run = e >> 8 & 255; int lv;
            if (run == END) { pos += 2; break; }
            if (run == ESC) {
                run = v << 6 >> 26; v = v << 12; pos += 20; lv = (int8_t)(v >> 24);
                if (lv == -128) { lv = (int)(v << 8 >> 24) - 256; pos += 8; } else if (!lv) { lv = (int)(v << 8 >> 24); pos += 8; }
                i += (int)run + 1; if (i > 63) break;
                int j = zigzag[i];
                lv = lv < 0 ? -((((-lv * qt[j]) >> 4) - 1) | 1) : (((lv * qt[j]) >> 4) - 1) | 1;
                blk[j] = lv; cols |= 1u << (j & 7); if (j > 7) below |= 1u << (j & 7);
                continue;
            }
            if (!bits) break;                    // no such code
            i += (int)run + 1; if (i > 63) break;
            int j = zigzag[i]; lv = ((((int)(e >> 16) * qt[j]) >> 4) - 1) | 1;
            if (v << bits >> 31) lv = -lv;
            pos += bits + 1;
            blk[j] = lv; cols |= 1u << (j & 7); if (j > 7) below |= 1u << (j & 7);
        }
        if (cols == 1 && !below) fill(d, st, clip4(d0 + 4));
        else { blk[0] = d0; idct(blk, d, st, cols, below); memset(blk, 0, 64 * sizeof *blk); }
    }
    return 1;
}

int tgq_sound(const uint8_t *p, int len, int16_t *out, int max) {
    static const int k1[16] = {0, 240, 460, 392}, k2[16] = {0, 0, -208, -220};
    if (len < 12) return 0;
    int n = (int)(p[0] | p[1] << 8 | (uint32_t)p[2] << 16), got = 0; int l = (int16_t)(p[4] | p[5] << 8), l1 = (int16_t)(p[6] | p[7] << 8), r = (int16_t)(p[8] | p[9] << 8), r1 = (int16_t)(p[10] | p[11] << 8);
    if (n > max) n = max;
    const uint8_t *e = p + len;
    for (p += 12; got + 28 <= n && p + 30 <= e; got += 28) {
        int lc = p[0] >> 4, rc = p[0] & 15, ls = 20 - (p[1] >> 4), rs = 20 - (p[1] & 15); p += 2;
        for (int i = 0; i < 28; i++, p++) {
            int a = ((int)((uint32_t)*p >> 4 << 28) >> 28) * (1 << ls), b = ((int)((uint32_t)*p << 28) >> 28) * (1 << rs);
            a = (a + l * k1[lc] + l1 * k2[lc] + 128) >> 8; b = (b + r * k1[rc] + r1 * k2[rc] + 128) >> 8;
            a = a < -32768 ? -32768 : a > 32767 ? 32767 : a; b = b < -32768 ? -32768 : b > 32767 ? 32767 : b;
            l1 = l; l = a; r1 = r; r = b; *out++ = (int16_t)a; *out++ = (int16_t)b;
        }
    }
    return got;
}
