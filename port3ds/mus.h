// The music, packed so that playing it costs next to nothing: for every MPEG frame of PopDrones22.SDT a block of 1312 bytes that stands alone.
// 1152 stereo samples at 22050 Hz as middle and side; for each of the two 8 samples to start with, 8 factors (1/4096) that foretell the next
// sample from the last 8, and 48 step sizes, one for every 24 samples; then 2 x 576 bytes, 4 bits a sample: what the prediction missed.
#include <stdint.h>
#include <string.h>
#define MUL 1152
#define MUZ 1312
static const int16_t mus_step[60] = {1,1,1,2,2,2,3,3,4,5,6,7,8,10,11,13,16,19,23,27,32,38,45,54,64,76,91,108,128,152,181,215,256,304,362,431,512,609,724,861,1024,1218,1448,1722,2048,2435,2896,3444,4096,4871,5793,6889,8192,9742,11585,13777,16384,19484,23170,27554};
static inline int mus_clip(int v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }
static void mus_half(const uint8_t *b, const uint8_t *q, int *out) {        // out: MUL samples, 8 more in front of them
    int16_t t[16]; memcpy(t, b, 32); const uint8_t *st = b + 32; int *o = out + 8;
    for (int i = 0; i < 8; i++) out[i] = t[i];
    int a = t[8], c = t[9], d = t[10], e = t[11], f = t[12], g = t[13], h = t[14], k = t[15];
    for (int s = 0; s < MUL / 24; s++) {
        int z = mus_step[st[s] < 60 ? st[s] : 59];
        for (int n = 12; n--; q++) for (int hi = 0; hi < 2; hi++, o++) {
            int v = hi ? (int8_t)*q >> 4 : (int8_t)(uint8_t)(*q << 4) >> 4;
            *o = mus_clip(((o[-1] * a + o[-2] * c + o[-3] * d + o[-4] * e + o[-5] * f + o[-6] * g + o[-7] * h + o[-8] * k + 2048) >> 12) + v * z);
        }
    }
}
static void mus_block(const uint8_t *b, int16_t *o) {
    static int m[MUL + 8], s[MUL + 8]; mus_half(b, b + 160, m); mus_half(b + 80, b + 736, s);
    for (int i = 0; i < MUL; i++, o += 2) { int x = m[i + 8], y = s[i + 8]; o[0] = (int16_t)mus_clip(x + y); o[1] = (int16_t)mus_clip(x - y); }
}
