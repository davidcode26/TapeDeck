#pragma once
/*
 * How many songs the phone listens to at once, and on which of its cores (hearing.c). Measured on a Pixel 11 (2 small, 4 middle, 1 big core) with its energy
 * meter, 2026-12-31, above what the phone takes idle, for a minute of music: two songs on the small cores 2.4 J, on the middle ones 3.1 and 5 % faster, one song on
 * the big one 4.6 and no faster. That is with the matrix unit, which the cores share and which does the work. Without it the small ones are much too slow.
 * Of a third song comes hardly anything there. Other phones differ, so each finds out for itself.
 */
#include <math.h>
#include <stdbool.h>
#include <stdint.h>

/* size: how fast each core is, as Android has it (cpu_capacity), 0: not known. The cores to use, as bits. unit: the smallest ones of which there are two
 * and that are at least half as fast as the biggest; much smaller ones would be too slow even for the rest. Without a unit: all but the biggest, if the next
 * smaller ones are at least half as fast */
static inline uint64_t cores_to_use(const int *size, int n, bool unit)
{
    int most = 0, next = 0, least = 0;
    uint64_t use = 0;
    if (n > 64) n = 64;
    for (int i = 0; i < n; i++) if (size[i] > most) most = size[i];
    for (int i = 0; i < n; i++) if (size[i] < most && size[i] > next) next = size[i];
    for (int i = 0; i < n; i++) {
        int same = 0;
        for (int k = 0; k < n; k++) same += size[k] == size[i];
        if (size[i] * 2 >= most && same >= 2 && (!least || size[i] < least)) least = size[i];
    }
    for (int i = 0; i < n; i++) if (!most || (unit && least ? size[i] == least : next * 2 < most || size[i] < most)) use |= 1ull << i;
    return use;
}

#define HEAT_ONE  .85f       /* of the way to where the phone slows down much (getThermalHeadroom), .033 is about 1 degree: from here on one song */
#define HEAT_MORE .80f       /* below it for COOL_MS: more again */
#define COOL_MS   (5 * 60000)
#define TRY_AFTER 30000      /* a third song: until all of them are at it */
#define TRY_MS    (3 * 60000)
#define TRY_GAP   5000       /* so long without a stretch: they weren't busy all the time, that doesn't count */
#define TRY_GAIN  1.25f      /* so much faster, or it isn't worth its heat */

typedef struct {
    bool unit;               /* there is a matrix unit: a third song would only wait for it */
    bool warm, tried;
    int most;                /* without regard to heat; 0: the beginning */
    int64_t cool;            /* since when it has been cool, while warm */
    int64_t from, last;      /* of the time that is being measured; 0: none */
    uint32_t n0, n;
    float two;               /* stretches per s with two songs */
} at_once_t;

/* now: ms. cores: how many of those to use there are now; in the background Android may leave only the two small ones. heat: NAN if the phone doesn't say, then light is what
 * counts (it is warm enough to slow down a little). heard: how many stretches there have been. 1 to 3 */
static inline int at_once(at_once_t *a, int64_t now, int cores, float heat, bool light, uint32_t heard)
{
    const bool known = !isnan(heat);
    if (!a->most) a->most = 2;
    if (known ? heat >= HEAT_ONE : light) { a->warm = true; a->cool = 0; }
    else if (a->warm && (!known || heat < HEAT_MORE)) {
        if (!a->cool) a->cool = now;
        if (now - a->cool >= COOL_MS) a->warm = false;
    } else a->cool = 0;
    if (a->warm || cores < (a->unit ? 2 : 3)) { a->from = 0; return 1; }
    if (a->unit || cores < 4) return 2;
    if (a->tried) return a->most;
    /* two for a while, then three: is that faster? */
    const bool gap = now - a->last > TRY_GAP;
    if (heard != a->n) { a->n = heard; a->last = now; }
    if (!a->from || gap) { a->from = now + TRY_AFTER; a->last = now; a->n0 = a->n = heard; }
    else if (now < a->from) a->n0 = heard;
    else if (now - a->from >= TRY_MS) {
        const float fast = (float)(heard - a->n0) * 1000 / (float)(now - a->from);
        a->from = 0;
        if (a->most == 2) { a->two = fast; a->most = 3; }
        else { a->tried = true; if (fast < a->two * TRY_GAIN) a->most = 2; }
    }
    return a->most;
}
