#pragma once
/*
 * Resampler for interleaved int16 PCM (up to 32 channels), from any rate to any other, 8 to 192 kHz.
 * Polyphase FIR: a Kaiser-windowed sinc made for the pair of rates when it is first asked for, 56 taps a
 * phase, and longer by the ratio when going down. The ratio is exact, so nothing drifts: rates with a large
 * common divisor have a phase for every step, others go between the two nearest of some 640.
 * Flat to 0.46 of the lower rate, images and aliases down ~80 dB.
 * Portable C, streaming: call rs_process() with blocks of any size.
 */
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct rs rs_t;

rs_t  *rs_create(uint8_t channels);                                   /* 44.1 -> 48 kHz */
rs_t  *rs_create_rate(uint8_t channels, uint32_t in_rate, uint32_t out_rate);  /* NULL: the same, out of range, or no memory */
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
