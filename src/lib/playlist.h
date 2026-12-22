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
/* Songs of a music server on it, each once (LIB_SERVED paths, sorted), whether they are in the library now or not. Free with playlist_paths_free. */
uint32_t playlist_served(const char *dir, const char *name, char ***paths);
/* Everywhere a song is listed under `from`, list it as `to`. Returns the number of playlists changed, -1 on an error. */
int      playlist_replace(const char *dir, const char *from, const char *to);
/* A served song is listed as its path, a "#", and 8 digits for the server (library_served_by). Those digits only tell what a cleanup may touch:
 * the song is looked for by its path. All of the listed songs of a tape that are of that server, one after the other; text: "Artist - Title", or "". */
void     playlist_of_server(const char *dir, const char *name, uint32_t server, void (*one)(void *ctx, const char *line, const char *path, const char *text), void *ctx);
/* In one go, on every playlist: these lines, as playlist_of_server gives them, become `to`; NULL: they go. e: sorted by `line` (strcmp).
 * Returns the number of playlists changed, -1 on an error. */
typedef struct { char *line, *to; } playlist_edit_t;
int      playlist_edit(const char *dir, const playlist_edit_t *e, uint32_t n);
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
/* Saves as the next free "Mix NN" and gives its name. A server's songs are saved also while it isn't connected. 0 on success. */
int      playlist_save_mix(const char *dir, const uint32_t *ids, uint32_t n, playlist_t *made);
