#pragma once
/*
 * Frames from media_read to 16-bit PCM, whatever the format. Used by the player, and by the
 * workbench's jobs with a decoder of their own.
 */
#include "audiofiles/pcm_conv.h"
#include "audiofiles/media_read.h"

typedef struct {
    media_fmt_t fmt;                        /* MF_UNKNOWN: closed */
    void    *h;
    uint32_t rate;                          /* of what comes out; AAC+ says so with the first frame: twice in_rate */
    uint32_t in_rate, file_rate;
    uint32_t key;                           /* ALAC, Vorbis: of what the file told its decoder */
    uint8_t  ch;
    /* Opus with a decoder for each stream: h is the first */
    uint8_t  streams, coupled, map[CM_MAX];
    void    *more[CM_MAX];
    int16_t *mix;                           /* all channels together; kept like pcm */
    size_t   mix_cap;
    uint8_t *pkt;
    pconv_t *conv;                          /* ALAC: 24 bits to 16, 96 kHz to 48 */
    uint8_t  bits;                          /* ALAC: of each sample as its decoder gives them: 16, 24 or 32. It doesn't say so itself */
    int16_t *pcm;                           /* kept from one song to the next */
    size_t   cap;
} decoder_t;

typedef void (*decoder_out_t)(void *ctx, int16_t *pcm, size_t frames, uint8_t ch);

bool decoder_open(decoder_t *d, const media_info_t *mi);    /* the same shape as before: only a reset, for a gapless join */
void decoder_reset(decoder_t *d);                           /* after a seek */
void decoder_close(decoder_t *d);                           /* keeps its buffers for the next song */
void decoder_free(decoder_t *d);                            /* closes, and those too */
int  decoder_run(decoder_t *d, const uint8_t *data, size_t len, decoder_out_t out, void *ctx);   /* -1: a bad frame */
