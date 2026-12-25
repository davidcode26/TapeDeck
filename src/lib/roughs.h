#pragma once
/*
 * The small prints (audioprints/rough.h) of the songs in lib/prints, under the same numbers, in two files beside it in TapeDeck/Tables/: thin.tbl, a
 * thirty-fifth of its size, which every search reads from front to back; and rough.tbl, three times as large, of which only the few songs are
 * read that the thin ones pick. Small and large libraries go the same way. Only a piece of each file is in the memory, and 2 bytes a song.
 * They are made by whoever goes through the prints anyway, and may be deleted. One task.
 */
#include <stdbool.h>
#include <stdint.h>

#define ROUGHS_LONGEST 5632                                  /* bytes: 30 minutes */

uint32_t       roughs_count(void);                           /* the songs below this have both. Looks at thin.tbl if the prints aren't the same any more */
/* NULL: that song has none, or it can't be read. Valid until the next call */
const uint8_t *roughs_thin(uint32_t song, int *steps);       /* for rough_fit_thin(). Quickest one song after the other */
const uint8_t *roughs_get(uint32_t song, int *steps);        /* for rough_fit(): a small read */
bool           roughs_near(uint32_t song);                   /* its thin one is in the memory just now */
/* song must be roughs_count(): one after the other. steps NULL: that song is gone, or has no print */
bool           roughs_add(uint32_t song, const uint8_t *steps, int n);
void           roughs_rest(void);                            /* writes what is new, and closes the files */
void           roughs_forget(void);                          /* gives the memory back */
