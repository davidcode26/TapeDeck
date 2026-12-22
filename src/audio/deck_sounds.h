#pragma once
/*
 * Mechanical deck sounds on the board's own speaker (ES8389 + NS4150B), synthesized at
 * boot so there are no sample files: the clunk of a piano key, a light click, the
 * capstan motor winding, and the auto-stop thunk at the end of the tape. Volume follows
 * Settings › Deck sounds (off / low / high). Playback never blocks the caller.
 */
#include "esp_err.h"

typedef enum { SND_CLUNK, SND_CLICK, SND_WHIRR, SND_AUTOSTOP, SND_COUNT } deck_sound_t;

esp_err_t deck_sounds_init(void);
/* The microphones need the codec: true = stop using it and drop sounds until false. */
bool deck_sounds_hold(bool hold);
void      deck_sound(deck_sound_t s);
