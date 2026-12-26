#pragma once
/* What the deck can be asked for with app/need.h */
#include "app/need.h"

extern const need_kind_t need_song;           /* what: its id in the library. HERE: it can be played now: it is on the card, or its file has
                                               * been fetched from the Tape Deck that has it, or its music server is connected */
typedef enum { SONG_OURS, SONG_DECK, SONG_SERVER } song_from_t;
song_from_t need_song_from(uint32_t id);      /* where it would have to come from: to say what is missing */
