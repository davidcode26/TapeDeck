#pragma once
/*
 * The search screen: filters, what they divide the songs into, songs, and the parts of a song (lib/finder.h). The list has no end that one
 * has to ask for: only the rows in view exist, and what is under a heading is looked up when it comes near.
 * Everything is called under the display lock.
 */
#include "lvgl.h"
#include <stdbool.h>
#include <stdint.h>

lv_obj_t *ui_find_create(void);
void      ui_find_open(void);                        /* just before the screen shows */
void      ui_find_now(const char *title, const char *artist, uint32_t id);     /* what plays; title NULL: nothing. id LIB_NONE: not a song of the library */
void      ui_find_playing(bool on);                  /* or paused */
void      ui_find_pos(uint32_t ms);
void      ui_find_modes(void);                       /* shuffle or repeat has changed */
void      ui_find_keys(void);                  /* UI_UP_KEYS has changed */
void      ui_find_library_changed(void);
void      ui_find_progress(const char *msg, void (*stop)(void));         /* a line above the player that stays. NULL: gone */
void      ui_find_note(const char *msg);             /* over the player for some seconds */
