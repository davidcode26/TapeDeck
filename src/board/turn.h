#pragma once
/*
 * An upright picture (h wide, w high) for a panel that lies: turned as LV_DISPLAY_ROTATION_90 is, into its framebuffer (w wide, h high).
 * In squares, as PSRAM is slow when it is read by columns. w and h: multiples of 32
 */
#include <stdint.h>

static inline void turn_upright(const uint16_t *restrict from, uint16_t *restrict to, int w, int h)
{
    enum { N = 32 };
    for (int y0 = 0; y0 < h; y0 += N) for (int x0 = 0; x0 < w; x0 += N)
        for (int y = y0; y < y0 + N; y++) for (int x = x0; x < x0 + N; x++) to[y * w + x] = from[x * h + h - 1 - y];
}
