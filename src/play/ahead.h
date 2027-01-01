#pragma once
/*
 * The file of the song that plays, read some seconds ahead by a task of its own: a stick that writes may say nothing for a second, and
 * the speaker has less than a tenth of one in hand. What it gives is an ordinary file (audiofiles/bigfile.h), only to be read.
 */
#include "audiofiles/bigfile.h"

bf_t *ahead_open(const char *path);          /* NULL: it can't be opened. With no memory for it, the file as it is */
/* One that is still coming (decks_early): have says how much of it is there, any number of times and at once; AHEAD_LOST: no more will come.
 * ahead_more: there is more now. Reading what hasn't come waits for it. NULL: no memory, and ctx is closed */
#define AHEAD_LOST UINT64_MAX
bf_t    *ahead_early(const bf_source_t *of, void *ctx, uint64_t (*have)(void *ctx));
void     ahead_more(void);
uint64_t ahead_at(void);                     /* in the last of those that was opened: how far it has been read */
