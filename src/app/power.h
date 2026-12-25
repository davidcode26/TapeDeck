#pragma once
/*
 * Making the battery last.
 *
 *   Always        The processor drops from 320 to 80 MHz whenever it has nothing to do.
 *   Screen dark   The display controller stops, not only its light: no more reading 45 MB/s from memory.
 *   Light sleep   On battery, dark, stopped, nobody needs it awake (awake.h, power_rule.h). Memory is kept, so
 *                 it carries on where it was. A touch wakes it, or the BOOT button.
 *   … and deeper  After a while (settings) the touch controller and the card are switched off as well.
 *                 Then only the BOOT button wakes it.
 *
 * There is no deep sleep: the board can't cut the power to its converters, power LED and USB socket, so it
 * would save little more than this, and waking would be a restart.
 *
 * While asleep the power task holds the display lock, and the card may be gone. The event loop, where
 * everything that can happen then arrives, goes about its work between power_enter() and power_leave().
 */
#include <stdbool.h>

void power_init(void);                  /* last at boot */
bool power_plugged(void);               /* not on battery, as far as it can tell */
bool power_enter(void);                 /* wakes the deck if need be, and then it stays awake. True: it was asleep */
void power_leave(void);
/* A task that works while nobody needs the deck: that keeps nobody awake. on: waits until the deck is awake; between the two the card
 * is there. power_rest: it is about to sleep, so close the files and be quick to say power_work(false). */
void power_work(bool on);
bool power_rest(void);
