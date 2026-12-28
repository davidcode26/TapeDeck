#pragma once
/*
 * Timed lyrics from lrclib.net, a free collection anybody can ask: the addresses to ask, and which of its answers is this
 * song. Asked first for exactly this song, then for songs like it; there the names have to agree, and always the
 * length, because words timed for another recording are worse than none. Of two that fit, the one timed word by word.
 * Portable C, host-tested.
 */
#include "webtext/webtext.h"

#define LF_TEXT (64 * 1024)                 /* longer ones aren't lyrics */
#define LF_ASKS 2

typedef struct { char title[128], artist[128]; uint32_t ms; } lf_song_t;       /* ms 0: not known */

int lf_url(char *out, size_t cap, const lf_song_t *s, int ask);                 /* its length; 0: can't be asked like that */

typedef struct {
    web_json_t j;
    lf_song_t want, now;
    int       ask;
    bool      timed, by_word;               /* the one being read */
    bool      found_by_word;
    uint32_t  songs, named, near;           /* of the answers: how many; with the names of this one; and of those timed, how far off the nearest length is, or UINT32_MAX */
    uint32_t  best;                         /* how far off it is; UINT32_MAX: there is none */
    char      val[LF_TEXT], text[LF_TEXT], words[LF_TEXT], found[LF_TEXT];
} lf_t;                                     /* large: in PSRAM */

void        lf_begin(lf_t *f, const lf_song_t *s, int ask);
bool        lf_feed(lf_t *f, const char *p, size_t n);                           /* false: that is no JSON */
const char *lf_found(const lf_t *f);                                             /* an .lrc file's text, or NULL */
bool        lf_by_word(const lf_t *f);                                           /* and it has the words' times */
bool        lf_words(char *out, size_t cap, const char *yaml);                   /* a "Lyricsfile" as .lrc with <mm:ss.xx>; false: it has no words' times */
/* the same names, however they are written; for art_find.c too */
void        lf_core(char *out, size_t cap, const char *in);                      /* without "(feat. …)", "[Remastered]" and the like */
bool        lf_same(const char *a, const char *b, bool whole);                   /* whole: with those */
bool        lf_same_artist(const char *a, const char *b);
bool        lf_add(char *out, size_t cap, size_t *n, const char *what, const char *name, bool cut);      /* to an address, coded */
bool        lf_path(char *out, size_t cap, const char *song, const char *ext);   /* "Song.opus" -> "Song" ext */
