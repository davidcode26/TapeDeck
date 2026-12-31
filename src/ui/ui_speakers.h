#pragma once
/* Finding a Bluetooth speaker: a tuning dial over the deck, with a station for each one that is there. It scans for as long as it is
 * open. Call under the display lock (ui.c takes it). */
#include "app/app_events.h"
#include "lvgl.h"

void ui_speakers_create(lv_obj_t *deck);            /* closed */
void ui_speakers_show(void);
void ui_speakers_on(lv_obj_t *screen);              /* over which screen it shows: the deck, or the library that asked for it */
bool ui_speakers_shown(void);
void ui_speakers_wipe(bool scanning);               /* none on it */
void ui_speakers_add(const td_peer_t *p);
void ui_speakers_scan(void);                        /* a scan has begun: it asks for them itself, TD_EVT_UI_SCAN */
void ui_speakers_scanned(void);
void ui_speakers_trouble(const char *why);          /* it can't look for any: said in place of "nothing on the dial" */
void ui_speakers_set(const char *name, bool connected);     /* the one played to, NULL: none. Once it is there the page closes */
