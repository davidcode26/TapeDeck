#pragma once
/*
 * Covers and lyrics for the other devices of the group, and from them (docs/SYNC.md, 4). The exchange itself is net/share.
 *
 * What another device may have is seen from its files: every song in its songs.tsv, and a line in extras.tsv for what it found online
 * later. This one goes through both, once, and asks for what it lacks. With the song here, it is saved beside it, as if it had been
 * found here; else as Known/<ab>/<track ID>.jpg or .lrc. What is there is never replaced.
 *
 * One group's task uses extras_next and what follows from it; the rest is for everybody.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include "songid/song_id.h"
#include "lib/library.h"

typedef struct { char track[SONG_ID_TEXT]; bool words, timed; uint32_t ms; } extras_want_t;     /* else a cover. timed: only such; ms: of the file here, 0: none */

void     extras_init(const char *root);                    /* the TapeDeck folder; after the library */
/* What this device has: a small baseline JPEG, or the text of an .lrc file. malloc'd; NULL: nothing that fits */
uint8_t *extras_give(const extras_want_t *w, size_t *len);
/* The next thing to ask that device for. 1: that; 0: no more; -1: still looking, say something meanwhile */
int      extras_next(const char *peer, extras_want_t *w);
void     extras_stop(bool all);                            /* the meeting is over; all: what extras_next said last has been dealt with */
bool     extras_same(const extras_want_t *w, uint64_t sum);          /* that very cover has just come for another song: done */
FILE    *extras_part(void);                                /* to write it to */
bool     extras_took(const extras_want_t *w, uint64_t sum, bool whole);        /* it is closed. true: saved */
uint64_t extras_sum(const uint8_t *b, size_t n, uint64_t sum);       /* sum: 0 to begin with */

/* for a song without a file here, which another device has: where its words or its cover go. The folders are made */
bool     extras_place(uint32_t id, bool words, char to[LIB_BESIDE]);
bool     extras_keep_words(uint32_t id, const char *text);  /* there; instead of ones that are, as those had no times or were for another length */
void     extras_found(uint32_t id, bool words);            /* one was found online for this song, and saved */
uint32_t extras_own(void);                                 /* changes with that */
