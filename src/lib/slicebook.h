#pragma once
/*
 * The slices of songs (audioprints/slices.h), of this device's own and of those that others have: Tables/narrow.tbl in TapeDeck (lib/book.h). They are
 * 20 Hz wide, about 1.4 KB for 4 minutes, and there are some of every song on every device: songs are known by them in the room (audio/ear.h), and
 * copies (work/twins.h). Until January 2027 there were some of 160 Hz as well, seven times as large, which nothing needs any more: their
 * files are deleted when this one is opened.
 *
 * Slices lie where a phone's microphone and a small speaker both carry sound:
 * when that range changes, so must the mark of the file, which is then begun anew. Any task.
 */
#include "lib/book.h"

#define SLICES_LOWEST  300                                   /* Hz */
#define SLICES_HIGHEST 3500
#define SLICES_LONGEST 720                                   /* blocks of 5 s: an hour of a song at most */
#define SLICE_NARROW 27                                      /* bytes of a block: slices_record, which slicebook_open makes sure of */

bool     slicebook_open(const char *root);                   /* the TapeDeck folder; once, and again if it was false: no memory, or the card can't be read */
book_t  *slicebook(void);                                    /* NULL until then */
void     slicebook_rest(void);                               /* before the deck sleeps */
bool     slicebook_has(uint64_t file, uint32_t ms);          /* those of it, or that there are none */
bool     slicebook_add(uint64_t file, uint32_t ms, const uint8_t *slices, uint32_t blocks);
bool     slicebook_keep(void);
