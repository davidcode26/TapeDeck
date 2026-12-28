#pragma once
/* The song's words, in place of the cassette: the line being sung large, the next ones below it. */
#include "lib/lyrics.h"
#include "lvgl.h"

lv_obj_t *ui_lyrics_create(lv_obj_t *parent);      /* fills it */
void      ui_lyrics_set(lyrics_t *l);              /* takes what's in it; NULL: none */
bool      ui_lyrics_have(void);
bool      ui_lyrics_timed(void);
void      ui_lyrics_room(int high);                /* how much of it words without times may fill: a button may be below them */
void      ui_lyrics_at(uint32_t ms);               /* the spot being heard, many times a second */

/* The words of a song that is on in the room, in a window over whatever is shown, with the song's name above it. l as above; ms: that is where
 * in it the room is now. open: false changes only what is in it, if it is open */
void      ui_lyrics_window(lyrics_t *l, const char *title, const char *artist, uint32_t ms, bool open);
void      ui_lyrics_window_close(void);
bool      ui_lyrics_window_open(void);
