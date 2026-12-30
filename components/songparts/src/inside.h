#pragma once
/* What the files of SongParts share. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define AUDIOPRINTS_OLD_PRINTS                /* still in use here, knowingly: audioprints/old.h */
#include "audioprints/print.h"
#include "songparts/songparts.h"

#define SP_T     0.48f                                       /* seconds of a print's step */
#define SP_HOP   0.12f                                       /* seconds between two values of tones.h */
#define SP_FEATS (2 * TONES)                                 /* what is known of a step: its tones, and how much each has changed */

/* memory that is let go of all at once: ask for all of it, then look at `no` */
typedef struct { void *at[24]; int n; bool no; } sp_mem_t;
static inline void *sp_get(sp_mem_t *m, size_t n)
{
    void *p = m->n < (int)(sizeof m->at / sizeof *m->at) ? calloc(1, n ? n : 1) : NULL;
    if (p) m->at[m->n++] = p; else m->no = true;
    return p;
}
static inline void sp_drop(sp_mem_t *m) { while (m->n) free(m->at[--m->n]); }

/* spectrum.c */
typedef struct sp_spectrum sp_spectrum_t;
sp_spectrum_t *sp_spectrum_create(uint32_t rate, int channels);
void  sp_spectrum_destroy(sp_spectrum_t *s);
bool  sp_spectrum_feed(sp_spectrum_t *s, const int16_t *pcm, size_t frames);
bool  sp_spectrum_end(sp_spectrum_t *s);
void  sp_spectrum_get(const sp_spectrum_t *s, float from, float secs, float *out);           /* SONGPARTS_FRAMES x SONGPARTS_BANDS */

/* cuts.c */
void  sp_feats(const uint8_t *steps, int stride, int n, uint8_t *out);                       /* n x SP_FEATS */
bool  sp_quick(const uint8_t *feats, int n, float *out);                                     /* n + 1: how suddenly it changes; 1 is usual */
/* fine: a print every SP_HOP, loud: its energy. secs: of the whole song. Returns the pieces, at most `room`; -1: no memory */
int   sp_cuts(const uint8_t *fine, const float *energy, int values, const uint8_t *feats, const float *quick, int steps, float secs,
              songparts_piece_t *out, int room);

/* letters.c */
typedef struct {
    const uint8_t *feats; const float *quick; int steps;
    const songparts_piece_t *piece; int pieces;
    const songparts_listen_t *listen; int listens;
    const float *vec, *mean; int dim;
} sp_song_t;
/* parts: allocated. of: of each listen, the part it was heard in, -1 if none; w: how much it counts there */
int   sp_letters(const sp_song_t *s, songparts_part_t **parts, int *of, float *w);
