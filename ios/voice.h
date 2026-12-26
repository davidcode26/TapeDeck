#pragma once
/* For Voice.swift: playing without the app on the screen. */
#include <stdbool.h>
#include <stddef.h>
/* Starts the deck if it isn't running and plays: words: an artist, an album, a tape or a song; "": on with what was heard last.
 * Waits until it plays. false: why not, in `why`. Not on the main thread */
bool ios_play(const char *words, char *why, size_t n);

/* What the library has, for Siri to choose from. Each is a line in out: kind, id, title, artist, album, with tabs between */
#include <stdint.h>
#define VOICE_DECK "*"          /* a tape of this id, for "play something": the 100 songs played most, shuffled; none played yet: the PLAY key */
enum { VOICE_ARTIST, VOICE_ALBUM, VOICE_SONG, VOICE_TAPE, VOICE_STATION };       /* a station: one of the saved ones, by its name */
uint32_t ios_find(const char *words, char *out, size_t cap);         /* what has these words; how many lines. cap: 1200 for each at least */
bool ios_item(int kind, const char *id, char *out, size_t cap);      /* one of them by its id; false: it isn't there any more */
/* Plays it: an artist's albums one after another, an album or a tape from its first song, a song and on from it. shuffle: or as the deck's key says */
bool ios_play_item(int kind, const char *id, bool shuffle, char *why, size_t n);
void ios_voice_said(const char *what);                                  /* a line in the log */
char *ios_list(int kind);                                               /* all artists, albums or tapes, as ios_find's lines; free() it */
void ios_voice_index(void);                                             /* Voice.swift: they go into the phone's index, if they changed */
/* "Play it next", "add it": one more on the mix, which goes on after what plays. false: why says why not */
bool ios_add_item(int kind, const char *id, char *why, size_t n);
/* The deck's keys, by voice. REC: from the microphones, at once: without the wait in which the level is set. false: why says why not */
enum { VOICE_REC, VOICE_NEXT, VOICE_PREV, VOICE_STOP };
bool ios_key(int what, char *why, size_t n);
uint32_t ios_voice_songs(void);
/* What plays, or what is heard in the room, as a sentence */
void ios_now(char *out, size_t cap);
/* The song, or all of an artist's or an album's, goes to the end of a tape. tape: its id, or VOICE_NEW and a name: then one of that name
 * is made, if there is none. said: what was done, to say */
#define VOICE_NEW "new:"
bool ios_tape_add(int kind, const char *id, const char *tape, char *said, size_t n);
/* The cover of a song, or of an album's first song, as its file or its folder has it: a JPEG or a PNG, to free(). false: it has none */
bool ios_voice_cover(int kind, const char *id, uint8_t **img, size_t *len);
