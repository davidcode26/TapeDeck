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

/* A second place for them, on the search screen: what is being sung in few lines. set: l as above; NULL: those that ui_lyrics_set got, without a copy.
 * Whether there are any */
void      ui_lyrics_panel_create(lv_obj_t *parent);
bool      ui_lyrics_panel_set(lyrics_t *l);
void      ui_lyrics_panel_at(uint32_t ms);
