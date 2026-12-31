#pragma once
/*
 * Readers for the library's files. Portable C (stdio), host-tested.
 *   .m4a  MPEG-4 audio with AAC or Apple Lossless (ALAC): tags from udta/meta/ilst, frames via stsz/stsc/stco
 *   .mp3  MPEG Layer III: ID3v2/v1 tags, frames by header (mp3_file.c)
 *   .opus Ogg Opus: tags from OpusTags (incl. METADATA_BLOCK_PICTURE), packets from pages
 *   .ogg  Opus too, or Vorbis
 *   .flac up to 8 channels and 24 bit (flac_file.c): comes out as .wav does; tags as in Opus, covers
 *   and one kind more whose sound is made while it is read, if the program has one (media_read_made below)
 *   .wav  PCM of any depth and rate (wav_file.c): comes out as 16 bit at 48 kHz or less
 *   .wma  Windows Media Audio 1 and 2 (asf_file.c): its blocks, tags and cover; not Pro, Lossless, Voice, or copy protected
 *   .aif  or .aiff, .aifc: the same in Apple's wrapping; tags, cover and lyrics from its ID3 tag
 * All channels of a file come out, with the speaker each is for (chan_mix.h mixes them to whatever
 * there is). Except ambisonics in Opus: only the first stream; and AAC with more than two, which the
 * decoder can't do: media_playable says so.
 */
#include "audiofiles/bigfile.h"
#include "audiofiles/chan_mix.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { MF_UNKNOWN = 0, MF_M4A, MF_OPUS, MF_MP3, MF_WAV, MF_FLAC, MF_SCAPE, MF_ALAC, MF_VORBIS, MF_AIFF, MF_WMA } media_fmt_t;     /* in the library's index: new ones at the end */

#define MEDIA_FRAME_MAX (32 * 1024)      /* a buffer for mr_read that every frame fits in: ALAC's are the big ones, 4096 samples */

#define MR_STR 128

/* How a song got here. In a tag of what the deck records and makes; the rest came from somewhere else. The numbers are in the
 * library's index, and in the order the library shows them. */
typedef enum { FROM_UNKNOWN, FROM_RADIO, FROM_SERVER, FROM_BLUETOOTH, FROM_IMPORTED, FROM_LIVE, FROM_SCAPE, FROM_KARAOKE, FROM_KINDS } media_from_t;
#define MEDIA_KARAOKE " (Karaoke)"         /* behind the album of a copy with the voice apart */
static inline const char *media_from_word(int f)     /* as in the tag: "radio". "" if unknown */
{
    static const char *const w[FROM_KINDS] = { "", "radio", "server", "bluetooth", "imported", "live", "soundscape", "karaoke" };
    return f > 0 && f < FROM_KINDS ? w[f] : "";
}

static inline size_t media_album_len(const char *album)       /* without that */
{
    const size_t n = strlen(album), k = sizeof MEDIA_KARAOKE - 1;
    return n >= k && !strcmp(album + n - k, MEDIA_KARAOKE) ? n - k : n;
}

typedef struct {
    media_fmt_t fmt;
    uint32_t    sample_rate;     /* rate of the decoded audio (Opus: always 48000) */
    uint8_t     channels;        /* that come out of the decoder, up to CM_MAX */
    uint8_t     file_channels;   /* in the file, if more */
    cm_map_t    map;             /* what they are */
    uint8_t     streams, coupled;    /* opus with more than one stream to a packet; the first `coupled` are stereo */
    bool        stems;           /* opus: the first stream is the music, the second the voice. channels: 2, as the decoder adds them up */
    uint8_t     stream_map[CM_MAX];  /* … and which decoded channel each channel is, 255 = silence */
    uint32_t    duration_ms;
    uint64_t    total_samples;   /* at sample_rate, excludes pre-skip; 0 = unknown (some MP3s) */
    uint32_t    frame_count;     /* m4a: access units; mp3: frames; opus: 0 (not counted) */
    uint32_t    max_frame;       /* largest AU in bytes (m4a), 0 if unknown */
    uint8_t     asc[8];          /* m4a AudioSpecificConfig */
    uint8_t     asc_len;
    uint8_t     aac_object;      /* 2 = AAC-LC */
    uint8_t     alac[24];        /* what the decoder of ALAC has to know */
    const uint8_t *vorbis[2];    /* and that of Vorbis: its first and third header without their first 7 bytes, the reader's */
    uint32_t    vorbis_len[2];
    uint8_t     wma[28];         /* and that of WMA: a WAVEFORMATEX with what follows it */
    uint8_t     wma_len;
    bool        locked;          /* copy protected: it can't be played */
    uint16_t    pre_skip;        /* opus, mp3: decoded samples to drop at the start */
    char        title[MR_STR], artist[MR_STR], album[MR_STR], genre[64];
    char        source[64];      /* our own recordings: the phone or microphone it came from */
    uint8_t     from;            /* media_from_t */
    char        place[64];       /* where, as it was labelled */
    bool        ours;            /* recorded or made by this deck: tag_edit can label it */
    uint16_t    track_no, track_total;
    bool        partial;
    bool        has_cover;
    /* only to be shown */
    uint32_t    file_rate;       /* wav, aiff, flac, alac: in the file, sample_rate is what comes out; else 0 */
    uint16_t    kbps;            /* of the sound, on average; 0: unknown */
    bool        vbr;             /* mp3: it varies */
    uint8_t     bits;            /* wav, flac, alac */
    char        date[24];        /* as it is in the tags: a year, a day, or when it was recorded */
} media_info_t;

media_fmt_t media_fmt_from_path(const char *path);     /* the kind of file: MF_M4A may turn out to be ALAC, and MF_OPUS Vorbis */

/* Tags and stream parameters, without reading the audio. 0 on success. */
int  media_probe(const char *path, media_info_t *mi);
/* Embedded front cover as JPEG/PNG bytes (malloc'd, caller frees). 0 on success. */
/* Lyrics in the file's tags, as UTF-8 text, LRC when they are timed: ID3 SYLT and USLT, M4A ©lyr, Opus and FLAC SYNCEDLYRICS
 * and LYRICS. malloc'd; NULL if there are none. */
char *media_lyrics(const char *path);
int  media_cover(const char *path, uint8_t **img, size_t *len);

/* The number Windows Media Player gave the album of this MP3. In a folder with many albums it calls their covers
 * AlbumArt_{number}_Large.jpg. false: it has none */
bool media_wm_album(const char *path, char out[37]);

bool media_playable(const media_info_t *mi);

/* Cuts stream s out of a multi-stream Opus packet, as an ordinary packet. *at: where to go on, 0 at
 * first. Returns its length, at most cap; 0: damaged. */
size_t opus_stream(const uint8_t *pkt, size_t len, size_t *at, bool last, uint8_t *out, size_t cap);

typedef struct media_reader media_reader_t;

media_reader_t *mr_open(const char *path, media_info_t *mi_out);
/* The same with something that isn't a file here (bf_from); fmt says what it is. f is the reader's from now on, closed even if it can't be read */
media_reader_t *mr_open_from(bf_t *f, media_fmt_t fmt, media_info_t *mi_out);
/* Next AAC or ALAC access unit / Opus or Vorbis packet / MP3 frame / block of PCM. Returns 1 with a frame, 0 at the end, -1 on error.
 * *samples = its duration at mi.sample_rate. *len > cap means the frame was skipped (too big). */
int  mr_read(media_reader_t *r, uint8_t *buf, size_t cap, size_t *len, uint32_t *samples);
/* Seeks to the frame containing ms. Opus and MP3 land earlier, so the decoder can pre-roll:
 * drop decoded samples from mr_raw_samples() up to the target. */
int  mr_seek_ms(media_reader_t *r, uint32_t ms);
/* On from where another reader of the same file has stopped: mr_byte of that one, 0: not known, and the time there. As mr_seek_ms, but in an
 * MP3 whose bit rate varies that only knows about where a second is */
int  mr_go_on(media_reader_t *r, uint32_t byte, uint32_t ms);
uint32_t mr_byte(const media_reader_t *r);           /* where in an MP3 the next frame is; 0: no MP3 */
uint32_t mr_pos_ms(const media_reader_t *r);
uint64_t mr_raw_samples(const media_reader_t *r);    /* decoded samples before the next frame, incl. pre-skip */
bool mr_pos_exact(const media_reader_t *r);          /* false after seeking a VBR MP3: position is an estimate */
void mr_close(media_reader_t *r);

/* Samples (48 kHz) in one Opus packet from its TOC, 0 if invalid. */
uint32_t opus_packet_samples(const uint8_t *pkt, size_t len);

#ifdef __cplusplus
}
#endif

/* A kind of file whose sound is made by the program instead of being read, such as Tape Deck's soundscapes: the file only says what
 * to make. One kind at most; without one such files are unknown. It is MF_SCAPE to everybody else, and comes as 16-bit stereo. */
typedef struct {
    const char *ext;                                         /* ".scape" */
    size_t      block;                                       /* read() gives a multiple of so many frames */
    int       (*info)(bf_t *f, media_info_t *mi);            /* 0: fills in rate, length, names, has_cover */
    bool      (*cover)(bf_t *f, uint8_t **jpeg, size_t *len);/* malloc'd */
    void     *(*open)(bf_t *f, media_info_t *mi);            /* as info; NULL: it can't */
    size_t    (*read)(void *made, int16_t *pcm, size_t frames);      /* 0: the end */
    uint64_t  (*pos)(void *made);                            /* frames */
    void      (*seek)(void *made, uint32_t ms);
    void      (*close)(void *made);
} media_made_t;
void media_read_made(const media_made_t *made);              /* before anything else is asked; made stays the caller's */
