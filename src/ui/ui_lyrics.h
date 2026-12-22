#pragma once
/* The song's words, in place of the cassette: the line being sung large, the next ones below it. */
#include "lib/lyrics.h"
#include "lvgl.h"

lv_obj_t *ui_lyrics_create(lv_obj_t *parent);      /* fills it */
void      ui_lyrics_set(lyrics_t *l);              /* takes what's in it; NULL: none */
bool      ui_lyrics_have(void);
bool      ui_lyrics_timed(void);
void      ui_lyrics_room(int below);               /* what words without times leave free for a button */
void      ui_lyrics_at(uint32_t ms);               /* the spot being heard, many times a second */
