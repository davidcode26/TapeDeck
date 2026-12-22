#pragma once
/*
 * The label: a name and a place for one of our recordings, or a name for a tape. Quick picks and an on-screen
 * keyboard, over whatever screen it was opened from. Nothing asks for it. Call under the display lock.
 */
#include "lvgl.h"
#include <stdbool.h>
#include <stdint.h>

void ui_name_song(uint32_t id);              /* library id */
void ui_name_tape(const char *list);         /* file name of the tape, without .m3u8 */
bool ui_name_can(uint32_t id);               /* a recording made here */
