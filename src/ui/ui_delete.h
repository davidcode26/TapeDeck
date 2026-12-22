#pragma once
/* The question before a song or a tape is deleted, over whatever is shown. Call under the display lock. */
#include <stdint.h>

void ui_delete_song(uint32_t id, void (*done)(uint32_t id));      /* done: after a yes, before the song is gone */
void ui_delete_tape(const char *name);
