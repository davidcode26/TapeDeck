#pragma once
/* What plays next: a line in the deck's display window, and the songs to come on a card in place of
 * the cassette. Tapping the line opens and closes the card; tapping a song goes to it. */
#include "lvgl.h"

void ui_next_create(lv_obj_t *window, int y, lv_obj_t *bay);
void ui_next_show(bool playing, bool line);      /* not playing: the card closes. line: there is room for it */
void ui_next_poll(void);                         /* a few times a second */
void ui_next_changed(void);                      /* songs came or went */
