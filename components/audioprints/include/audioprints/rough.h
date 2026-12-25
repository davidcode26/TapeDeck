#pragma once
/*
 * A rough print of a song, 3 bytes for each 0.96 s, some 750 for a song: made from its print (print.h). A whole library's fits in the
 * memory, and shows which few songs are worth reading from the card and comparing with the whole prints. By itself it names none.
 *
 * How it works: the 36 tones of an octave are taken apart into 12 waves around it, and of each wave only two signs are kept. Two sounds are
 * as alike as they have signs in common. Portable C, any task.
 */
#include <stddef.h>
#include <stdint.h>

#include "audioprints/print.h"

#define ROUGH_STEP   3                                       /* bytes */
#define ROUGH_LEN(n) ((n) / 2 * ROUGH_STEP)                  /* bytes for a print of n steps */
#define ROUGH_LONG   30                                      /* steps that are compared: 28.8 s */
#define ROUGH_PHASES 4

typedef struct { uint32_t bits[ROUGH_PHASES][ROUGH_LONG]; int n[ROUGH_PHASES]; } rough_t;      /* what was heard, the newest first */

void  rough_make(const uint8_t *print, int n, uint8_t *out);
/* The last n values of a ring of `size`, up to but not including the one at `end` */
void  rough_heard(rough_t *r, const float (*v)[TONES], uint32_t size, uint32_t end, int n);
/* How well a song of n steps of its print fits at its best place, whenever it began: a song that fits by chance has 5 to 8 */
float rough_fit(const rough_t *r, const uint8_t *song, int n);

/* With only the first byte of each of a song's steps (the 4 widest waves), in a row: a third of the memory. What was heard isn't cut down to
 * signs for that. How much each of the 256 bytes says for each step heard is worked out before: a clear tone counts, one that is hardly
 * there doesn't. Tried with 21,700 songs in noisy rooms: the right one among the best 10 in 72 of 100 clips, with signs on both sides in 55 */
typedef struct {
    int8_t is[ROUGH_PHASES / 2][ROUGH_LONG][256];            /* the newest first */
    float  by[ROUGH_PHASES / 2][ROUGH_LONG + 1];             /* 1 / what so many steps come to by chance */
    int    n[ROUGH_PHASES / 2];
} rough_thin_t;
void  rough_thin_heard(rough_thin_t *r, const float (*v)[TONES], uint32_t size, uint32_t end, int n);
float rough_fit_thin(const rough_thin_t *r, const uint8_t *song, int n);
