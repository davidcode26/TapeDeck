#pragma once
/*
 * The level meter: one, for the loudest of however many channels there are, so a clip on any of them shows.
 * Audio paths feed decoded PCM (or, where the audio is never decoded, raw
 * AAC access units that vu decodes on the side) together with how long until that audio
 * is actually heard; the UI reads levels on its own clock, so the needles move with what
 * comes out of the speaker rather than with what was just read off the card.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void vu_feed(const int16_t *pcm, size_t frames, uint8_t ch, uint32_t rate, uint32_t heard_in_ms);
/* From any task, one at a time. out (may be NULL) gets what it came to, if it came to anything */
void vu_feed_aac(const uint8_t *au, size_t len, uint32_t rate, uint8_t ch, uint32_t heard_in_ms,
                 void (*out)(const int16_t *pcm, size_t frames, uint8_t ch, uint32_t rate));
void vu_reset(void);                                 /* pause / stop / seek: drop what's queued */
void vu_sooner(uint32_t ms);                /* what was fed is heard earlier than said */
/* peak level since the last call, in dBFS×10 (−600 = silence); false if nothing new */
bool vu_take(int16_t *db10);
