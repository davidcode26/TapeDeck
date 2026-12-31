#pragma once
/*
 * Hearing what is being recorded, on the board's speaker or a USB one. A phone's AAC or SBC comes here as it arrives,
 * and this task decodes it, for the speaker and the meters: the recorder may take its time with the card between
 * two songs, and decodes SBC for itself to make Opus of it. The microphones feed what they feed the meters. The recording itself
 * never waits for it. A Bluetooth speaker can't do this: the radio is busy receiving.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "audiofiles/wav_file.h"

typedef enum { MON_OFF, MON_BOARD, MON_USB } monitor_t;

/* From the event loop. mic: heard as soon as can be, about 80 ms; otherwise with enough in hand for a slow card. */
void      monitor_set(monitor_t out, bool mic);
monitor_t monitor_on(void);

/* Any time; costs nothing while it is off. */
void monitor_feed(const int16_t *pcm, size_t frames, uint8_t ch, uint32_t rate);
/* One packet of a phone's, AAC or SBC. false: not wanted here, so whoever wants the meters to move decodes it. */
bool monitor_feed_phone(bool sbc, const uint8_t *data, size_t len, uint8_t ch, uint32_t rate);
void monitor_feed_raw(const void *samples, size_t frames, const wav_fmt_t *fmt);
