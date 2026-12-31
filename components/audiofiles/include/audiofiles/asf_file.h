#pragma once
/*
 * ASF, the wrapping of .wma files: names, cover and lyrics from its header, and the sound's blocks from its packets, which are all
 * of one length. For media_read.c. What is in the blocks is a decoder's business.
 */
#include "audiofiles/bigfile.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint64_t data;               /* the first packet */
    uint32_t packet, packets;    /* bytes of each, and how many */
    uint32_t preroll;            /* ms: all times in it are later by so much */
    uint8_t  stream;             /* which one is the sound */
    uint8_t  span;               /* over so many blocks a block is spread, in pieces: 1, it isn't */
    uint16_t spread, piece;
    uint8_t  fmt[28];            /* a WAVEFORMATEX with up to 10 bytes behind it */
    uint8_t  fmt_len;
    bool     locked;             /* copy protected */
    uint64_t cover, lyrics;      /* 0: none */
    uint32_t cover_len, lyrics_len;
} asf_t;

typedef struct {
    bf_t    *f;
    const asf_t *a;
    uint8_t *pkt;                /* the packet that is read */
    uint32_t next;               /* the packet after it */
    uint32_t at, end;            /* in pkt: what comes next, and its end; at >= end: it is through */
    int      left;               /* parts still in it */
    uint8_t  prop, len_kind;
    bool     many;
    uint32_t sub_end, sub_time, sub_step;    /* small ones in a row, up to there */
    uint8_t *obj;                /* some blocks that belong together, as they come in */
    uint32_t cap, size, have, no, time, given;
} asf_reader_t;

/* what the names go into: a text each, in UTF-8 */
typedef void (*asf_text_t)(void *ctx, const char *name, const uint8_t *utf16, size_t bytes, uint32_t number, bool is_number);
int  asf_parse(bf_t *f, asf_t *a, uint64_t *ms, asf_text_t text, void *ctx);        /* 0: it has sound in it */
int  asf_start(asf_reader_t *r, bf_t *f, const asf_t *a);     /* 0. a stays the caller's */
void asf_stop(asf_reader_t *r);
/* The next block of align bytes. 1; 0: the end; -1: no memory. ms: its time, or UINT32_MAX if only that of one before it is known */
int  asf_block(asf_reader_t *r, uint32_t align, const uint8_t **block, uint32_t *ms);
/* On from the last packet whose first block is there by then */
int  asf_seek(asf_reader_t *r, uint32_t ms);
