#pragma once
/* The inputs of a USB microphone or interface: a strip each with a meter, a fader and a button that says
 * whether it is recorded. Everything is called under the display lock (ui.c takes it). */
#include "lvgl.h"

lv_obj_t *ui_inputs_create(void);
void      ui_inputs_open(void);
void      ui_inputs_refresh(void);
void      ui_inputs_pause(bool dark);            /* no meters while nobody can see them */
