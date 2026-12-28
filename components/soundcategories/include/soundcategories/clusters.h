#pragma once
/*
 * Several sounds as a few clusters, never as one average: an artist who plays two styles isn't something in between. For "sounds like this artist,
 * this album, these songs": gather the sounds of their records (songparts/record.h), sort them, and compare other songs with each cluster by itself.
 * Portable C, no files, any task.
 */
#include <stdbool.h>
#include <stdint.h>

#include "songparts/record.h"

#define SOUND_SMALL 48                                       /* small clusters, at most */

typedef struct { int8_t v[SONGPARTS_SOUND]; float len; } sound_t;      /* len: seconds of it */
typedef struct { sound_t *s; int n, cap; } sound_list_t;     /* begin with all of it 0; free(s) at the end */

/* Adds the different sounds of a record, each with the time it takes there. only: of that part; -1: of all. False: no memory */
bool sound_list_add(sound_list_t *l, const uint8_t *rec, int only);

/* Sorts sounds that are alike together. First into up to SOUND_SMALL small clusters, which take the place of the sounds in l; then the small ones that
 * are alike make a large one, and `of` says which large one each small one belongs to. Returns how many large ones, 0 without memory */
int sound_clusters(sound_list_t *l, int of[SOUND_SMALL]);
