#pragma once
/*
 * Finds out which files of this device are copies of one recording: by their slices (lib/slicebook.h), laid on each other (audioprints/slices.h, slices_same).
 * Those become one song of the library: they share its track ID and its plays, and the best of them is played. No file is changed or deleted, and every one
 * stays on its album. Each song is compared once, with those that were before it; that this was done, and of which file it is a copy, is in
 * TapeDeck/Tables/twins.tbl (lib/book.h). Songs without slices wait for them. Not on the boards (TD_NO_PRINTS).
 * For the workbench's task only, but for twins_count.
 */
#include <stdbool.h>
#include <stdint.h>

/* Some songs. on: may it go on? Returns false when there is nothing to do now: ask again in a while, songs or slices may have come */
bool twins_work(bool (*on)(void *ctx), void *ctx);
/* Any task. How many of the songs were looked at. false: that isn't known yet, or none are here */
bool twins_count(uint32_t *done, uint32_t *all);
void twins_rest(void);                                       /* before the deck sleeps */
