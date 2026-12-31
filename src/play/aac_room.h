#pragma once
/*
 * Room for loud bass in AAC+ v2 (HE-AAC with one channel and hints for the stereo, what radio stations send at 48 kbit/s or less). The chip maker's decoder (esp_audio_codec 2.7.0, which comes as
 * a library) splits the lower half of the sound into bands, and in that step loud bass runs over: whole waves come out bent, up to 0.8 of
 * full scale off, at any volume. So that step gets the sound at half its level, and the last step the upper bands at half of theirs:
 * what comes out is all of it, at half, and there is room. aac_room_fill makes it as loud as it was. Where the station itself goes
 * over full scale (one had 1.4 of it), it is turned down around that place and not cut off.
 *
 * AAC+ with two channels goes through simpler steps of the library, which have room: three stations with bass as loud had no fault.
 *
 * The library's own functions are wrapped by the linker (src/CMakeLists.txt). With another version of it: test/emulator says whether
 * this still holds.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void aac_room_begin(void);                  /* before a frame is decoded, by the task that does it */
bool aac_room_half(void);                   /* after it: it came out at half its level */
void aac_room_fill(int16_t *pcm, size_t frames, int ch, float *gain);      /* *gain: 1 at first, kept from one block to the next */
