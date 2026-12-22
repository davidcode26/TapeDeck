#pragma once
/*
 * Frames from media_read to 16-bit PCM, whatever the format. Used by the player, and by the
 * workbench's jobs with a decoder of their own.
 */
#include "play/media_read.h"

typedef struct {
    media_fmt_t fmt;                        /* MF_UNKNOWN: closed */
    void    *h;
    uint32_t rate;
    uint8_t  ch;
    int16_t *pcm;                           /* kept from one song to the next */
    size_t   cap;
} decoder_t;

typedef void (*decoder_out_t)(void *ctx, int16_t *pcm, size_t frames, uint8_t ch);

bool decoder_open(decoder_t *d, const media_info_t *mi);    /* the same shape as before: only a reset, for a gapless join */
void decoder_reset(decoder_t *d);                           /* after a seek */
void decoder_close(decoder_t *d);                           /* keeps pcm; free(d->pcm) to be rid of it */
int  decoder_run(decoder_t *d, const uint8_t *data, size_t len, decoder_out_t out, void *ctx);   /* -1: a bad frame */
