#include "soundkit/drift.h"
#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#define CAP 32768                           /* frames, a power of two */

struct drift {
    int16_t f[CAP][2];
    atomic_uint head, tail;                 /* frames ever written and read */
    double   frac;
    float    fill;                          /* how full it has been lately */
    uint32_t aim;
    bool     primed;
};

drift_t *drift_new(void) { return calloc(1, sizeof(drift_t)); }
void drift_free(drift_t *d) { free(d); }

void drift_reset(drift_t *d, uint32_t aim)
{
    atomic_store(&d->head, 0);
    atomic_store(&d->tail, 0);
    d->frac = 0;
    d->aim = aim;
    d->fill = (float)aim;
    d->primed = false;
}

void drift_push(drift_t *d, const int16_t *s, size_t n)
{
    const unsigned h = atomic_load(&d->head), room = CAP - (h - atomic_load(&d->tail));
    if (n > room) n = room;
    for (size_t i = 0; i < n; i++, s += 2) memcpy(d->f[(h + i) % CAP], s, 4);
    atomic_store(&d->head, h + (unsigned)n);
}

bool drift_take(drift_t *d, int16_t *o, size_t n)
{
    unsigned t = atomic_load(&d->tail), have = atomic_load(&d->head) - t;
    if (have > 3 * d->aim) { t += have - d->aim; have = d->aim; d->fill = (float)have; }      /* something held us up: catch up at once */
    if (!d->primed && have >= d->aim) { d->primed = true; d->fill = (float)have; }
    d->fill += 0.02f * ((float)have - d->fill);
    const double step = 1 + 0.005 * fmax(-1, fmin(1, ((double)d->fill - d->aim) / d->aim));
    double p = d->frac;
    if (!d->primed || (unsigned)(p + step * (double)n) + 4 > have) {
        d->primed = false;
        memset(o, 0, n * 4);
        atomic_store(&d->tail, t);
        return false;
    }
    for (size_t i = 0; i < n; i++, p += step) {
        const unsigned k = t + (unsigned)p;
        const float x = (float)(p - (unsigned)p);
        for (int c = 0; c < 2; c++) {           /* a cubic through the four around it */
            const float a = d->f[k % CAP][c], b = d->f[(k + 1) % CAP][c], e = d->f[(k + 2) % CAP][c], g = d->f[(k + 3) % CAP][c];
            const float v = b + 0.5f * x * (e - a + x * (2 * a - 5 * b + 4 * e - g + x * (3 * (b - e) + g - a)));
            *o++ = (int16_t)lrintf(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        }
    }
    d->frac = p - (unsigned)p;
    atomic_store(&d->tail, t + (unsigned)p);
    return true;
}
