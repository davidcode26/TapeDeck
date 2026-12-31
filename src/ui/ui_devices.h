#pragma once
/* TD_FEW_SETTINGS: on the boards only the question about a new phone is left (src/CMakeLists.txt) */
#include <string.h>
/* The Bluetooth devices the deck knows, over the settings, to forget them; and the question about a new phone, over
 * whatever is shown. Call under the display lock. */
#include "app/app_events.h"
#include "lvgl.h"

#ifndef TD_FEW_SETTINGS
void ui_devices_open(lv_obj_t *screen);
#else
static inline void ui_devices_open(lv_obj_t *screen) { (void)screen; }
#endif
#ifndef TD_FEW_SETTINGS
void ui_devices_refresh(void);
#else
static inline void ui_devices_refresh(void) {  }
#endif
void ui_devices_ask(const td_peer_t *p);     /* NULL: the question is no longer one */
/* where to play to: a list over the deck, `now` marked; tap beside it to leave. screen NULL: away with it */
#ifndef TD_FEW_SETTINGS
void ui_devices_source(lv_obj_t *screen);           /* the same for what is recorded, and to what */
#else
static inline void ui_devices_source(lv_obj_t *screen) { (void)screen; }
#endif
#ifndef TD_FEW_SETTINGS
void ui_devices_levels(lv_obj_t *screen);           /* AUTO and a fader for the microphone */
#else
static inline void ui_devices_levels(lv_obj_t *screen) { (void)screen; }
#endif
#ifndef TD_FEW_SETTINGS
void ui_devices_drop_refresh(void);                 /* a setting changed: shown in what is open of these */
#else
static inline void ui_devices_drop_refresh(void) {  }
#endif
#ifndef TD_FEW_SETTINGS
void ui_devices_pick(lv_obj_t *screen, const td_peer_t *p, int n, const char *now);
#else
static inline void ui_devices_pick(lv_obj_t *screen, const td_peer_t *p, int n, const char *now) { (void)screen; (void)p; (void)n; (void)now; }
#endif
