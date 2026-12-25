#pragma once
/*
 * A brook, made as it plays: nothing is recorded, nothing loops. Portable C, no allocation, fixed cost.
 *
 * Water by itself is nearly silent: what is heard are the bubbles it traps. Each is a small hollow, hit by a burst of noise, that rings for an instant and
 * sweeps upward, the smaller the higher. No oscillators: notes that hold still are a machine. They come in splashes, where water falls over a stone. Seven
 * places along the bed, gaps between stones, have their own sizes of bubbles, loudness and side. More water passes them one after the other, coming down the
 * bed: then a place runs fuller and splashes more. A few bubbles ring on, and those keep to the pitch of their place, which wanders a little: that is the
 * brook's voice. Now and then a pocket of air breaks up into a cluster of bubbles: a gurgle. Behind them is a very soft noise that holds steady. A small fall
 * is one more place, dense and even.
 */
#include "soundkit/synth.h"

#define BROOK_BLOCK SYN_BLOCK
#define BROOK_PLACES 7
#define BROOK_POPS 96

typedef enum { BROOK_FLOW, BROOK_BUBBLES, BROOK_DEEP, BROOK_GURGLE, BROOK_FALL, BROOK_CHANGES, BROOK_HIGHS, BROOK_CONTROLS } brook_control_t;
/* flow 0..1: a trickle to rushing · bubbles 0..2: how much the single ones stand out · deep 0..1: a rill over gravel to pools between boulders · gurgle 0..1 ·
 * fall 0..1: a small waterfall in it · changes 0..1: how much it swells and ebbs · highs 0..1 */

typedef struct {
    syn_wash_t w; float g[SYN_BANDS], own[SYN_BANDS], slow[SYN_BANDS];
    float hz, voice, by, was, again, loud, pan, fast;                                   /* its bubbles, and how quickly it stirs */
    float hit, goal, fall, tilt;                                        /* the splash going on: how strong, how quickly it goes, dull to bright */
    int left; float next, ghz, gamp;                       /* a gurgle on its way out */
} brook_place_t;

typedef struct {
    float rate, dt; uint32_t rng, seed;
    double t;                                                    /* s since it began: the water goes by it, so winding finds it as it was */
    float want[BROOK_CONTROLS], now[BROOK_CONTROLS], k[SYN_BANDS - 1], norm[SYN_BANDS];
    brook_place_t p[BROOK_PLACES + 1];                           /* the last one: the fall */
    syn_pop_t h[BROOK_POPS]; syn_last_t last;
    uint32_t bubbles, stolen, gurgles;
} brook_t;

void brook_init(brook_t *b, float rate, uint32_t seed, double t);
void brook_set(brook_t *b, brook_control_t c, float v, bool at_once);    /* glides there */
void brook_render(brook_t *b, float *l, float *r, int n);        /* n a multiple of BROOK_BLOCK */
