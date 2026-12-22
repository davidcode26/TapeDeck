#pragma once
/* The Bluetooth devices the deck knows, over the settings, to forget them; and the question about a new phone, over
 * whatever is shown. Call under the display lock. */
#include "app/app_events.h"
#include "lvgl.h"

void ui_devices_open(lv_obj_t *screen);
void ui_devices_refresh(void);
void ui_devices_ask(const td_peer_t *p);     /* NULL: the question is no longer one */
