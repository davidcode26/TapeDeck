#pragma once
/*
 * MP3 files: ID3 tags, the Xing/Info/VBRI header, and frame-by-frame reading.
 * Used through media_read.h. MPEG-1/2/2.5 Layer III; free-format files aren't supported.
 */
#include "audiofiles/media_read.h"

typedef struct { uint32_t rate, spf, bitrate, size; uint8_t ch; bool mpeg1; } mp3_hdr_t;
bool mp3_header(const uint8_t *p, mp3_hdr_t *h);       /* 4 bytes; false: no Layer III frame begins here */

typedef struct {
    bf_t    *f;
    uint32_t audio_off, end;      /* first real audio frame .. end of audio (before ID3v1) */
    uint32_t rate, spf;           /* sample rate, samples per frame */
    uint32_t frames;              /* 0 = unknown */
    uint32_t bitrate;             /* of the first frame, bps */
    uint32_t avg_q8;              /* average frame size in bytes, 24.8 */
    bool     vbr, exact;          /* exact: pos is known to the frame (not after a VBR seek) */
    uint8_t  toc[100];
    bool     has_toc;
    uint32_t hdr_sig;             /* header bits every frame shares */
    uint64_t pos;                 /* samples before the next frame, incl. encoder delay */
    uint8_t *win;                 /* read window */
    uint32_t win_off, win_len, at;
} mp3_t;

int  mp3_open(mp3_t *m, bf_t *f, media_info_t *mi);    /* tags + stream parameters; 0 on success */
int  mp3_read(mp3_t *m, uint8_t *buf, size_t cap, size_t *len, uint32_t *samples);
int  mp3_seek(mp3_t *m, uint64_t sample);              /* lands a few frames early: the decoder needs a run-up */
void mp3_go_on(mp3_t *m, uint32_t at, uint64_t pos);   /* the next frame begins at this byte, and at this sample: m->at and m->pos of before */
void mp3_close(mp3_t *m);                              /* doesn't close f */
int  mp3_cover(bf_t *f, uint8_t **img, size_t *len);
char *mp3_lyrics(bf_t *f);
bool mp3_wm_album(bf_t *f, uint8_t id[16]);            /* the number Windows Media Player gave its album */
/* An ID3 tag that is in another kind of file, at this byte: its names, its cover, its lyrics */
void  id3_names(bf_t *f, uint32_t at, media_info_t *mi);
int   id3_cover(bf_t *f, uint32_t at, uint8_t **img, size_t *len);
char *id3_lyrics(bf_t *f, uint32_t at);
/* A text as in such a tag, to UTF-8. enc: 0 Latin-1, 1 UTF-16 (low byte first, if it doesn't say), 2 UTF-16 with the high byte first, 3 UTF-8 */
void id3_text(char *d, size_t cap, uint8_t enc, const uint8_t *s, size_t len);
void id3_genre(media_info_t *mi, const char *s);            /* a name, or a number of ID3's list: "17", "(17)" */
