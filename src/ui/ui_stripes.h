#pragma once
#include "lib/stripes.h"
#include "lvgl.h"

lv_obj_t *ui_stripes_create(lv_obj_t *parent, int x, int y, int w, int h);       /* red over orange */
void      ui_stripes_set(lv_obj_t *stripes, const stripes_t *s);                 /* NULL: the deck's own */
