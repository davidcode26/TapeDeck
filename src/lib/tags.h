#pragma once
/*
 * What a song sounds like, in words: from its record (songparts/record.h) to the filters of the search, "Mood/Sad" or "Instrument/Bells". Of each
 * tag a byte: how much the song is like it, and whether that is enough to be found by it.
 *
 * How much is enough depends on the library: the saddest 15 of 100 songs are the sad ones. So all records are gone through twice first, for what is usual
 * (tags_learn); a library that is small goes by what is usual in a large one. Mostly the sound decides, and a genre in the file that says "rock"
 * counts, too. Portable C, no files, any task.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lib/tags_data.h"

#define TAG_MODEL 1                                          /* of the records that these tags are for: songparts_record_model */
#define TAG_FITS  0x80                                       /* in a tag's byte: it has this tag. Below that: how much, 0 to 127, 25 is usual */
#define TAGS_FEW  500                                        /* with fewer songs TAG_USUAL is better than what they say themselves */

const char *tags_path(int tag);                              /* "Mood/Sad/Lonely"; NULL: beyond the last */
int         tags_find(const char *path);                     /* -1: there is none of that name */

typedef struct tags_learn tags_learn_t;
tags_learn_t *tags_learn(void);                              /* NULL: no memory */
bool tags_learn_song(tags_learn_t *l, const uint8_t *rec);   /* every song, then tags_learn_again, then every song once more. false: no memory */
void tags_learn_again(tags_learn_t *l);
void tags_learned(tags_learn_t *l, tag_scale_t *out);
void tags_learn_free(tags_learn_t *l);

/* What the file says about itself. Never NULL */
typedef struct { const char *genre, *album, *artist; } tag_facts_t;
bool tags_of(const tag_scale_t *s, const uint8_t *rec, const tag_facts_t *f, uint8_t out[TAGS]);      /* false: no memory, or nothing to be heard in it */
