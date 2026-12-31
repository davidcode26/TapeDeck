#pragma once
/*
 * A station that is cut in pieces (HTTP Live Streaming): a playlist that is asked for again and again names files of some seconds each,
 * and the sound is in those, as it is or in an MPEG transport stream. Read here: the playlists' text, and the pieces, which come out as
 * a stream of ADTS or MP3 for air.h. Not: pieces that are encrypted or MP4. Portable C, no allocation, host-tested; as in air.h
 * nothing that comes is believed.
 */
#include "musicweb/air.h"

#define HLS_TITLE 300

bool hls_variant(const char *text, char *out, size_t cap);   /* it is a list of lists: the address of the best one for the ear. false: it isn't */

typedef struct { uint64_t first; uint32_t n, target_ms; bool ended; } hls_info_t;     /* the pieces have numbers: from first on, n of them */
typedef struct { uint32_t ms; char title[HLS_TITLE], url[AIR_HOP]; } hls_piece_t;     /* title: as after a StreamTitle, "" if there is none */
bool     hls_info(const char *text, hls_info_t *o);          /* false: we can't play it, or it is none */
bool     hls_piece(const char *text, uint64_t number, hls_piece_t *o);
uint64_t hls_begin_at(const char *text, const hls_info_t *i);        /* where to begin listening: a little before the newest */

/* one piece after the other, in parts of any size */
typedef struct {
    enum { HLS_WHAT, HLS_TAG, HLS_PLAIN, HLS_TS, HLS_NOT } kind;
    uint8_t  pkt[188];
    size_t   n;
    uint32_t skip;
    int      pmt, pid;                                       /* which packets say what there is, and have the sound. -1: not known */
    bool     in;                                             /* a part of the sound has begun */
} hls_un_t;
void hls_un_begin(hls_un_t *u);
bool hls_un_feed(hls_un_t *u, const uint8_t *data, size_t len, void (*out)(void *ctx, const uint8_t *data, size_t len), void *ctx);     /* false: we can't play it */

bool hls_join(char *out, size_t cap, const char *at, const char *to);       /* the address `to` as seen from `at` */
