#pragma once
/*
 * The two things a workbench job can do with a file. Both read `in`, write `out` and touch nothing else.
 *
 *   render_convert   WAV ─▶ Opus. Every channel is kept: one or two make an ordinary file, more make
 *                    one with a mono stream for each (Ogg Opus mapping family 255).
 *   render_effects   any song ─▶ compressor and reverb ─▶ Opus or 16-bit WAV, at most stereo.
 */
#include "dsp/effects.h"
#include <stdbool.h>
#include <stdint.h>

typedef enum { RN_OK, RN_STOPPED, RN_ERR_READ, RN_ERR_WRITE, RN_ERR_CODEC, RN_ERR_MEM } rn_result_t;

/* Called for every 20 ms or so of sound; may wait. False: give up (RN_STOPPED). */
typedef bool (*rn_tick_t)(void *ctx, uint32_t permille);

/* kbps: for stereo; a file of more channels gets half of it for each. */
rn_result_t render_convert(const char *in, const char *out, unsigned kbps, rn_tick_t tick, void *ctx);
rn_result_t render_effects(const char *in, const char *out, bool to_wav, unsigned kbps, const fx_params_t *fx, rn_tick_t tick, void *ctx);
