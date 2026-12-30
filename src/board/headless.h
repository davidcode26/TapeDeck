#pragma once
/*
 * A deck without display and touch (TD_HEADLESS): LVGL draws the screen into memory, and the board's console is where a
 * finger comes from and where a picture of the screen goes. tools/headless/deck.py is the other end.
 *
 * Lines the console takes (x, y: as in the picture, 800x480, or 480x800 while the screen is upright):
 *   size                       -> TD SIZE <w> <h>
 *   tap <x> <y> [ms]           a finger down there for so long (80 ms), then up
 *   down <x> <y> | move <x> <y> | up
 *   swipe <x1> <y1> <x2> <y2> [ms]      down, along the line in so long (300 ms), up
 *   key <name> [long]          a button of the case: rec play stop pause split rew ff vol+ vol- mode toggle
 *   shot                       -> TD SHOT <w> <h>, then lines "TD:<base64>", then TD END <bytes> <crc32>
 * Each is answered with "TD OK ..." or "TD ERR ...". The picture's bytes are runs of three: how many pixels less one,
 * then the pixel (RGB565, low byte first); the CRC is that of the bytes before base64, as zlib counts it.
 * Lines of the log may come between the picture's lines, never inside one.
 */
#include <stdbool.h>
#include "esp_err.h"

esp_err_t headless_start(void);                 /* LVGL in its own task, the display in memory, the finger, and the console's task */
void      headless_turn(bool upright);          /* with the display lock: 480x800 from now on, or 800x480 again */
