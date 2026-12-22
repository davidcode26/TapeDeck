#pragma once
/* The time zone, from a clock that was set by hand and is a few minutes wrong. For clock.c and its test. */
#include <stdbool.h>
#include <stdint.h>

/* minutes east of Greenwich. Zones come in quarter hours; false: more than 7 minutes from any */
static inline bool clock_zone(int64_t local, int64_t utc, int *min)
{
    const int64_t d = local - utc;
    const int64_t q = (d + (d < 0 ? -450 : 450)) / 900, off = d - q * 900;
    if (q < -12 * 4 || q > 14 * 4 || off > 420 || off < -420) return false;
    *min = (int)q * 15;
    return true;
}
