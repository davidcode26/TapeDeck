#pragma once
/*
 * Readers for the library's files. Portable C (stdio), host-tested.
 *   .m4a  MPEG-4 audio with AAC: tags from udta/meta/ilst, frames via stsz/stsc/stco
 *   .mp3  MPEG Layer III: ID3v2/v1 tags, frames by header (mp3_file.c)
 *   .opus Ogg Opus: tags from OpusTags (incl. METADATA_BLOCK_PICTURE), packets from pages
 *   .wav  PCM of any depth and rate (rec/wav_file.c): comes out as 16 bit at 48 kHz or less
 * Of a file with more than two channels the deck plays the first two (WAV) or the first stream (Opus).
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { MF_UNKNOWN = 0, MF_M4A, MF_OPUS, MF_MP3, MF_WAV } media_fmt_t;

#define MR_STR 128

typedef struct {
    media_fmt_t fmt;
    uint32_t    sample_rate;     /* rate of the decoded audio (Opus: always 48000) */
    uint8_t     channels;        /* that mr_read gives: 1 or 2 */
    uint8_t     file_channels;   /* in the file, if more */
    uint32_t    duration_ms;
    uint64_t    total_samples;   /* at sample_rate, excludes pre-skip; 0 = unknown (some MP3s) */
    uint32_t    frame_count;     /* m4a: access units; mp3: frames; opus: 0 (not counted) */
    uint32_t    max_frame;       /* largest AU in bytes (m4a), 0 if unknown */
    uint8_t     asc[8];          /* m4a AudioSpecificConfig */
    uint8_t     asc_len;
    uint8_t     aac_object;      /* 2 = AAC-LC */
    uint16_t    pre_skip;        /* opus, mp3: decoded samples to drop at the start */
    char        title[MR_STR], artist[MR_STR], album[MR_STR], genre[64];
    uint16_t    track_no, track_total;
    bool        partial;
    bool        has_cover;
} media_info_t;

media_fmt_t media_fmt_from_path(const char *path);

/* Tags and stream parameters, without reading the audio. 0 on success. */
int  media_probe(const char *path, media_info_t *mi);
/* Embedded front cover as JPEG/PNG bytes (malloc'd, caller frees). 0 on success. */
/* Lyrics in the file's tags, as UTF-8 text, LRC when they are timed: ID3 SYLT and USLT, M4A ©lyr, Opus SYNCEDLYRICS
 * and LYRICS. malloc'd; NULL if there are none. */
char *media_lyrics(const char *path);
int  media_cover(const char *path, uint8_t **img, size_t *len);

typedef struct media_reader media_reader_t;

media_reader_t *mr_open(const char *path, media_info_t *mi_out);
/* Next AAC access unit / Opus packet / MP3 frame / block of PCM. Returns 1 with a frame, 0 at the end, -1 on error.
 * *samples = its duration at mi.sample_rate. *len > cap means the frame was skipped (too big). */
int  mr_read(media_reader_t *r, uint8_t *buf, size_t cap, size_t *len, uint32_t *samples);
/* Seeks to the frame containing ms. Opus and MP3 land earlier, so the decoder can pre-roll:
 * drop decoded samples from mr_raw_samples() up to the target. */
int  mr_seek_ms(media_reader_t *r, uint32_t ms);
uint32_t mr_pos_ms(const media_reader_t *r);
uint64_t mr_raw_samples(const media_reader_t *r);    /* decoded samples before the next frame, incl. pre-skip */
bool mr_pos_exact(const media_reader_t *r);          /* false after seeking a VBR MP3: position is an estimate */
void mr_close(media_reader_t *r);

/* Samples (48 kHz) in one Opus packet from its TOC, 0 if invalid. */
uint32_t opus_packet_samples(const uint8_t *pkt, size_t len);

#ifdef __cplusplus
}
#endif
