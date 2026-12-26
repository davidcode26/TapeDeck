/*
 * What a song's path says about it, for songs whose tags don't: title, artist and track number from the file's name, album and
 * artist from the folders. The other names of the folder help: a number is a track number if they have one, too, and in a mix,
 * where each song is by somebody else, the folder's artist stays part of the album's name, or nobody would find it.
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define PN_TEXT 160
typedef struct {
    char     artist[PN_TEXT], album[PN_TEXT];     /* as the folders have it; "" = they don't say */
    char     tail[12], other[48];
    uint16_t files, numbered, same, first, pairs, tails;
    bool     mixed, group;                        /* group: the folder's own name ends in tail */
} path_folder_t;
typedef struct { char title[PN_TEXT], artist[PN_TEXT], album[PN_TEXT]; uint16_t track; } path_names_t;

void path_folder(path_folder_t *f, const char *dir);          /* below the library's folder, without slashes round it */
void path_folder_see(path_folder_t *f, const char *file);     /* each playable file in it, in any order, before path_names */
void path_names(const path_folder_t *f, const char *file, const char *title, path_names_t *out);      /* title: the tag's, or "" */
bool path_no_name(const char *s);                 /* what programs write into tags when they don't know: Unknown Album, Track 01 */
