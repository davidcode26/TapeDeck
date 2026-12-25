#pragma once
/*
 * Who a song is and which file it is (docs/SYNC.md, 2). Portable C.
 *
 * Track ID: the same for the same song on every device, whatever its files are called and whatever their format. A UUID of
 * version 5 (RFC 9562), made of what the tags say and of the length rounded to 10 s. Songs just beside an edge of that are
 * put together by the library, which looks at the real lengths.
 * File ID: by chance, once, for one file on one device. 8 bytes: among a million files the chance of two alike is 1 in 37 million.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct { uint8_t b[16]; } song_id_t;
#define SONG_ID_TEXT 37                                      /* with the 0 at its end */
#define FILE_ID_TEXT 17

/* when: of the deck's own recordings that have no name yet, when they were made. Else "" */
void     song_id_of(song_id_t *id, const char *title, const char *artist, const char *album, const char *when, uint32_t ms);
void     song_id_random(song_id_t *id);
uint64_t file_id_random(void);                               /* never 0 */
void     song_id_text(const song_id_t *id, char out[SONG_ID_TEXT]);
bool     song_id_read(song_id_t *id, const char *text);      /* false: it isn't one */

/* Small letters without accents, a space for whatever else is between them. The track IDs are made with it: when it changes,
 * all of them do (test_song_id has some that must stay). */
void     text_plain(char *out, size_t cap, const char *in);
