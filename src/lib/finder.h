#pragma once
/*
 * The search screen's questions: which songs are dreamy and by whom, what else sounds like this one, which parts of a song it is about.
 *
 * A search is a list of terms. One with values lets only some songs through; one without divides them into headings, the first one first, and the
 * next one within each. All of it comes from the library, the tables of what fits (lib/fits.h) and the records of how songs sound (lib/sounds.h);
 * nothing is worked out but what is asked for. Portable C. A finder is for one task: the answers can take a second or more.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "songparts/songparts.h"

typedef enum {
    FK_ALBUM, FK_ARTIST, FK_COPY, FK_DECADE, FK_FORMAT, FK_GENRE, FK_GROUP, FK_INSTRUMENT, FK_MOOD, FK_ADDED, FK_PLAYS, FK_PATH, FK_SOUND, FK_STYLE, FK_DECK, FK_TEMPO, FK_TITLE, FK_VOICE, FK_YEAR,
    FK_CHOICES,                                              /* those above can be added by hand, and stand in the order of their names */
    FK_LIKE = FK_CHOICES, FK_PART, FK_NEAR_ARTIST, FK_NEAR_ALBUM,        /* what sounds like that song, part, artist, album */
    FK_KINDS
} find_kind_t;

/* Several values, one of which is enough, have FIND_OR between them. A value: of what is heard its path, "Sad/Lonely"; a name; of an album its name,
 * FIND_BY and its artist; words of a title; of a song its key as 16 digits, FIND_BY and its title, and of a part another FIND_BY and its number.
 * A piece of a path: letters that stand anywhere in where the file is, capitals and signs don't count. A whole folder, with all in it: FIND_BY and
 * its path, "Compilations/Summer"; with a / behind it only the songs that are in none of the folders in it.
 * Some words of an artist's or album's name: FIND_WORDS in front of them */
#define FIND_OR    '\x1f'
#define FIND_BY    '\x1d'
#define FIND_WORDS '*'
#define FIND_IS_WORDS(v) (*(v) == FIND_WORDS && !strchr(v, FIND_BY))     /* and no album whose name begins so */
#define FIND_TERMS 16
typedef struct { uint8_t kind; bool other; char *text; } find_term_t;        /* text: NULL: divides. other: whatever has none of the values. FK_ADDED and FK_PLAYS never have any: they only order */
#define FIND_TYPED(kind) ((kind) == FK_TITLE || (kind) == FK_PATH)          /* any text; a title can't divide, and a path divides into folders */
#define FIND_IS_FOLDER(t) ((t)->kind == FK_PATH && (t)->text && *(t)->text == FIND_BY)
#define FIND_ORDERS(kind) ((kind) == FK_ADDED || (kind) == FK_PLAYS)

const char *finder_kind(find_kind_t k);                      /* "Instrument"; "Sound group" */
void finder_name(const find_term_t *t, char *out, size_t cap);       /* "Lonely | Sad or Calm", "Other", "by mood" */
void finder_says(const find_term_t *t, char *out, size_t cap);       /* what that means, in a sentence. "": nothing to say */
bool finder_copy(find_term_t *to, const find_term_t *t);     /* the text is its own then. false: no memory */
void finder_drop(find_term_t *t, int n);                     /* the texts */
bool finder_same(const find_term_t *a, const find_term_t *b);
/* As one text for lib/filters.h, which means the same on every device; and back: returns how many */
bool finder_write(const find_term_t *t, int n, char *out, size_t cap);
int  finder_read(const char *text, find_term_t out[FIND_TERMS]);

typedef struct finder finder_t;
finder_t *finder_open(const char *root);                     /* what is in the library now. NULL: no memory */
void      finder_close(finder_t *f);
uint32_t  finder_songs_all(const finder_t *f);
bool      finder_by_sound(find_kind_t k);                    /* what fits it is in the tables of lib/fits.h */
uint32_t  finder_heard(const finder_t *f);                   /* those of which it is known how they sound */
bool      finder_again(finder_t *f);                         /* something came: plays, or perhaps songs. true: it was only the former, and it goes on with its tables. false: open another one */
bool      finder_old(const finder_t *f);                     /* the tables are others now: open another one */
/* Asked now and then while something takes long. false: the answer isn't wanted any more; it is then as if there was nothing */
void      finder_on(finder_t *f, bool (*on)(void *ctx), void *ctx);

/* The songs that all terms with values let through, the best first; of one album all, in their order, those that don't fit with FIND_OUT.
 * malloc'd library ids */
#define FIND_OUT 0x80000000u
uint32_t *finder_songs(finder_t *f, const find_term_t *t, int n, uint32_t *count);

/* What `by` divides them into. song: one of them, that fits best. of: of an album, how many are on it, those too that don't fit; else 0. covers: of an artist, songs of different albums, LIB_NONE: no more */
typedef struct { find_term_t term; uint32_t song, songs, of, covers[4]; } find_head_t;
find_head_t *finder_heads(finder_t *f, const find_term_t *t, int n, find_kind_t by, uint32_t *count);
void         finder_heads_free(find_head_t *h, uint32_t count);
/* Some kinds have finer ones in them, as Bells in Percussion: may this heading, or one of this kind (without a text), be divided by its own kind once more?
 * And is it worth it: false if none of its songs is of a finer one. A folder is divided into the folders in it, a layer at a time */
bool         finder_finer(const find_term_t *t);
find_head_t *finder_inner(finder_t *f, const find_term_t *t, int n, uint32_t *count);       /* the finer kinds in the last term, and Other */
bool         finder_worth(const find_head_t *h, uint32_t count);
int          finder_under(finder_t *f, const find_head_t *h, uint32_t count, uint32_t song);      /* the first of them that it stands under. -1: none */

/* All songs in the order they stand in under all their headings, each once: for playing. An album that is among the values, and all of them if
 * the list is divided by album, come whole, with the songs that don't fit; not with only. t: the whole search */
/* A term with other and without a text stands for the finer kinds in the last one before it that has a text */
uint32_t *finder_order(finder_t *f, const find_term_t *t, int n, bool only, uint32_t *count);

/* What can be chosen of a kind, among what the terms let through: values as in a term. typed: words of the name, for artists, albums and titles; else NULL.
 * Of titles the TITLES_MOST that fit best, `song` being the one */
#define TITLES_MOST 100
typedef struct { char *value; uint32_t song, songs; } find_value_t;
find_value_t *finder_values(finder_t *f, const find_term_t *t, int n, find_kind_t of, const char *typed, uint32_t *count);
void          finder_values_free(find_value_t *v, uint32_t count);

/* The parts of a song, and which of them the terms ask for. asked: some term says something about parts */
typedef struct { songparts_part_t p; bool fits; } find_part_t;
find_part_t *finder_parts(finder_t *f, uint32_t song, const find_term_t *t, int n, int *count, bool *asked);
/* A, then A' and A'' where it comes back changed, then A3. up: what is raised, "" for most */
void finder_letter(const songparts_part_t *p, char letter[4], char up[4]);

/* What is heard in a song (t NULL), after its artists, each by itself, or in most songs of what the terms let through, the most common first: as terms with one value */
find_term_t *finder_about(finder_t *f, uint32_t song, const find_term_t *t, int n, uint32_t *count);

/* A song, or a part of it, as what others are to sound like. false: no memory */
bool finder_like(find_term_t *to, uint32_t song, int part);      /* part -1: all of it */
/* the songs that such a term is about and that nobody has listened to, at most so many: nothing can be compared with them */
const char *finder_format(uint8_t format);                    /* media_fmt_t: "MP3" */
const char *finder_path(const char *path, const char *root);            /* a file, as Path has it: from the folder with the music on */
bool finder_known(finder_t *f, uint32_t song);               /* it has been listened to */
bool finder_known_any(finder_t *f, const find_term_t *who);  /* one song at least of this artist or album has: something can be compared with it */
uint32_t finder_unheard(finder_t *f, const find_term_t *t, int n, uint32_t *id, uint32_t most);
bool finder_near(find_term_t *to, const find_term_t *who);       /* an artist or an album, from its own term */
