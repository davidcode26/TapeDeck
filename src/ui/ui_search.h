#pragma once
/* What the library's lists are to show only: a blank for each of a song's names, and one keyboard for the blank that was tapped.
 * A song has to have what every filled blank says. Nothing is looked for while one types. Call under the display lock. */
#include "lib/pick.h"
#include "lvgl.h"

#define SEARCH_FIELDS 6
#define SEARCH_WORDS  40
pick_by_t   ui_search_by(int i);             /* what blank i looks at */
const char *ui_search_name(int i);           /* "Artist" */

/* words: those of the last time, or NULL. done: with what the blanks say ("" for an empty one), at least one of them filled; not when
 * one goes back */
void ui_search_open(lv_obj_t *screen, const char (*words)[SEARCH_WORDS], void (*done)(const char (*words)[SEARCH_WORDS]));
void ui_search_close(void);
