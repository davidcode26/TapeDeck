#pragma once
/* The music server page, over the settings: the servers in the house, the albums and songs of the one in use, and copying
 * them to the card. Call under the display lock. */
#include "lvgl.h"

#ifndef TD_FEW_SETTINGS
void ui_server_open(lv_obj_t *screen);
#else
static inline void ui_server_open(lv_obj_t *screen) { (void)screen; }
#endif
#ifndef TD_FEW_SETTINGS
void ui_server_close(void);
#else
static inline void ui_server_close(void) { }
#endif
#ifndef TD_FEW_SETTINGS
void ui_server_refresh(void);                /* an answer has come, or something was copied */
#else
static inline void ui_server_refresh(void) { }
#endif
