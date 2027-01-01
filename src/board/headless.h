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
 *   wifi <name><tab><password> switches the Wi-Fi on and joins that network; the deck keeps it. A space will do if the name has none
 *   forget <name>              a saved network is no longer known
 *   ip                         where the deck is on the network
 *   codec                      how loud what goes to the speaker was, and what the codec and the amplifier are set to
 * Each is answered with "TD OK ..." or "TD ERR ...". The picture's bytes are runs of three: how many pixels less one,
 * then the pixel (RGB565, low byte first); the CRC is that of the bytes before base64, as zlib counts it.
 * Lines of the log may come between the picture's lines, never inside one.
 */
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

esp_err_t headless_start(void);                 /* LVGL in its own task, the display in memory, the finger, and the console's task */
/* After net_init: the same over the Wi-Fi. http://tapedeck.local/ (Bonjour) or http://<the deck's address>/ shows the screen, and a click
 * or a drag on it is a finger */
void      headless_web_start(void);
bool      headless_busy(void);                   /* a browser is sending songs, or saving some */
/* The browser whose finger was on the screen last saves these songs (malloc'd ids of the library; taken over), those that are files here:
 * one as it is, or all as name.zip. In LVGL's task */
void      headless_give(uint32_t *ids, uint32_t n, bool zip, const char *name);
void      headless_turn(bool upright);          /* with the display lock: 480x800 from now on, or 800x480 again */
