#pragma once
/*
 * The things a workbench job can do with a file. All read `in`, write `out` and touch nothing else.
 *
 *   render_convert   WAV or FLAC ─▶ FLAC, bit for bit, or Opus. Every channel is kept: one or two make an ordinary file, more make
 *                    one with a mono stream for each (Ogg Opus mapping family 255).
 *   render_effects   any song ─▶ equalizer, compressor and reverb ─▶ Opus, 16-bit WAV or FLAC, at most stereo.
 *   render_print     any song ─▶ its print (audioprints/print.h), of the first `cap` steps. Writes nothing.
 *   render_sound     any song ─▶ its parts (songparts/songparts.h), ready for songparts_describe. Of the first 30 minutes. Writes nothing.
 *   render_vocals    any song ─▶ play/vocals ─▶ Opus with two stereo streams, the music and the voice, which add up to the song; with these
 *                    lyrics in it. Only in the apps: elsewhere it is RN_ERR_CODEC. RN_ERR_KIND: it is such a file already.
 *   render_speech    any song ─▶ the noise reduction of soundkit/denoise ─▶ the same three, 16 kHz mono, exactly as long.
 */
#include "songparts/songparts.h"
#include "soundkit/effects.h"
#include <stdbool.h>
#include <stdint.h>

typedef enum { RN_OK, RN_STOPPED, RN_ERR_READ, RN_ERR_WRITE, RN_ERR_CODEC, RN_ERR_MEM, RN_ERR_KIND } rn_result_t;    /* KIND: FLAC can't hold that */
typedef enum { RN_TO_OPUS, RN_TO_WAV, RN_TO_FLAC } rn_to_t;

/* Called for every 20 ms or so of sound; may wait. False: give up (RN_STOPPED). */
typedef bool (*rn_tick_t)(void *ctx, uint32_t permille);

/* kbps: for stereo; a file of more channels gets half of it for each. */
rn_result_t render_convert(const char *in, const char *out, rn_to_t to, unsigned kbps, rn_tick_t tick, void *ctx);
rn_result_t render_effects(const char *in, const char *out, rn_to_t to, unsigned kbps, const fx_params_t *fx, rn_tick_t tick, void *ctx);
rn_result_t render_print(const char *in, uint8_t *steps, int cap, int *n, rn_tick_t tick, void *ctx);      /* RN_ERR_KIND: no sound that has one */
#ifdef TD_SLICES
/* The third kind of print, both widths (work/slicer.h): cap blocks of each at most, n: how many there are */
rn_result_t render_slices(const char *in, uint8_t *narrow, uint8_t *wide, int cap, int *n, rn_tick_t tick, void *ctx);
/* Any task, and several at once. What they took so far, in us, added up over all of them: in all, of that to bring the sound to 8 kHz, and to make the prints */
void render_slices_took(uint64_t us[3]);
#endif
rn_result_t render_sound(const char *in, songparts_t **out, rn_tick_t tick, void *ctx);      /* RN_OK: to be destroyed. RN_ERR_KIND as above */
rn_result_t render_vocals(const char *in, const char *out, const char *words, rn_tick_t tick, void *ctx);
rn_result_t render_speech(const char *in, const char *out, rn_to_t to, unsigned kbps, rn_tick_t tick, void *ctx);
