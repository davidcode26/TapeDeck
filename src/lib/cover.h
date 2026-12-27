#pragma once
/* A song's cover: the picture inside the file, else Song.jpg for Song.m4a, else cover.jpg or folder.jpg beside it if
 * all songs in that folder are of one album, else the one Windows Media Player keeps there for its album. Of a music server's song: what the server has, kept on the card once it has been got. */
#include "lib/library.h"
bool cover_load(const lib_track_t *t, uint8_t **img, size_t *len);      /* malloc'd JPEG/PNG bytes */
void cover_elsewhere(uint8_t *(*find)(const char *song, size_t *len));   /* where else to look: another device's (lib/extras) */
/* The same; COVER_LATER: a music server's song, and its picture has been asked for. TD_EVT_SERVER says when to try again. */
typedef enum { COVER_NONE, COVER_HERE, COVER_LATER } cover_t;
cover_t cover_find(const lib_track_t *t, uint8_t **img, size_t *len);
