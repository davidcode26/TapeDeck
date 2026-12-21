#pragma once
/*
 * Level meters. Audio paths feed decoded PCM (or, where the audio is never decoded, raw
 * AAC access units that vu decodes on the side) together with how long until that audio
 * is actually heard; the UI reads levels on its own clock, so the needles move with what
 * comes out of the speaker rather than with what was just read off the card.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void vu_feed(const int16_t *pcm, size_t frames, uint8_t ch, uint32_t rate, uint32_t heard_in_ms);
void vu_feed_aac(const uint8_t *au, size_t len, uint32_t rate, uint8_t ch, uint32_t heard_in_ms);
void vu_reset(void);                                 /* pause / stop / seek: drop what's queued */
/* peak level per channel since the last call, in dBFS×10 (−600 = silence); false if nothing new */
bool vu_take(int16_t *l_db10, int16_t *r_db10);
