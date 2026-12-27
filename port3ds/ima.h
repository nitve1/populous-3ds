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
