#pragma once
/* The inputs of a USB microphone or interface: a strip each with a meter, a fader and a button that says
 * whether it is recorded. Everything is called under the display lock (ui.c takes it). */
#include "lvgl.h"

#ifndef TD_NO_DECK
lv_obj_t *ui_inputs_create(void);
#else
static inline lv_obj_t *ui_inputs_create(void) { return lv_obj_create(NULL); }
#endif
#ifndef TD_NO_DECK
void      ui_inputs_open(void);
#else
static inline void      ui_inputs_open(void) { }
#endif
#ifndef TD_NO_DECK
void      ui_inputs_refresh(void);
#else
static inline void      ui_inputs_refresh(void) { }
#endif
#ifndef TD_NO_DECK
void      ui_inputs_pause(bool dark);            /* no meters while nobody can see them */
#else
static inline void      ui_inputs_pause(bool dark) { (void)dark; }
#endif
