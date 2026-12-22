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
/* Takes songs off every playlist. paths: sorted, as playlist_paths gives them. Returns the number of playlists changed, -1 on an error. */
int      playlist_drop(const char *dir, char *const *paths, uint32_t n);
/* The files a playlist names, there or not, each once and sorted; relative ones are looked up from dir. file: its whole path.
 * Free with playlist_paths_free. */
uint32_t playlist_paths(const char *dir, const char *file, char ***out);
void     playlist_paths_free(char **paths, uint32_t n);
/* The tape itself, not its songs. 0 on success. */
int      playlist_delete(const char *dir, const char *name);
/* How many playlists other than `except` ("" = none) have any of these songs, and in *songs how many of the songs those have. */
uint32_t playlist_shared(const char *dir, const char *except, const uint32_t *ids, uint32_t n, uint32_t *songs);
/* Names a tape. A recorded one keeps its number ("Tape 07 Rehearsal"), so the recorder still finds it; name "" takes the
 * label off again. A mix gets just the name. Gives the new file name in *made. 0 on success. */
int      playlist_rename(const char *dir, const char *old, const char *name, playlist_t *made);
/* The label of a tape: what comes after "Tape 07 ", or all of it. */
const char *playlist_title(const char *name);
/* Saves as the next free "Mix NN" and gives its name. 0 on success. */
int      playlist_save_mix(const char *dir, const uint32_t *ids, uint32_t n, playlist_t *made);
