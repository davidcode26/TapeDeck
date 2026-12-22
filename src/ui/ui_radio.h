#pragma once
/* The radio page, over the deck: a dial, the saved stations, and the directory to find more by country, state or
 * words. Tapping a station plays it and goes back to the deck. Call under the display lock. */
#include "lvgl.h"

void ui_radio_open(lv_obj_t *screen);
void ui_radio_close(void);
void ui_radio_refresh(void);                 /* the list, an answer or the station has changed */
