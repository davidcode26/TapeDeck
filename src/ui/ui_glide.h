#pragma once
#include "lvgl.h"

/* Lists that are thrown coast, stop and bounce like an iPhone's, whatever the number of pictures a second. For all that scrolls by itself */
void ui_glide_start(lv_indev_t *touch);     /* once, after the display is there */
bool ui_glides(const lv_obj_t *list);       /* it coasts just now */
