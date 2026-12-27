#pragma once
#include <stdint.h>
// One picture ("pIQT" chunk without its 8 bytes of name and size) to planes of brightness and colour (4:2:0).
// stride: of the brightness; the colour planes have half of it. 0: not a picture we know
typedef struct { int32_t blk[64], qt[64]; int q; } TgqState;   // one for each thread, zeroed at first
void tgq_tables(void);        // once, before threads use the rest
int tgq_picture(TgqState *S, const void *data, int len, uint8_t *y, uint8_t *cb, uint8_t *cr, int stride);
int tgq_size(const void *data, int *w, int *h);
// One chunk of sound ("SCDl" without its 8 bytes); returns the number of samples for each ear, at most max
int tgq_sound(const uint8_t *data, int len, int16_t *out, int max);
