#pragma once
/*
 * The board's own speaker as a place to play to, "This device" in the speaker list. The player uses it
 * like a Bluetooth speaker: selected (connected), started (streaming), written to. The amplifier has
 * one speaker, so stereo is mixed down. The deck sounds are silent while it plays.
 *
 * Karaoke: a microphone can be mixed in on the way out. A task of its own does that in steps of 10 ms,
 * kept in time by the codec's own input, so the voice is heard after some 40 ms (65 from a USB microphone)
 * however far ahead the music is queued.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SPK_RATE 48000

bool spk_out_present(void);                 /* the board has a codec */
void spk_out_select(bool on);               /* false also stops it, and it is free when this returns */
bool spk_out_selected(void);
bool spk_out_start(void);
void spk_out_stop(void);
bool spk_out_running(void);
bool spk_out_write(const int16_t *stereo, size_t frames);   /* waits for room; 100 ms fit. false: not running */
void spk_out_volume(uint8_t v);             /* 0..127 as for Bluetooth */

typedef enum { SING_OFF, SING_BOARD, SING_USB } sing_t;
/* Any time; takes effect while playing. level 0..100, echo: a little reverb on the voice. */
void spk_out_sing(sing_t mic, uint8_t level, bool echo);
bool spk_out_singing(void);                 /* a microphone is being mixed in */
