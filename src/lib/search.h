#pragma once
/*
 * Searching the library as one types. Every word has to begin a word of the name; capitals, accents, dots and apostrophes
 * don't count, and neither do spaces in the name: "bey" finds Beyoncé, "acdc" AC/DC, "dont" Don't. Portable C.
 */
#include "lib/library.h"

typedef enum { SEARCH_ARTIST, SEARCH_ALBUM, SEARCH_SONG } search_kind_t;
typedef struct { search_kind_t kind; uint32_t item; } search_hit_t;      /* the item of that shelf */
typedef struct { lib_shelf_t shelf[3]; } search_t;                       /* what library_show says, by kind */

bool     search_open(search_t *s);                   /* sorts all of it once; false: no memory */
void     search_close(search_t *s);
/* Artists, albums, songs with one of the words in the title, then the other songs of such an artist or album. A few artists and
 * albums at most, so that songs always have room. Returns how many. */
uint32_t search_for(const search_t *s, const char *words, search_hit_t *out, uint32_t cap);
bool     search_same(const char *name, const char *words);       /* for tests: does this name alone have them all */
