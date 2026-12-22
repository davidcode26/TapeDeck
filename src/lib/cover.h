#pragma once
/* A song's cover: the picture inside the file, else cover.jpg or folder.jpg beside it. */
#include "lib/library.h"
bool cover_load(const lib_track_t *t, uint8_t **img, size_t *len);      /* malloc'd JPEG/PNG bytes */
