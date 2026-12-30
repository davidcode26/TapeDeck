#pragma once
/*
 * The prints of the songs on this card (audioprints/print.h), in one file, TapeDeck/Tables/prints.tbl, which can be read from front to back.
 * Songs are only added to it, and many at once: a card takes one long write far better than many short ones. One whose file is gone
 * stays until a quarter of them are gone. About 11 KB a song on the card. What is asked for most is once more in list.tbl beside it, 48 bytes
 * a song, so memory has only a place in a table for each: 5 to 9 bytes. prints_get and prints_find may read the card.
 * The files may be deleted: list.tbl is made of the other one, whose prints are made again. Portable C; any task.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AUDIOPRINTS_OLD_PRINTS                /* still in use here, knowingly: audioprints/old.h */
#include "audioprints/print.h"

#define PRINTS_LONG 3750                                     /* steps: 30 minutes */
#define PRINTS_NONE UINT32_MAX
#ifndef PRINTS_AT_ONCE
#define PRINTS_AT_ONCE (128 * 1024)                          /* written when there is so much */
#endif

typedef struct {
    uint64_t file;                                           /* its file ID (lib/song_id.h); 0: replaced by a later one */
    uint64_t twin;                                           /* the file of which this one is a copy, 0: none was found */
    uint32_t ms;                                             /* as long as the file was then */
    uint32_t at;                                             /* where its steps are */
    uint16_t steps;                                          /* 0: no print could be made of it */
    uint8_t  whole[PRINT_STEP];                              /* print_whole */
} print_info_t;

bool     prints_open(const char *root);                      /* the TapeDeck folder. false: no memory, or the card can't be read */
void     prints_close(void);
bool     prints_table(const char *name, char *out, size_t size);      /* the path of another file beside this one. false: it isn't open */
uint32_t prints_count(void);                                 /* songs have numbers below this, which they keep until prints_age changes */
uint32_t prints_age(void);
bool     prints_get(uint32_t i, print_info_t *out);          /* false: there is none of that number any more */
uint32_t prints_find(uint64_t file, uint32_t ms);            /* PRINTS_NONE: there is none of the file as it is now */
bool     prints_add(uint64_t file, uint32_t ms, uint64_t twin, const uint8_t *steps, uint16_t n);
bool     prints_keep(void);                                  /* writes down what isn't on the card yet */
void     prints_rest(void);                                  /* closes the file until it is needed again: the card goes off */
/* Its steps from `from` on, up to n of them; returns how many. whole: also makes sure that they are what was written */
int      prints_read(uint32_t i, int from, int n, uint8_t *out, bool whole);
/* Leaves out those that aren't wanted any more, if that is worth it. tick: may wait; false gives up */
void     prints_tidy(bool (*wanted)(void *ctx, uint64_t file), bool (*tick)(void *ctx), void *ctx);
