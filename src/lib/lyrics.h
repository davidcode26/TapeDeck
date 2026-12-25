#pragma once
/*
 * Timed lyrics: an .lrc file next to the song, with the same name ("03 Song.opus" and "03 Song.lrc"), or else
 * the lyrics in the song's own tags (audiofiles/media_read).
 * Reads [mm:ss.xx] stamps (several to a line too), [offset:ms], and the <mm:ss.xx> some files have before each word. A file without stamps is shown as plain text. Portable C.
 */
#include <stdbool.h>
#include <stdint.h>

typedef struct { uint32_t ms, at; } lyric_word_t;         /* at: where in the text it begins, in bytes */
typedef struct { uint32_t ms; const char *text; const lyric_word_t *word; uint32_t words; } lyric_t;     /* words 0: only the line is timed */
typedef struct {
    bool     timed;
    uint32_t n;
    lyric_t *line;                  /* in time order; text "" is a pause */
    char    *mem;
    lyric_word_t *word;
} lyrics_t;

bool     lyrics_parse(char *text, lyrics_t *out);        /* takes text (malloc), zero-terminated */
bool     lyrics_stamped(const char *text);               /* has it time stamps lyrics_parse can read? */
bool     lyrics_beside(const char *song_path);           /* is there an .lrc file? */
bool     lyrics_load(const char *song_path, lyrics_t *out);    /* false: there are none */
#define LYRICS_MOST (256 * 1024)                         /* bytes of an .lrc file */
char    *lyrics_text(const char *song_path);             /* the same as they are written; malloc'd, NULL: none */
void     lyrics_elsewhere(char *(*find)(const char *song_path));      /* where else to look: another device's (lib/extras) */
void     lyrics_free(lyrics_t *l);
int32_t  lyrics_at(const lyrics_t *l, uint32_t ms);      /* the line being sung; -1 before the first */
uint32_t lyrics_sung(const lyric_t *l, uint32_t ms);     /* how much of its text has begun, in bytes: all of it without word times */
