#pragma once
/*
 * From samples as a WAV file or a USB microphone has them (16/24/32-bit or float, many channels,
 * up to 192 kHz) to what the rest of the deck works with: 16 bit, some or all of the channels,
 * at most 48 kHz. Rates above that are halved with a steep filter, once or twice.
 * Portable C, streaming.
 */
#include "audiofiles/wav_file.h"

typedef struct pconv pconv_t;

pconv_t *pconv_new(const wav_fmt_t *in, uint8_t first_ch, uint8_t nch);    /* that many, side by side; NULL: no memory */
uint32_t pconv_rate(const pconv_t *p);                                     /* rate that comes out */
uint32_t pconv_div(const wav_fmt_t *in);                                   /* 1, 2 or 4 */
size_t   pconv_run(pconv_t *p, const void *in, size_t frames, int16_t *out);   /* room for frames / div + 1; returns frames */
void     pconv_reset(pconv_t *p);
void     pconv_free(pconv_t *p);

/* One sample as -1..1 */
float    pcm_f(const uint8_t *s, uint8_t bits, bool is_float);
