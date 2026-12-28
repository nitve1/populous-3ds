// The effects of the game, packed: 4 bits a sample (IMA ADPCM), in blocks of 960 samples that stand alone: 4 bytes to start with for
// each channel, then 480 bytes. Most sounds are mono, some stereo (sample k is of channel k % ch), as the header in Soundd2.sdt says.
// fx.bin: "FXA2", number of sounds, then for each {where its samples are in Soundd2.sdt, samples, where its blocks are here, channels}.
#include <stdint.h>
#define FXN 960
#define FXB(ch) (480 + 4 * (ch))
static const int16_t ima_step[89] = {7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,34,37,41,45,50,55,60,66,73,80,88,97,107,118,130,143,157,173,190,209,230,253,279,307,337,371,408,449,494,544,598,658,724,796,876,963,1060,1166,1282,1411,1552,1707,1878,2066,2272,2499,2749,3024,3327,3660,4026,4428,4871,5358,5894,6484,7132,7845,8630,9493,10442,11487,12635,13899,15289,16818,18500,20350,22385,24623,27086,29794,32767};
static const int8_t ima_next[8] = {-1,-1,-1,-1,2,4,6,8};
static inline int ima_one(int *p, int *i, int c) {
    int s = ima_step[*i], d = s >> 3; if (c & 4) d += s; if (c & 2) d += s >> 1; if (c & 1) d += s >> 2;
    int v = c & 8 ? *p - d : *p + d; if (v > 32767) v = 32767; if (v < -32768) v = -32768; *p = v;
    int k = *i + ima_next[c & 7]; *i = k < 0 ? 0 : k > 88 ? 88 : k; return v;
}
// samples from..from+n of a block
static inline void ima_block(const uint8_t *b, int ch, int from, int n, int16_t *o) {
    int p[2], i[2]; for (int c = 0; c < ch; c++, b += 4) { p[c] = (int16_t)(b[0] | b[1] << 8); i[c] = b[2]; }
    int end = from + n; for (int k = 0; k < end; k++) { int c = k & (ch - 1), v = ima_one(&p[c], &i[c], k & 1 ? b[k >> 1] >> 4 : b[k >> 1] & 15); if (k >= from) *o++ = (int16_t)v; }
}
// The same from tables, for the console: how far a step goes and which one is next, looked up instead of worked out sample by sample. And a block that
// is played in parts goes on where the last part ended (ImaAt), instead of from its first sample each time. 26 bits: the difference, then the row of the next step
typedef struct { uint32_t id; int k; int p[2], i[2]; } ImaAt;
static uint32_t ima_tab[89 * 8];
static void ima_ready(void) {
    for (int i = 0; i < 89; i++) for (int c = 0; c < 8; c++) { int s = ima_step[i], d = s >> 3, k = i + ima_next[c]; if (c & 4) d += s; if (c & 2) d += s >> 1; if (c & 1) d += s >> 2; ima_tab[i * 8 + c] = (uint32_t)d << 10 | (uint32_t)((k < 0 ? 0 : k > 88 ? 88 : k) * 8); }
}
#ifdef __arm__
#define IMA_SAT(v) __extension__({ int v_ = (v); __asm__("ssat %0, #16, %0" : "+r"(v_)); v_; })
#else
#define IMA_SAT(v) ((v) > 32767 ? 32767 : (v) < -32768 ? -32768 : (v))
#endif
#define IMA_STEP(p, i, c) do { uint32_t c_ = (c), e_ = ima_tab[(i) + (c_ & 7)]; int d_ = (int)(e_ >> 10); (i) = e_ & 1023; (p) = IMA_SAT(c_ & 8 ? (p) - d_ : (p) + d_); } while (0)
static void ima_fast(const uint8_t *b, int ch, int from, int n, int16_t *o, ImaAt *at, uint32_t id) {      // id: which block it is (0: unknown)
    if (!ima_tab[0]) ima_ready();
    int k = 0, end = from + n, p0, p1 = 0; uint32_t i0, i1 = 0; const uint8_t *h = b; b += 4 * ch;
    if (at && id && at->id == id && at->k <= from) { k = at->k; p0 = at->p[0]; p1 = at->p[1]; i0 = (uint32_t)at->i[0]; i1 = (uint32_t)at->i[1]; }
    else { p0 = (int16_t)(h[0] | h[1] << 8); i0 = h[2] * 8u; if (ch == 2) { p1 = (int16_t)(h[4] | h[5] << 8); i1 = h[6] * 8u; } }
    if (ch == 1) { p1 = p0; i1 = i0; }
#define IMA_ANY(k) do { uint32_t c = (k) & 1 ? b[(k) >> 1] >> 4 : b[(k) >> 1] & 15u; if (ch == 2 && ((k) & 1)) { IMA_STEP(p1, i1, c); v = p1; } else { IMA_STEP(p0, i0, c); v = p0; } } while (0)
    int v; for (; k < from; k++) IMA_ANY(k);
    if (k < end && (k & 1)) { IMA_ANY(k); *o++ = (int16_t)v; k++; }
    if (ch == 1) for (; k + 1 < end; k += 2, o += 2) { uint32_t w = b[k >> 1]; IMA_STEP(p0, i0, w); o[0] = (int16_t)p0; IMA_STEP(p0, i0, w >> 4); o[1] = (int16_t)p0; }
    else for (; k + 1 < end; k += 2, o += 2) { uint32_t w = b[k >> 1]; IMA_STEP(p0, i0, w); o[0] = (int16_t)p0; IMA_STEP(p1, i1, w >> 4); o[1] = (int16_t)p1; }
    if (k < end) { IMA_ANY(k); *o++ = (int16_t)v; k++; }
    if (at) { at->id = id; at->k = k; at->p[0] = p0; at->p[1] = p1; at->i[0] = (int)i0; at->i[1] = (int)i1; }
}
