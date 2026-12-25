#pragma once
/*
 * Hearing what is being recorded, on the board's speaker or a USB one. The recorder (a phone) and the
 * microphones feed it what they feed the meters; a task of its own plays that. The recording itself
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
void monitor_feed_raw(const void *samples, size_t frames, const wav_fmt_t *fmt);
