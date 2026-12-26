#pragma once
/*
 * WAV files of any length: 16/24/32-bit PCM (and reading 32-bit float), any number of channels.
 * Portable C (bigfile), host-tested.
 *
 *   0     RIFF/RF64 header, room for ds64, fmt, filler
 *   4096  samples, written in whole blocks so the card gets aligned transfers
 *   end   LIST/INFO tags
 *
 * Over 4 GB (exFAT cards) the header turns into RF64, which every serious editor reads.
 * The sizes in the header are brought up to date at every sync, so a power cut leaves a playable
 * file; wav_recover() also gets back what came after the last sync and adds the tags.
 */
#include "audiofiles/bigfile.h"
#include "audiofiles/rec_tags.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define WAV_MAX_CH 32

typedef struct {
    uint32_t rate;
    uint8_t  channels;
    uint8_t  bits;               /* 16, 24, 32 */
    bool     is_float;
} wav_fmt_t;

static inline size_t wav_frame_bytes(const wav_fmt_t *f) { return (size_t)f->channels * f->bits / 8; }

typedef struct wav_writer wav_writer_t;

wav_writer_t *wav_open(const char *path, const wav_fmt_t *fmt);
int      wav_write(wav_writer_t *w, const void *data, size_t len);    /* whole frames, little endian */
int      wav_sync(wav_writer_t *w);                    /* sizes in the header, file on the card */
uint64_t wav_frames(const wav_writer_t *w);
uint64_t wav_room(const wav_writer_t *w);              /* bytes until the card's format allows no more */
int      wav_close(wav_writer_t *w, const rec_tags_t *tags);   /* frees w */
void     wav_abort(wav_writer_t *w);                   /* close and delete */
int      wav_recover(const char *path, const rec_tags_t *tags, uint32_t *duration_ms);

typedef struct {
    wav_fmt_t fmt;
    uint64_t  data_off, frames;
    bool      placed;            /* mask counts; otherwise the file is from before there were masks */
    uint32_t  mask;              /* which speakers the channels are for; 0: none in particular */
    char      title[128], artist[128], album[128], genre[64], recorded[32], source[64], place[64], from[16];
    bool      ours;              /* made by this deck */
    uint16_t  track_no;
    bool      big;               /* AIFF: the samples are the other way round, see aiff_turn */
    uint64_t  id3_at;            /* AIFF: where its ID3 tag is, 0: none */
} wav_info_t;

int      wav_parse(bf_t *f, wav_info_t *wi);           /* 0 = a WAV file we can read */
int      aiff_parse(bf_t *f, wav_info_t *wi);          /* the same for AIFF, and AIFF-C that isn't compressed */
void     aiff_turn(const wav_info_t *wi, uint8_t *samples, size_t frames);     /* as read from the file, to little endian */
