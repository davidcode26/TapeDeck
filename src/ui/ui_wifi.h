#pragma once
/* The Wi-Fi page, over the settings or the radio: on or off, the networks around, and those that are saved. While it is
 * open and the screen lit it holds the network. It closes by itself once the network the user picked is joined, or with
 * until_online any network: for a page that needs one. Call under the display lock. */
#include "lvgl.h"

#ifdef TD_NET                               /* the apps have no such page: nothing leads to it */
#define UI_WIFI false
#else
#define UI_WIFI true
#endif
void ui_wifi_open(lv_obj_t *screen, bool until_online);
const char *ui_wifi_plain(char out[33], const char *ssid);      /* a network's name, in letters that the screen's font has */
void ui_wifi_close(void);
void ui_wifi_changed(void);                  /* the network's state or list */
