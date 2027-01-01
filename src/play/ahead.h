#pragma once
/*
 * The file of the song that plays, read some seconds ahead by a task of its own: a stick that writes may say nothing for a second, and
 * the speaker has less than a tenth of one in hand. What it gives is an ordinary file (audiofiles/bigfile.h), only to be read.
 */
#include "audiofiles/bigfile.h"

bf_t *ahead_open(const char *path);          /* NULL: it can't be opened. With no memory for it, the file as it is */
