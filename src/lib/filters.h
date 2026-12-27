#pragma once
/*
 * Sets of filters that were saved for the search ("Soundtrack" and "Bells"), the same on all devices of a group (docs/SYNC.md, 4).
 *
 * A set has no name and no ID: it is what is in it. Saving it, and taking it away again, each add a line to Sync/<device>/filters.tsv:
 *
 *   <UTC in s>  + or -  the set
 *
 * Of all devices' lines about a set the latest counts; of two of the same second the "-" does. So nothing can conflict. The set is a text
 * for whoever shows it; it means the same on every device if the songs in it are given by their track IDs. Portable C, for one task.
 */
#include <stdbool.h>
#include <stdint.h>

#define FILTERS_TEXT 700                                       /* one set, with the 0 */

void     filters_init(const char *root);                       /* the TapeDeck folder */
bool     filters_save(const char *set);                        /* false: not a text for a line, or the card can't be written to */
bool     filters_drop(const char *set);
/* All that are saved, the last one first; free() it. *n: how many. NULL: no memory */
char   (*filters_all(int *n))[FILTERS_TEXT];
uint32_t filters_own(void);                                    /* changes when something is written here */
