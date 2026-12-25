#pragma once
/*
 * Surf, made as it plays: nothing is recorded, nothing loops. Portable C, no allocation, fixed cost.
 *
 * The shore is SURF_ZONES places side by side. Each has one noise source split into bands, and what the water does there
 * (crash, three sizes of foam, wash, backwash, churn) only moves the bands' levels. So three waves on top of each other cost the
 * same as none. Single bubbles and the boom are short decaying tones from a fixed pool; when it is full the quietest goes.
 */
#include <stdbool.h>
#include <stdint.h>

#define SURF_ZONES 12
#define SURF_BANDS 6
#define SURF_WAVES 6
#define SURF_PINGS 28
#define SURF_BLOCK 64        /* samples between two looks at the water */
#define SURF_DELAY 32
#define SURF_FRONTS 3
#define SURF_EQ 8
#define SURF_ECHO 128        /* a power of 2 */

typedef enum { SURF_SIZE, SURF_PERIOD, SURF_PEEL, SURF_STRAIGHT, SURF_BOOM, SURF_FOAM, SURF_WIND, SURF_FAR, SURF_OPEN, SURF_SPLASH, SURF_CONTROLS } surf_control_t;
/* size 0..1 · seconds between waves · seconds to cross the beach · 0..1 how many break all at once · boom, foam 0..2 · wind 0..1 · far 0..1 ·
 * open 0..1: the highs, from behind a fur windscreen, as recorded, to bare ears · splash 0..4: drops and bubbles one by one */

typedef struct { float x, y, c, s, w, glide, r, l, rr; int wait; } surf_ping_t;
typedef struct { bool on; float size, far, bore, land, broke; int front; float at[SURF_ZONES], in[SURF_ZONES]; uint32_t hit; float thud, deep, siz; } surf_wave_t;   /* at: seconds until it breaks there. It breaks further out, tumbles in, and falls once more near the shore */
typedef struct {
    float crash, shore, foam[3], wash, water, back, churn, swell;     /* powers */
    float turb, turb2, lump, surge, own[SURF_BANDS];     /* own: what each part of the spectrum does by itself */
    float sizzle, sizwant;       /* foam lying on the sand, going out pop by pop */
    int burst; float bhz, bamp, bpan;
    float g[SURF_BANDS], lp[SURF_BANDS - 1], fizz, fizz_lp;
    uint32_t rng, fizz_rate; float panl, panr, widl, widr; int dl, dr;
} surf_zone_t;

/* The white water of one wave on its way in. Its sound comes twice, straight and off the ground, and the two get closer together
 * as it does: ridges in the spectrum that climb from under 1 kHz to over 2, until it stops all at once. Measured in a recording. */
typedef struct {
    float hiss, hgain, hage, ha[3], hk, hl[2], hr[2]; uint32_t hrng;       /* its foam on the sand */
    float p, e, thud, gone, own[SURF_BANDS], own2[SURF_BANDS], g[SURF_BANDS], lp[SURF_BANDS - 1], d, dto, soft, soft2, echo[SURF_ECHO], x, pl, pr;
    uint32_t rng, rng2, at; bool on; float lq[3];
} surf_front_t;

typedef struct {
    float rate, dt;
    uint32_t rng;
    float want[SURF_CONTROLS], now[SURF_CONTROLS];
    float k[SURF_BANDS - 1], norm[SURF_BANDS];
    surf_zone_t z[SURF_ZONES];
    surf_wave_t w[SURF_WAVES];
    surf_front_t f[SURF_FRONTS];
    surf_ping_t p[SURF_PINGS];
    float next, zr, zi, hush, gust, bubbles;       /* zr, zi: the swell's envelope, from which sets come by themselves */
    float outl[SURF_BLOCK + SURF_DELAY], outr[SURF_BLOCK + SURF_DELAY];
    float dropl[SURF_BLOCK + 1], dropr[SURF_BLOCK + 1], lowl[SURF_BLOCK], lowr[SURF_BLOCK], xo[2][5], xs[8][2];     /* the lows, which come from all around: a bus of their own, and the crossover */
    float hpl, hpr, hxl, hxr, lim, al[2], ar[2];
    float gl[SURF_ECHO], gr[SURF_ECHO], sl, sr, sl2, sr2; uint32_t gat;      /* all of the surf, off the ground */
    float eq[SURF_EQ][5], ql[SURF_EQ][2], qr[SURF_EQ][2];
    float sh[5], shl[2], shr[2], open; float rows[3][SURF_ZONES];    /* rows: how white it is far out, near and on the sand, to look at */
    int have;
    bool clock; uint32_t held; float hold[SURF_CONTROLS]; double hour0; float zone; uint64_t ticks;
    uint32_t waves, stolen; float peak_pings;
} surf_t;

void  surf_init(surf_t *s, float rate, uint32_t seed);
void  surf_set(surf_t *s, surf_control_t c, float v);        /* glides there */
void  surf_hold(surf_t *s, surf_control_t c, float v);       /* the same, and surf_clock leaves it alone */
void  surf_wave(surf_t *s, float size, float straight);      /* one now, on top of the others */
void  surf_clock(surf_t *s, bool on, double hour);           /* the sea steers itself: tide, swell and the day's wind. hour: UTC, since 2026-12-20 */
void  surf_zone_time(surf_t *s, float hours);                /* the beach's clock against UTC, for the wind */
void  surf_skip(surf_t *s, float seconds);                   /* goes on without sound, so that it can begin in the middle */
float surf_tide(double hour);                                /* metres from the mean, Point Reyes, NOAA's constants */
void  surf_render(surf_t *s, float *l, float *r, int n);     /* n a multiple of SURF_BLOCK */
