#pragma once
/*
 * Resampler for interleaved int16 PCM (1 or 2 channels): 44.1 <-> 48 kHz, and the lower MP3
 * rates (8 to 32 kHz) up to either.
 * Polyphase windowed-sinc at the exact ratio, 56 taps per phase, Kaiser window.
 * Passband flat to 20 kHz, images/aliases down ~80 dB.
 * Portable C, streaming: call rs_process() with blocks of any size.
 */
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct rs rs_t;

rs_t  *rs_create(uint8_t channels);                                   /* 44.1 -> 48 kHz */
rs_t  *rs_create_rate(uint8_t channels, uint32_t in_rate, uint32_t out_rate);  /* NULL: ratio not supported */
uint8_t rs_channels(const rs_t *r);
/* Most output frames for in_frames input frames: any instance / 44.1 -> 48 kHz. */
size_t rs_max_out_of(const rs_t *r, size_t in_frames);
size_t rs_max_out(size_t in_frames);
size_t rs_process(rs_t *r, const int16_t *in, size_t in_frames, int16_t *out, size_t out_cap_frames);
void   rs_reset(rs_t *r);
void   rs_destroy(rs_t *r);

#ifdef __cplusplus
}
#endif
