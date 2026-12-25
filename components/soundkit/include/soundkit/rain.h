#pragma once
/*
 * Rain, made as it plays: nothing is recorded, nothing loops. Portable C, no allocation, fixed cost.
 *
 * Rain is drops. The near ones are made one by one: how big, how far, and on what they fall: leaves, the ground, puddles, a metal roof. All
 * those further off together are a wash, eight places side by side, each with its own noise in bands, grainy while it rains lightly and
 * dense when it pours. Gusts cross the places one after the other, and showers come and go over minutes. The roof is ten sheets of
 * metal with eight ways to ring each, which every drop on it sets going. Thunder is a crooked path of a few kilometres that sounds
 * everywhere at once: what is near arrives first, and what comes from far has lost its highs on the way.
 */
#include "soundkit/synth.h"

#define RAIN_BLOCK 64
#define RAIN_ZONES 8
#define RAIN_BANDS 6
#define RAIN_HITS 96
#define RAIN_LEAVES_N 24
#define RAIN_SHEETS 10
#define RAIN_MODES 8
#define RAIN_STRIKES 2
#define RAIN_BINS 1600       /* of 16 ms */

typedef enum { RAIN_RAIN, RAIN_CHANGES, RAIN_LEAVES, RAIN_GROUND, RAIN_ROOF, RAIN_PUDDLES, RAIN_DROPS, RAIN_WIND, RAIN_THUNDER, RAIN_DISTANCE, RAIN_HIGHS, RAIN_CONTROLS } rain_control_t;
/* rain 0..1: drizzle to cloudburst · changes 0..1: how much it comes and goes by itself · leaves, ground, roof 0..1: what it falls on · puddles 0..1: the ground
 * is wet enough for drops to ring in it · drops 0..2: the near ones · wind 0..1 · thunder 0..1: none to every 20 s or so · distance: km to the lightning ·
 * highs 0..1 */

typedef struct { syn_wash_t w; float g[RAIN_BANDS], own[RAIN_BANDS], slow[RAIN_BANDS]; } rain_zone_t;
typedef struct { float cr[RAIN_MODES], ci[RAIN_MODES], in[RAIN_MODES], x[RAIN_MODES], y[RAIN_MODES], soft, pl, pr, push[RAIN_BLOCK * 2]; uint32_t rng; } rain_sheet_t;
typedef struct {
    bool on; float t, near, end; float e[RAIN_BINS];             /* power that arrives in each bin */
    uint32_t rng[3]; float lp[3][2][RAIN_BANDS - 1], g[RAIN_BANDS], cut[2][2], k;
} rain_strike_t;

typedef struct {
    float rate, dt; uint32_t rng, seed;
    double t;                                                    /* s since it began: gusts and showers go by it, so winding finds them where they were */
    float want[RAIN_CONTROLS], now[RAIN_CONTROLS], k[RAIN_BANDS - 1], norm[RAIN_BANDS];
    float falls, next, close;                                    /* falls: how hard just now, 0..1; next: s to the lightning */
    rain_zone_t z[RAIN_ZONES]; syn_pop_t h[RAIN_HITS]; rain_sheet_t m[RAIN_SHEETS]; rain_strike_t s[RAIN_STRIKES];
    struct { float hz, ms, pan, loud; } leaf[RAIN_LEAVES_N];
    syn_last_t last;
    uint32_t hits, stolen, strikes;
} rain_t;

void rain_init(rain_t *r, float rate, uint32_t seed, double t);
void rain_set(rain_t *r, rain_control_t c, float v, bool at_once);       /* glides there */
void rain_strike(rain_t *r, float km);                           /* lightning now */
void rain_render(rain_t *r, float *l, float *rr, int n);         /* n a multiple of RAIN_BLOCK */
