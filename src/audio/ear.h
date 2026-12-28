#pragma once
/*
 * Hears music in the room and tells which song of the library it is. It listens only after somebody has asked for it, with the ear button of the
 * library, while nothing plays. Such a song also goes into the history as "heard nearby" and counts like one played here, if one is kept.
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

/* The ear button. It ends when something plays or is recorded, when the deck goes to sleep, and by asking for its end; the iPhone app asks for
 * that when it goes to the background */
typedef enum { EAR_OFF, EAR_ON, EAR_NO_SOUND, EAR_NO_PRINTS } ear_now_t;      /* the last two: it was asked, but there is no microphone, or nothing to compare with */
void      ear_ask(bool on);
ear_now_t ear_asked(void);
/* How far the search is. false: there is nothing to search for yet, or nothing listens. files: so many are left to compare. 0: all were, and the
 * search goes on with what is heard next; sure: how far the song that fits best is on its way to be named, in percent */
bool      ear_left(uint32_t *files, int *sure);
