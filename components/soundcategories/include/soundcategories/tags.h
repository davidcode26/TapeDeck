#pragma once
/*
 * What a song sounds like, in words: from its record (songparts/record.h) to the filters of the search, "Mood/Sad" or "Instrument/Bells". Of each
 * tag a byte: how much the song is like it, and whether that is enough to be found by it.
 *
 * A tag is one sound or several ("Trance" isn't one), each with a border of its own, so that a library without an organ has no organ music and one
 * of piano music is all piano. Each part of the song is compared by itself: one that lands far inside is enough, those at the border need more of the song
 * (no song is ever averaged). A broad tag fits as well if one of its finer ones does. Mostly the sound decides, and a
 * genre in the file that says "rock" counts, too. Portable C, no files, any task.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "soundcategories/tags_data.h"

#define TAG_MODEL 1                                          /* of the records that these tags are for: songparts_record_model */
#define TAG_FITS  0x80                                       /* in a tag's byte: it has this tag. Below that: how much, 0 to 127, 25 is usual */

const char *tags_path(int tag);                              /* "Mood/Sad/Lonely"; NULL: beyond the last */
int         tags_find(const char *path);                     /* -1: there is none of that name */

/* What the file says about itself. Never NULL */
typedef struct { const char *genre, *album, *artist; } tag_facts_t;
bool tags_of(const uint8_t *rec, const tag_facts_t *f, uint8_t out[TAGS]);      /* false: no memory, or nothing to be heard in it */
