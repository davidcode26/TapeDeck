#pragma once
/* What the soundscapes' synths share: chance, noise in bands, and filters. */
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define SYN_BANDS 6           /* <100, 100-300, 300-900, 900-2.5k, 2.5-6.5k, >6.5k Hz */

static inline uint32_t syn_rnd(uint32_t *s) { uint32_t x = *s; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return *s = x; }
static inline float syn_uni(uint32_t *s) { return (float)(syn_rnd(s) >> 8) * (1.f / 16777216.f); }
static inline float syn_gauss(uint32_t *s) { float a = 0; for (int i = 0; i < 6; i++) a += syn_uni(s); return (a - 3.f) * 1.4142f; }
static inline float syn_lim(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
/* far apart in the generator's cycle: seeds taken from its own output would be the same noise a sample later */
static inline uint32_t syn_scatter(uint32_t x) { x = (x ^ x >> 16) * 0x45d9f3bu; x = (x ^ x >> 15) * 0x2c1b3c6du; return (x ^ x >> 16) | 1; }
static inline float syn_bq(const float *c, float *u, float x) { const float y = c[0] * x + u[0]; u[0] = c[1] * x - c[3] * y + u[1]; u[1] = c[2] * x - c[4] * y; return y; }

/* one white noise in bands: a low-pass at each corner, a band is what lies between two. norm: makes each as strong as the noise was.
 * steep: each low-pass twice in a row, so that less of a band is heard far above it */
void syn_bands(float rate, bool steep, float k[SYN_BANDS - 1], float norm[SYN_BANDS]);
/* the highs from 6.5 kHz on, up to 9 dB more */
void syn_shelf(float rate, float open, float c[5]);

/* -1..1, smooth, the same at the same time */
static inline float syn_at(uint32_t s, double t)
{
    const double f = floor(t); const float u = (float)(t - f), v = u * u * (3.f - 2.f * u); const uint32_t i = (uint32_t)(int64_t)f;
    const float a = (float)(syn_scatter(s ^ i * 0x9e3779b9u) >> 8), b = (float)(syn_scatter(s ^ (i + 1u) * 0x9e3779b9u) >> 8);
    return (a + (b - a) * v) * (2.f / 16777216.f) - 1.f;
}

#define SYN_BLOCK 64          /* n below: always this many */

/* Something is hit: a burst of noise, and one hears what a small filter lets through of it, whose pitch may slide. Not a tone: many of those are a machine */
typedef struct { float cr, ci, gr, gi, x, y, l, r, env, fade, now; int wait; uint32_t rng; } syn_pop_t;
/* in the place of the weakest; false: all of them are stronger. ring: ms to -60 dB, the longer the more of a note. hit: ms the burst takes to fade. slide: how
 * much of its pitch it climbs in a second. wait: samples */
bool syn_pop(syn_pop_t *t, int count, float rate, uint32_t *rng, float hz, float ring, float hit, float amp, float pan, float slide, int wait);
void syn_pops(syn_pop_t *t, int count, float *l, float *r);

/* noise in steep bands, gliding from the gains was to g; odds of a grain in it for each sample, of 2^32 */
typedef struct { uint32_t rng, odds; float lp[2][SYN_BANDS - 1], pl, pr, even, grain; } syn_wash_t;
void syn_wash(syn_wash_t *w, const float k[SYN_BANDS - 1], const float was[SYN_BANDS], const float g[SYN_BANDS], float *l, float *r);

/* the shelf, and nothing below 25 Hz */
typedef struct { float open, c[5], u[2][2], hp[2]; } syn_last_t;
void syn_last(syn_last_t *e, float rate, float open, float *l, float *r);
