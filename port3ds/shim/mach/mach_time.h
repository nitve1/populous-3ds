// 3DS stand-in for the Mach clock: nanoseconds from the system tick.
#pragma once
#include <stdint.h>
typedef struct { uint32_t numer, denom; } mach_timebase_info_data_t;
static inline int mach_timebase_info(mach_timebase_info_data_t *t) { t->numer = t->denom = 1; return 0; }
uint64_t mach_absolute_time(void);
