#pragma once
/*
 * Which tones are in a sound: 36 steps an octave, whatever the octave, 8 times a second. The start of recognizing a song
 * by its sound (docs/SYNC.md, 2a). No scale and no exact tuning is assumed. Portable C, made for the S31: about 40 KB while
 * it runs, no big tables in the flash, single precision only.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TONES       36
#define TONES_RATE  8000
#define TONES_HOP   960                     /* 120 ms at 8 kHz */
#define TONES_STEP  4                       /* a value stands for this many hops, 0.48 s; every 4th one says it all */

typedef struct tones tones_t;
/* v: how much of each tone there is, against the others; the squares add up to 1 at most. n counts from 0 */
typedef void (*tones_cb_t)(void *arg, uint32_t n, const float v[TONES]);

tones_t *tones_create(uint32_t rate, int channels, tones_cb_t cb, void *arg);   /* 8 to 192 kHz; NULL: no memory */
void     tones_feed(tones_t *t, const int16_t *pcm, size_t frames);
void     tones_destroy(tones_t *t);

/* Is there something in the last seconds that one could recognize? In music, talk or birdsong a few things move, each with many of the
 * tones. In a fan, hiss, hum or a quiet room each tone goes its own way, or nothing moves. Nothing is assumed about what moves or
 * how. v: a ring of `size` values; n of them, from the one at `from` on */
#define TONES_WORTH 40                      /* at least so many: 4.8 s */
bool     tones_worth(const float (*v)[TONES], uint32_t size, uint32_t from, int n);
