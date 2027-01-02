#pragma once
/*
 * A file with something about many songs, each found by its file ID, and read from front to back. What is kept of a song is n pieces of one size.
 * Songs are only added to it, and many at once: a card takes one long write far better than many short ones. One whose file is gone stays until
 * a quarter of them are gone. Where each song lies is once more in a second file beside it, 24 bytes a song, so memory has only a place in a
 * table for each: 5 to 9 bytes. That one may be deleted: it is made of the other. Portable C; any task.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct book book_t;
typedef struct { uint64_t file; uint32_t ms, at, n; } book_song_t;      /* its file ID (songid/song_id.h); as long as the file was then; where it lies; pieces, 0: there is nothing of it, and that is known */
#define BOOK_NONE UINT32_MAX

/* The files path.tbl and path.list. magic: of whatever is in it; a file with another one is begun anew. size: bytes of a piece; most: pieces of a song.
 * NULL: no memory, or the card can't be read */
book_t  *book_open(const char *path, uint32_t magic, uint32_t size, uint32_t most);
void     book_close(book_t *b);                              /* what isn't on the card yet is lost: book_keep first */
uint32_t book_count(book_t *b);                              /* songs have numbers below this, which they keep until book_age changes */
uint32_t book_age(book_t *b);
bool     book_get(book_t *b, uint32_t i, book_song_t *out);  /* false: there is none of that number any more */
uint32_t book_find(book_t *b, uint64_t file, uint32_t ms);   /* BOOK_NONE: there is none of the file as it is now */
bool     book_add(book_t *b, uint64_t file, uint32_t ms, const uint8_t *data, uint32_t n);      /* in place of an earlier one of that file */
bool     book_keep(book_t *b);                               /* writes down what isn't on the card yet */
void     book_rest(book_t *b);                               /* that, and closes the files until they are needed again: the card goes off */
/* Its pieces from `from` on, up to n of them; returns how many. whole: also makes sure that they are what was written */
uint32_t book_read(book_t *b, uint32_t i, uint32_t from, uint32_t n, uint8_t *out, bool whole);
/* Leaves out those that aren't wanted any more, if that is worth it. tick: may wait; false gives up */
typedef void (*book_wanted_t)(void *ctx, const uint64_t *file, uint32_t n, bool *yes);     /* file goes up; yes: all false before */
void     book_tidy(book_t *b, book_wanted_t wanted, bool (*tick)(void *ctx), void *ctx);
