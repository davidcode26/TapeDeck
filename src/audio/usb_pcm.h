#pragma once
/*
 * A USB microphone's samples (16, 24 or 32 bit, mono or stereo, 8 to 48 kHz) to the recorder's 48 kHz
 * 16-bit stereo, with the level set on the way while all the bits are still there.
 * AUTO looks one block (20 ms) ahead, so it never clips. Portable C.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define UP_LEVELS 12                /* by hand: 0..11 = -6 to +27 dB, 3 dB apart; 2 leaves the sound alone */

#define UP_UNITY  2

typedef struct up up_t;

up_t  *up_create(uint8_t channels, uint8_t bytes, uint32_t rate);   /* NULL: can't do that */
void   up_destroy(up_t *u);
void   up_set_level(up_t *u, bool automatic, int level);
size_t up_in_bytes(const up_t *u);                                  /* one block in: always this much */
/* One block; returns the 48 kHz stereo frames written, at most UP_MAX_OUT. */
#define UP_MAX_OUT 964
size_t up_process(up_t *u, const uint8_t *in, int16_t *out, bool *clipped);
float  up_gain_db(const up_t *u);
