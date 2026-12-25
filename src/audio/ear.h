#pragma once
/*
 * Hears music in the room and counts it. While the deck stands idle and this is switched on, its microphones listen; when they hear
 * a song of the library, playing from anything, it goes into the history as "heard nearby" and counts like one played here.
 *
 *     microphones ─ tones (audioprints/tones.h), 8 values a second ─▶ this task: search (audioprints/print.h) in the prints on the card (lib/prints.h)
 *                                                             found: whether it goes on like that song, value by value
 *                                                             over:  history_nearby, if 30 s were heard or half of a short song
 *
 * No sound is kept, not even for a moment longer than the tones need. Anything else that wants the microphones or the speaker gets
 * them at once. While it listens, the deck's own sounds are silent.
 */
#include <stdbool.h>
#include <stdint.h>


bool ear_init(void);                        /* after the card, the settings and mic: the task. false: no memory */
bool ear_listening(void);                   /* the microphones are on for this */
