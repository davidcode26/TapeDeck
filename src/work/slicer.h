#pragma once
/*
 * Makes the slices (lib/slicebook.h) of the songs on the card, in both widths, whenever the workbench has nothing to do; on a phone or a computer several songs at
 * once, on as many cores. Only of songs that were listened to before (work/listener.h), or where nothing listens: a new song's are made while it is.
 * The boards make none (TD_NO_PRINTS): they get them from the apps of their group (work/borrowed.h, server/decks.h).
 * For the workbench's task only, but for the two that count.
 */
#include <stdbool.h>
#include <stdint.h>

bool slicer_work(bool (*on)(void *ctx), void *ctx);          /* one song or several, or a part of the way there. on: asked every 20 ms or so; false: leave it, it is begun again later. Returns false when there is nothing to do now */
bool slicer_count(uint32_t *done, uint32_t *all);            /* any task. false: there are no songs, or none are made here */
/* Any task. Since the start: songs made, the ms that took by the clock, and of the work the percent that went to reading and decoding,
 * to bringing the sound to 8 kHz, and to the slices. false: none was made yet */
bool slicer_speed(uint32_t *songs, uint32_t *ms, int percent[4]);      /* percent[3]: how many songs at once, the last time */
