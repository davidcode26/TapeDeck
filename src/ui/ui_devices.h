#pragma once
/* The Bluetooth devices the deck knows, over the settings, to forget them; and the question about a new phone, over
 * whatever is shown. Call under the display lock. */
#include "app/app_events.h"
#include "lvgl.h"

void ui_devices_open(lv_obj_t *screen);
void ui_devices_refresh(void);
void ui_devices_ask(const td_peer_t *p);     /* NULL: the question is no longer one */
/* where to play to: a list over the deck, `now` marked; tap beside it to leave. screen NULL: away with it */
void ui_devices_source(lv_obj_t *screen);           /* the same for what is recorded, and to what */
void ui_devices_levels(lv_obj_t *screen, int x);           /* AUTO and a fader for the microphone */
void ui_devices_drop_refresh(void);                 /* a setting changed: shown in what is open of these */
void ui_devices_pick(lv_obj_t *screen, int x, int y, const td_peer_t *p, int n, const char *now);
