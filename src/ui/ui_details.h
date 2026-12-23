#pragma once
/*
 * What a song's file says: its tags, and the kind of sound. A note over whatever is shown, opened by an i in a circle.
 * It opens with what the library knows; the file is read on another task (TD_EVT_UI_DETAILS) and ui_details_read() in ui.h fills in the rest.
 * Call under the display lock.
 */
#include "lvgl.h"
#include <stdbool.h>
#include <stdint.h>

void      ui_details_open(uint32_t id);              /* library id */
bool      ui_details_shown(void);
void      ui_details_cover(void);                    /* there may be a cover now */
lv_obj_t *ui_details_button(lv_obj_t *p, int x, int y, int w, int h, lv_color_t c, lv_event_cb_t cb, void *arg);     /* the i in its circle; cb NULL: only drawn */
