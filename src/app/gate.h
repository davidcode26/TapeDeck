#pragma once
/* The way into the card's file system, shut for good when the card is gone: a memory stick that was pulled, or that answers nothing any more.
 *
 * FatFs takes the volume's lock at the start of each step, and only then touches the disk. What the disk is made of can't be taken away while
 * somebody is in there, and nobody may come in afterwards. So the lock stays, and nobody gets it any more: each step ends with an error, as
 * if the card had no time. It doesn't open again; with another card the deck starts anew. Portable C, for any number of tasks. */
#include <stdbool.h>

typedef struct { int (*take)(int vol); void (*give)(int vol); } gate_lock_t;       /* FatFs's own; take gives up after a while */

int  gate_take(const gate_lock_t *l, int vol);               /* in place of take. 0: shut, or no time */
/* From now on nobody gets in, and it waits until whoever is in there is out: then true. tries: how often take may give up before that */
bool gate_shut(const gate_lock_t *l, int vol, int tries);
