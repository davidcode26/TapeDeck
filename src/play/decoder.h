#pragma once
/*
 * Frames from media_read to 16-bit PCM, whatever the format. Used by the player, and by the
 * workbench's jobs with a decoder of their own.
 */
#include <stdatomic.h>
#include "audiofiles/pcm_conv.h"
#include "audiofiles/media_read.h"

typedef struct {
    media_fmt_t fmt;                        /* MF_UNKNOWN: closed */
    void    *h;
    uint32_t rate;                          /* of what comes out; AAC+ says so with the first frame: twice in_rate */
    uint32_t in_rate, file_rate;
    uint32_t key;                           /* ALAC, Vorbis, WMA: of what the file told its decoder */
    uint8_t  ch;
    /* Opus with a decoder for each stream: h is the first */
    uint8_t  streams, coupled, map[CM_MAX];
    void    *more[CM_MAX];
    int16_t *mix;                           /* all channels together; kept like pcm */
    size_t   mix_cap;
    uint8_t *pkt;
    bool     rush;                          /* set before decoder_open: a song is gone through, not played. What comes may be late; decoder_rest gives the end */
    bool     stems;                         /* the second stream is the voice: it is mixed in, as loud as decoder_hush says */
    float    hush, hushed;                  /* how much of it stays away, and so far: 0, all of it is heard */
    pconv_t *conv;                          /* ALAC: 24 bits to 16, 96 kHz to 48 */
    uint8_t  bits;                          /* ALAC: of each sample as its decoder gives them: 16, 24 or 32. It doesn't say so itself */
    bool     low;                           /* asked for before it is opened: only the low notes, in one channel, where that is quicker (MP3 on the
                                             * chip: play/mp3_low.h). After opening: whether it is so; rate and ch are then what comes out */
    bool     open_mp3;                      /* MP3: h is the open decoder (play/minimp3.h), not the chip maker's: on the chip, always */
    float    room;                          /* AAC: see play/aac_room.h */
    int16_t *pcm;                           /* kept from one song to the next */
    size_t   cap;
} decoder_t;

typedef void (*decoder_out_t)(void *ctx, int16_t *pcm, size_t frames, uint8_t ch);

bool decoder_open(decoder_t *d, const media_info_t *mi);    /* the same shape as before: only a reset, for a gapless join */
/* The voice of a file that has it apart (media_info_t.stems): 100 all of it, 0 none. It glides there. Stays from song to song */
void decoder_voice(decoder_t *d, int level);
/* Music and voice, stereo, to one: that glide. stride: from one frame to the next in both. In place of the music will do */
void stems_mix(const int16_t *music, const int16_t *voice, int stride, size_t frames, uint32_t rate, float hush, float *hushed, int16_t *out);
float stems_hush(int level);                                /* 0 … 100 as a fader feels it */
void decoder_reset(decoder_t *d);                           /* after a seek */
void decoder_close(decoder_t *d);                           /* keeps its buffers for the next song */
void decoder_free(decoder_t *d);                            /* closes, and those too */
int  decoder_run(decoder_t *d, const uint8_t *data, size_t len, decoder_out_t out, void *ctx);   /* -1: a bad frame */
/* The same, never more than 120 ms at once. decoder_more: there is more in data, which has to stay as it is; decoder_next gives it */
int  decoder_begin(decoder_t *d, const uint8_t *data, size_t len, decoder_out_t out, void *ctx);
bool decoder_more(const decoder_t *d);
int  decoder_next(decoder_t *d, decoder_out_t out, void *ctx);
#ifdef __ANDROID__
void decoder_rest(decoder_t *d, decoder_out_t out, void *ctx);      /* after the file's last frame: what Android's AAC decoder still holds back, 46 ms. Then only reset or close */
#endif
