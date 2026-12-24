#pragma once
/*
 * The built-in font only has ASCII (plus degree, bullet and icons), and draws a box for anything
 * else. These spell a string with what it has: "Björk" → "Bjork", "…" → "...". Letters with no
 * Latin spelling become "?". Only what's on screen changes: files and speakers keep the real text.
 */
#include "lvgl.h"

void ui_text(char *out, size_t n, const char *s);
const char *ui_clock(char *out, size_t n, uint32_t ms);    /* 3:07, 1:02:03, 12d 1:02:03 */
void ui_label(lv_obj_t *label, const char *s);        /* lv_label_set_text through ui_text; skips no-ops */
