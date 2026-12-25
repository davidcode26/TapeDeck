#pragma once
/*
 * Makes the prints (lib/prints.h) of the songs on the card, one after another, whenever the workbench has nothing to do, and finds out
 * which files are copies of one recording (print_same). Those become one song of the library: they share its track ID and its plays,
 * and the best of them is played. No file is changed or deleted, and every one stays on its album.
 * For the workbench's task only, but for printer_count.
 */
#include <stdbool.h>
#include <stdint.h>

/* One song, or a part of the way to the next. on: asked every 20 ms or so of sound; false: leave it, it is begun again later.
 * Returns false when there is nothing to do now: ask again in a while, songs may have come. */
bool printer_work(bool (*on)(void *ctx), void *ctx);
/* Any task. How many of the songs are done, those of which no print could be made as well. false: that isn't known yet */
bool printer_count(uint32_t *done, uint32_t *all);
