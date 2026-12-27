#pragma once
/* What plays next: a line in the deck's display window, and the whole tape on a card in place of the
 * cassette, in the order it plays: the songs before this one, this one, and those to come. Tapping the line opens and closes the card; tapping a song goes to it. */
#include "lvgl.h"

void ui_next_create(lv_obj_t *window, int y, int w, lv_obj_t *bay, int card_w, int card_h);
void ui_next_show(bool playing, bool line);      /* not playing: the card closes. line: there is room for it */
void ui_next_poll(void);                         /* a few times a second */
void ui_next_changed(void);                      /* songs came or went */
