#pragma once
/*
 * Noise reduction for speech: 48 kHz stereo microphones in, 16 kHz mono out.
 *
 * Every 10 ms the sound is split into 256 bands. In each one the steady background (fan, hiss,
 * traffic) is tracked even while somebody talks (Gerkmann & Hendriks 2012), and the band is turned
 * down by how little speech is likely in it (log-MMSE, Ephraim & Malah 1985), by 20 dB at most.
 * It can't tell a second voice, music or a barking dog from the speaker.
 * Portable C, about 10 ms of delay.
 */
#include <stddef.h>
#include <stdint.h>

#define DN_RATE  16000
#define DN_DELAY 176                        /* samples at 16 kHz: the first ones out are from before the start */

typedef struct dn dn_t;

dn_t  *dn_create(void);
/* frames: a multiple of 480 (10 ms). Writes and returns frames / 3 samples. */
size_t dn_process(dn_t *d, const int16_t *stereo48, size_t frames, int16_t *mono16);
void   dn_destroy(dn_t *d);
