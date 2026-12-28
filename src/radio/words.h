#pragma once
/*
 * Finds a song's timed lyrics on the internet when the user asks for them (lyrics_find.h), and puts them next to the
 * song as an .lrc file. One that is there already is never touched. A task of its own does it; what the server is told is the
 * song's title, artist and length. TD_EVT_WORDS says when it is over.
 */
#include "musicweb/lyrics_find.h"

typedef enum { WORDS_IDLE, WORDS_BUSY, WORDS_FOUND, WORDS_NOT_SAVED, WORDS_NONE, WORDS_NO_WIFI, WORDS_FAILED } words_state_t;   /* NOT_SAVED: found, though */

/* on_card: path is a file, else a music server's song, whose words are only shown. A newer question replaces an older one.
 * wait: without a network it isn't over, but goes on as soon as there is one, until words_no_wait() */
void          words_find(const char *path, bool on_card, const lf_song_t *s, bool wait);
void          words_no_wait(void);
bool          words_busy(const char *path);
/* What became of it, once: IDLE when there is nothing new. text: malloc'd if found, for lyrics_parse */
words_state_t words_take(char *path, size_t cap, char **text);
