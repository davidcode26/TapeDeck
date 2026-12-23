#pragma once
/*
 * What comes from a radio station, taken apart as it arrives: the answer's header (HTTP, or the "ICY" of old
 * Shoutcast servers), chunks, the song titles between the sound, and the sound as whole frames, ready for a
 * decoder or a file. MP3 (Layer III) and AAC (ADTS, LC and HE). Anything can come from out there, damaged or meant
 * to harm: nothing is believed. Portable C, no allocation, host-tested.
 *
 * The same reader takes the station directory's answers, and files: with `body` set, they are passed on as they are.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AIR_URL   600                       /* what we ask for */
#define AIR_HOP   2048                      /* where a server may send us: GitHub's addresses have 900 characters and more */
#define AIR_FRAME 8192                      /* more than any frame has */
#define AIR_TEXT  128

typedef enum { AIR_NONE, AIR_MP3, AIR_AAC } air_codec_t;
/* rate: of the core. HE-AAC comes out of the decoder at twice that. samples: a frame, at that rate */
typedef struct { uint8_t codec, ch; uint16_t samples, kbps; uint32_t rate; } air_fmt_t;

typedef struct {
    void *ctx;
    void (*frame)(void *ctx, const air_fmt_t *f, const uint8_t *data, size_t len);     /* MP3: with its header, AAC: without */
    void (*title)(void *ctx, const char *title);                                       /* as sent; see air_song */
    void (*body)(void *ctx, const uint8_t *data, size_t len);                          /* set: this and neither of those */
    bool     file;                          /* body: a song, of any size. It has to be whole */
    bool     song;                          /* frames of a file, which has an end. What is in front of the sound is stepped over */
    uint64_t from;                          /* file, song: the bytes before this one are there already; see air_t.partial */
    const char *post, *action;              /* a question in XML, sent along, and its SOAPACTION. NULL: only the address is asked for */
} air_to_t;

typedef enum {
    AIR_OK,                                 /* go on */
    AIR_GO_TO,                              /* it is somewhere else: air_t.url */
    AIR_REFUSED,                            /* air_t.status says why */
    AIR_CANT_PLAY,                          /* neither MP3 nor AAC, or cut in pieces (HLS) */
} air_result_t;

typedef struct {
    air_to_t  to;
    char      url[AIR_HOP];                 /* where we are, then where to go */
    int       status;
    air_fmt_t fmt;                          /* of the last frame */
    uint32_t  frames;
    /* header */
    char      line[AIR_HOP + 32];
    size_t    line_n;
    char      to_url[AIR_HOP];              /* while it is put together */
    bool      in_body, first_line, moved, list, chunked;
    uint8_t   chunk_at;
    uint64_t  chunk_left;
    bool      partial;                      /* it begins at to.from, as asked. Else: at the beginning */
    uint64_t  length, passed;               /* of the body: what was announced, UINT64_MAX: nothing; and what has come */
    /* titles between the sound */
    uint32_t  meta_every, meta_left;
    int       meta_n;                       /* -1: sound; 0: its length comes next; else what is still to come */
    size_t    meta_len;
    char      meta[16 * 255 + 1];
    /* frames, and a playlist's text */
    uint8_t   buf[AIR_FRAME * 2];
    size_t    n;
    uint64_t  eaten, skip;                  /* of the body before buf; and what is still to be stepped over */
    uint64_t  at;                           /* in `frame`: where in the file it begins, with to.from */
    uint32_t  lost, sig;                    /* bytes since the last frame; what all frames have in common, 0: not in step */
    bool      failed;
} air_t;

void         air_begin(air_t *a, const char *url, const air_to_t *to);
air_result_t air_feed(air_t *a, const uint8_t *data, size_t len);
air_result_t air_end(air_t *a);             /* the server has hung up */
bool         air_whole(const air_t *a);     /* all of the body has come; false if it doesn't say how much there is */

/* http or https. The path has the query; it points into url. */
bool air_split_url(const char *url, bool *tls, char *host, size_t cap, uint16_t *port, const char **path);
bool air_at_home(const uint8_t *ip, size_t n);              /* 4 or 16 bytes: an address in the house, or no place at all */
int  air_request(char *out, size_t cap, const char *host, uint16_t port, bool tls, const char *path, bool titles, uint64_t from);   /* its length */
int  air_post(char *out, size_t cap, const char *host, uint16_t port, bool tls, const char *path, const char *action, size_t len);         /* what goes before len bytes of XML */

/* "Artist - Title" and what else is sent. False: no song (an advertisement, the news, nothing). */
bool air_song(const char *raw, char *artist, char *title, size_t cap);
uint32_t air_song_ms(const char *raw);                      /* how long it is; 0: most stations don't say */
void air_utf8(char *out, size_t cap, const char *in);       /* it may have been Latin-1; no control characters, trimmed */
