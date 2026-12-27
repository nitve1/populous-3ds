// On the PC: packs the player's own Soundd2.sdt (42 MB, 16 bits) into fx.bin for the 3DS. usage: fxpack Soundd2.sdt fx.bin
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "ima.h"
static int best(int p, int i, int x, int *e) { int bc = 0, bd = 1 << 30; for (int c = 0; c < 16; c++) { int pp = p, ii = i, d = abs(ima_one(&pp, &ii, c) - x); if (d < bd) { bd = d; bc = c; } } *e = bd; return bc; }
int main(int argc, char **v) {
    if (argc < 3) return 1; FILE *f = fopen(v[1], "rb"); if (!f) return 2; fseek(f, 0, SEEK_END); long z = ftell(f); rewind(f);
    uint8_t *b = malloc((size_t)z); if (fread(b, 1, (size_t)z, f) != (size_t)z) return 3; fclose(f);
    uint32_t n = *(uint32_t *)b, *off = (uint32_t *)(b + 4), at = 8 + 16 * n, st = 0; if (n > 5000) return 4;
    uint32_t *t = malloc(16 * n); f = fopen(v[2], "wb"); fseek(f, (long)at, SEEK_SET); double se = 0, ee = 0, worst = 1e9; uint32_t wi = 0;
    for (uint32_t s = 0; s < n; s++) {
        uint8_t *hd = b + off[s]; uint32_t base = off[s] + 40, len = (s + 1 < n ? off[s + 1] : (uint32_t)z) - base, h = *(uint32_t *)(hd + 4);
        if (*(uint32_t *)hd != 40 || hd[26] != 16) { printf("sound %u: not 16 bits\n", s); return 5; }
        int ch = hd[27] & 1 ? 2 : 1; if (h < len) len = h; uint32_t m = len / 2 / ch * ch; st += ch == 2; double s1 = 0, e1 = 0;
        const int16_t *q = (const int16_t *)(b + base); t[4 * s] = base; t[4 * s + 1] = m; t[4 * s + 2] = at; t[4 * s + 3] = ch;
        for (uint32_t k = 0; k < m; k += FXN) {
            int16_t x[FXN], back[FXN]; uint8_t o[FXB(2)]; memset(o, 0, sizeof o); int p[2], idx[2], e;
            for (uint32_t j = 0; j < FXN; j++) x[j] = k + j < m ? q[k + j] : 0;
            for (int c = 0; c < ch; c++) {      // every step to begin with is tried on the first samples
                double be = 1e30; for (int i0 = 0; i0 < 89; i0++) { int pp = x[c], i = i0; double sum = 0; for (int j = c; j < 40 * ch; j += ch) { int bc = best(pp, i, x[j], &e); ima_one(&pp, &i, bc); sum += (double)e * e; } if (sum < be) { be = sum; idx[c] = i0; } }
                p[c] = x[c]; o[4 * c] = (uint8_t)p[c]; o[4 * c + 1] = (uint8_t)(p[c] >> 8); o[4 * c + 2] = (uint8_t)idx[c];
            }
            for (int j = 0; j < FXN; j++) { int c = j % ch, bc = best(p[c], idx[c], x[j], &e); ima_one(&p[c], &idx[c], bc); o[4 * ch + (j >> 1)] |= (uint8_t)(j & 1 ? bc << 4 : bc); }
            ima_block(o, ch, 0, FXN, back);     // measured with what the game will play, against every sample of the original
            for (int j = 0; j < FXN && k + j < m; j++) { s1 += (double)x[j] * x[j]; e1 += (double)(back[j] - x[j]) * (back[j] - x[j]); }
            fwrite(o, 1, FXB(ch), f); at += FXB(ch);
        }
        se += s1; ee += e1; if (e1 > 0 && 10 * log10(s1 / e1) < worst) { worst = 10 * log10(s1 / e1); wi = s; }
    }
    fseek(f, 0, SEEK_SET); fwrite("FXA2", 1, 4, f); fwrite(&n, 4, 1, f); fwrite(t, 16, n, f); fclose(f);
    printf("%u sounds (%u stereo), %ld -> %u bytes, noise %.1f dB below the sound, worst %.1f (sound %u)\n", n, st, z, at, 10 * log10(se / ee), worst, wi); return 0;
}
