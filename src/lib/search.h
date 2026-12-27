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
/* A path from the card's root on, and text as text_plain makes it: how much of the path there is up to the end of the folder or file that it ends in, 0 if
 * it isn't in it. slash: a / came after it. Then the text has to end where a folder's name does, and it is what is in that folder */
size_t   search_path(const char *path, const char *plain, bool slash);
/* The path without what is the same for all of them: the card's name, and of what is in Tape Deck's own folder (root) that and Library. No / before it */
const char *search_path_own(const char *path, const char *root);
bool     search_same(const char *name, const char *words);       /* for tests: does this name alone have them all */
