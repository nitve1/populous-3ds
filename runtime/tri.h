#pragma once
extern int g_cover_on; extern uint32_t g_cover[240][13];   // which screen pixels opaque triangles have covered
#include <stdint.h>
typedef struct { uint32_t lo, c, d, v; } Tri3Val;
int tri_shaded(const uint32_t vertices[3], int kind);   // 0: mode 5, 1: mode 6 (texel 0 transparent), 2: mode 2 (no shade)
void tri_span(uint8_t *p, int n, Tri3Val a, const Tri3Val *s, const uint8_t *tex, const uint8_t *shade, int trans);
void tri_span_c(uint8_t *p, int n, Tri3Val a, const Tri3Val *s, const uint8_t *tex, const uint8_t *shade, int trans);
