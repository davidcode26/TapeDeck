#pragma once
/*
 * The slices of songs (audioprints/slices.h), of this device's own and of those that others have: two files in TapeDeck/Tables (lib/book.h).
 *
 *     narrow.tbl   20 Hz, with which a library is searched. About 1.4 KB for 4 minutes; of every song, so they go to every device
 *     wide.tbl     160 Hz, for the closer look. About 10 KB; of this device's own songs, and of those it has made for others
 *
 * A song is made in both widths at once, block for block. Slices lie where a phone's microphone and a small speaker both carry sound:
 * when that range changes, so must the marks of the files, which are then begun anew. Any task.
 */
#include "lib/book.h"

#define SLICES_LOWEST  300                                   /* Hz */
#define SLICES_HIGHEST 3500
#define SLICES_LONGEST 720                                   /* blocks of 5 s: an hour of a song at most */
typedef enum { SLICES_NARROW, SLICES_WIDE, SLICES_KINDS } slices_kind_t;
#define SLICE_NARROW 27                                      /* bytes of a block: slices_record, which slicebook_open makes sure of */
#define SLICE_WIDE   202

bool     slicebook_open(const char *root);                   /* the TapeDeck folder; once, and again if it was false: no memory, or the card can't be read */
book_t  *slicebook(slices_kind_t kind);                      /* NULL until then */
void     slicebook_rest(void);                               /* before the deck sleeps */
bool     slicebook_has(uint64_t file, uint32_t ms);          /* its narrow ones, or that there are none */
bool     slicebook_add(uint64_t file, uint32_t ms, const uint8_t *narrow, const uint8_t *wide, uint32_t blocks);
bool     slicebook_keep(void);
