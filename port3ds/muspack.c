// On the PC: the music, decoded by tools/mp2test (dN.raw, 1152 stereo samples a frame), into music.bin (mus.h): "MUA4", number of tracks, then {where the track's MPEG data is in PopDrones22.SDT, frames, where its blocks are}.
// args: PopDrones22.SDT folder-of-raw music.bin
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "mus.h"
static void pack(const int *s, int *hist, uint8_t *b, uint8_t *q) {
    double w[MUL], r[9], a[9] = {0}, er; int16_t t[16]; for (int i = 0; i < 8; i++) t[i] = (int16_t)hist[i];
    for (int j = 0; j < MUL; j++) w[j] = s[j] * pow(.5 - .5 * cos(2 * M_PI * (j + .5) / MUL), .3);
    for (int d = 0; d <= 8; d++) { r[d] = 0; for (int j = d; j < MUL; j++) r[d] += w[j] * w[j - d]; } r[0] = r[0] * 1.00001 + 1; er = r[0];
    for (int i = 1; i <= 8; i++) { double k = r[i], u[9]; for (int j = 1; j < i; j++) k -= a[j] * r[i - j]; k /= er; memcpy(u, a, sizeof u); a[i] = k; for (int j = 1; j < i; j++) a[j] = u[j] - k * u[i - j]; er *= 1 - k * k; }
    for (int i = 0; i < 8; i++) { int v = (int)lrint(a[i + 1] * 4096); t[8 + i] = (int16_t)mus_clip(v); } memcpy(b, t, 32); memset(q, 0, MUL / 2);
    int y[MUL + 8]; memcpy(y, hist, 32);
    for (int g = 0; g < MUL / 24; g++) {
        double be = 1e30; int by[24], bc[24], bs = 0;
        for (int z = 2; z < 60; z++) {
            double e = 0; int c[24], *o = y + 8 + g * 24; 
            for (int j = 0; j < 24 && e < be; j++) { int p = 2048; for (int i = 0; i < 8; i++) p += t[8 + i] * o[j - 1 - i]; p >>= 12; int k = (int)lrint((double)(s[g * 24 + j] - p) / mus_step[z]); k = k > 7 ? 7 : k < -8 ? -8 : k; o[j] = mus_clip(p + k * mus_step[z]); c[j] = k; e += (double)(o[j] - s[g * 24 + j]) * (o[j] - s[g * 24 + j]); }
            if (e < be) { be = e; bs = z; memcpy(bc, c, sizeof c); memcpy(by, o, sizeof by); }
        }
        b[32 + g] = (uint8_t)bs; memcpy(y + 8 + g * 24, by, sizeof by); for (int j = 0; j < 24; j++) q[(g * 24 + j) >> 1] |= (uint8_t)((bc[j] & 15) << (j & 1 ? 4 : 0));
    }
    memcpy(hist, y + MUL, 32);
}
int main(int argc, char **v) {
    FILE *s = fopen(v[1], "rb"); uint32_t n, off[16]; if (!s || fread(&n, 4, 1, s) != 1 || n > 16 || fread(off, 4, n, s) != n) return 1;
    FILE *f = fopen(v[3], "wb"); uint32_t t[48], at = 8 + 12 * n; fseek(f, (long)at, SEEK_SET);
    for (uint32_t k = 0; k < n; k++) {
        char nm[300]; snprintf(nm, sizeof nm, "%s/d%u.raw", v[2], k); FILE *r = fopen(nm, "rb"); if (!r) return 2; uint32_t h[2]; fseek(s, (long)off[k], SEEK_SET); if (fread(h, 4, 2, s) != 2) return 3;
        t[3 * k] = off[k] + h[0]; t[3 * k + 1] = 0; t[3 * k + 2] = at; uint32_t most = (uint32_t)(h[1] / (144 * 112000 / 22050.0) + .5);      // the decoder goes round and round
        int16_t x[2 * MUL], o[2 * MUL]; int m[MUL], d[MUL], hm[8] = {0}, hd[8] = {0}; double se = 0, ee = 0;
        while (t[3 * k + 1] < most && fread(x, 4, MUL, r) == MUL) {
            uint8_t b[MUZ] = {0}; for (int j = 0; j < MUL; j++) { m[j] = (x[2 * j] + x[2 * j + 1]) >> 1; d[j] = (x[2 * j] - x[2 * j + 1]) >> 1; }
            pack(m, hm, b, b + 160); pack(d, hd, b + 80, b + 736); mus_block(b, o);
            for (int j = 0; j < 2 * MUL; j++) { se += (double)x[j] * x[j]; ee += (double)(o[j] - x[j]) * (o[j] - x[j]); }
            fwrite(b, 1, MUZ, f); at += MUZ; t[3 * k + 1]++;
        }
        fclose(r); printf("track %u: data at %u, %u frames of %u, noise %.1f dB below\n", k, t[3 * k], t[3 * k + 1], most, 10 * log10(se / ee));
    }
    fseek(f, 0, SEEK_SET); fwrite("MUA4", 1, 4, f); fwrite(&n, 4, 1, f); fwrite(t, 12, n, f); fclose(f); printf("%u bytes\n", at); return 0;
}
