#pragma once
/* TD_NO_RADIO: no page of stations on the boards (src/CMakeLists.txt); TD_RADIO_FIND: they are on the search screen instead */
#if defined(TD_NO_RADIO) || defined(TD_RADIO_FIND)
#define TD_NO_RADIO_PAGE
#endif
#include <string.h>
/* The radio page, over the deck: a dial, the saved stations, and the directory to find more by country, state or
 * words. Tapping a station plays it and goes back to the deck. Call under the display lock. */
#include "lvgl.h"

#ifndef TD_NO_RADIO_PAGE
void ui_radio_open(lv_obj_t *screen);
#else
static inline void ui_radio_open(lv_obj_t *screen) { (void)screen; }
#endif
#ifndef TD_NO_RADIO_PAGE
void ui_radio_close(void);
#else
static inline void ui_radio_close(void) {  }
#endif
#ifndef TD_NO_RADIO_PAGE
void ui_radio_refresh(void);                 /* the list, an answer or the station has changed */
#else
static inline void ui_radio_refresh(void) {  }
#endif
