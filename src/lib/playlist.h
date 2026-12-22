#pragma once
/* Tapes: .m3u8 playlists in a folder, both recording sessions ("Tape 07") and mixes made on the
 * carousel ("Mix 03"). Paths inside are relative, so other players read them too. Portable C. */
#include <stdbool.h>
#include <stdint.h>

typedef struct { char name[64]; } playlist_t;                 /* file name without .m3u8 */

/* Names A–Z, malloc'd into *out. Returns how many. */
uint32_t playlist_list(const char *dir, playlist_t **out);
/* Library ids of the songs that still exist, malloc'd into *ids. Returns how many. */
uint32_t playlist_load(const char *dir, const char *name, uint32_t **ids);
/* Everywhere a song is listed under `from`, list it as `to`. Returns the number of playlists changed, -1 on an error. */
int      playlist_replace(const char *dir, const char *from, const char *to);
/* Saves as the next free "Mix NN" and gives its name. 0 on success. */
int      playlist_save_mix(const char *dir, const uint32_t *ids, uint32_t n, playlist_t *made);
