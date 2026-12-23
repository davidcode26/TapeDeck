#pragma once
/*
 * Winding with sound, both ways: a piece of the song at twice its speed (so an octave up) and turned down, then on to a
 * piece further along. So at 4 times the speed no more than twice as much is decoded. Backwards each piece is turned round.
 * Portable C, host-tested; the player does the rest.
 */
#include "play/decoder.h"

#define WIND_PIECE_MS 240                   /* of the song */
#define WIND_SPEED    4                     /* all the time, as on a tape deck */
#define WIND_PITCH    2
#define WIND_QUIET    2                     /* bits: 12 dB */

typedef struct {
    int16_t *pcm;                           /* the piece, at the decoder's rate; at WIND_PITCH times that it is to be played */
    size_t   cap, frames;
    uint8_t  ch;
    /* while it is read */
    const media_info_t *mi;
    const decoder_t *d;
    int64_t  raw, from;                     /* where the decoder's next sound belongs, and the first one wanted */
    size_t   want;
    bool     back, failed;
} wind_t;

/* The piece that begins at from_ms. 1: it's there, 0: past the end of the song, -1: can't.
 * d: open for this song, and used for nothing else in between. buf: for the compressed frames. */
int  wind_piece(wind_t *w, media_reader_t *r, const media_info_t *mi, decoder_t *d, uint8_t *buf, size_t cap, uint32_t from_ms, bool back);
void wind_free(wind_t *w);
