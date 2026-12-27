#pragma once
/*
 * Folders and files with some text in their name, while it is still being typed. A task of its own goes round and round through the paths of the library
 * and always looks for what is typed at that moment. It keeps few, no more than somebody reads: when the text changes, those that don't fit it any
 * more go, and it goes on from where it is until it has found others for their places or was once around. Then it sleeps.
 *
 *   "comp"            Music/Compilations, once, however many songs are in it
 *   "compilations/"   what is in that folder: Music/Compilations/Summer
 *
 * A folder pushes out a file. For the screen's task.
 */
#include "lib/library.h"
#include <stdbool.h>
#include <stdint.h>

#define PATH_LOOKS 40
typedef struct { bool folder; char path[LIB_PATH_MAX]; } path_look_t;       /* as search_path_own has it, without a / after it */

/* This is typed now. root: the TapeDeck folder. "" or NULL: nothing is, and it stops. false: no memory */
bool path_look(const char *root, const char *typed);
/* What there is: folders first, by name. *seen: 0 to begin with, then as it was left. -1: nothing new since. *done: it was all around, or has enough */
int  path_look_have(path_look_t out[PATH_LOOKS], uint32_t *seen, bool *done);
