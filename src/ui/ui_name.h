#pragma once
/*
 * The label: a name and a place for one of our recordings, or a name for a tape. Quick picks and an on-screen
 * keyboard, over whatever screen it was opened from. Nothing asks for it. The same keyboard takes the password
 * of a Wi-Fi network. Call under the display lock.
 */
#include "lvgl.h"
#include <stdbool.h>
#include <stdint.h>

void ui_name_song(uint32_t id);              /* library id */
void ui_name_tape(const char *list);         /* file name of the tape, without .m3u8 */
void ui_name_wifi(const char *ssid);         /* the password for a network; NULL: its name as well, it hides that */
void ui_name_search(const char *text, void (*done)(const char *text));     /* for radio stations; done isn't called on CANCEL */
bool ui_name_open(void);
bool ui_name_can(uint32_t id);               /* a recording made here */
