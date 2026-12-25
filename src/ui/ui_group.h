#pragma once
/* The page of the Tape Deck group, over the settings: start one, join one with its code, who is there. Call under the display lock. */
#include "lvgl.h"

void ui_group_open(lv_obj_t *screen);
void ui_group_changed(void);
const char *ui_group_line(void);             /* for the settings: "Off", "2 others here" */
