#pragma once
/*
 * FLAC files: written while recording, and any of them read. Portable C (bigfile), host-tested.
 *
 * Writing: 16 or 24 bit, 1 to 8 channels, blocks of 4096 frames. Only integer sums of neighbouring samples
 * (the format's fixed predictors) and Rice codes, so it keeps up with a recording; two channels go as
 * middle and side where that is shorter. A few percent larger than what a PC makes at its slowest.
 *   0     "fLaC", the stream's data, tags, cover, padding
 *   4096  (or later, with a cover) the sound, only ever added to
 * The length goes in at the end. Without it players go by the frames, each of which has its number and
 * a checksum: a power cut costs the last few seconds, and flac_recover() adds length and tags.
 *
 * Reading: everything the format has, up to 24 bit. A damaged stretch comes out as silence of the same length.
 */
#include "audiofiles/wav_file.h"

#define FLAC_MAX_CH 8

typedef struct flac_writer flac_writer_t;

bool     flac_can(const wav_fmt_t *fmt);               /* this kind of sound fits in a FLAC file */
flac_writer_t *flac_open(const char *path, const wav_fmt_t *fmt, const rec_tags_t *tags);   /* tags: how much room to keep; may be NULL */
int      flac_write(flac_writer_t *w, const void *data, size_t len);   /* whole frames, little endian, as in a WAV file */
int      flac_sync(flac_writer_t *w);
uint64_t flac_frames(const flac_writer_t *w);
uint64_t flac_room(const flac_writer_t *w);            /* bytes until the card's format allows no more */
int      flac_close(flac_writer_t *w, const rec_tags_t *tags);         /* frees w */
void     flac_abort(flac_writer_t *w);                 /* close and delete */
int      flac_recover(const char *path, const rec_tags_t *tags, uint32_t *duration_ms);

typedef struct {
    wav_fmt_t fmt;                   /* what flac_read gives: up to 16 bits come as 16, more as 24 */
    uint8_t   bits;                  /* in the file */
    uint32_t  block;                 /* the longest */
    bool      fixed;                 /* all but the last are that long */
    uint64_t  frames;                /* 0: not known */
    uint64_t  start, end;            /* of the sound, in the file */
    uint64_t  tags_at, art_at;       /* a VORBIS_COMMENT block, a PICTURE block (the front cover if there is one) */
    uint32_t  tags_len, art_len;     /* 0: none */
} flac_info_t;

int      flac_parse(bf_t *f, flac_info_t *fi);         /* 0 = a FLAC file we can read */
uint64_t flac_count(bf_t *f, const flac_info_t *fi);   /* frames, from the last ones there: for files without a length */

typedef struct flac_reader flac_reader_t;

flac_reader_t *flac_reader(bf_t *f, const flac_info_t *fi);     /* f stays the caller's */
size_t   flac_read(flac_reader_t *r, void *out, size_t frames); /* little endian; fewer at the end */
int      flac_seek(flac_reader_t *r, uint64_t frame);
void     flac_reader_free(flac_reader_t *r);
