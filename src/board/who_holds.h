#pragma once
/* Who holds the memory inside the chip, now and when least of it was free: by the task and the code that asked for it.
 * Only in a build with CONFIG_HEAP_USE_HOOKS; tools/headless/who_holds.py reads it and gives the code its names. */
#include <stddef.h>
typedef void (*who_say_t)(const char *line, void *arg);
void who_holds(who_say_t say, void *arg);        /* a line at a time */
void who_holds_again(void);                      /* the lowest point counts from now on */
