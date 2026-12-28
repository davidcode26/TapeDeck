#pragma once
/*
 * How often each song was played, and when last, without reading years of history at every start. A table (streamdb/flow.h) beside the
 * history keeps the sums and how far each of its files has been read:
 *
 *     plays.tbl ───────────────────┐
 *     new lines of the history ─ sort ─ merge ─ sum ─ tee ─ merge ─ sum ─ to the library
 *                                                 │      │
 *                                   new plays.tbl ┘      └─ sort ─ lines without a date
 *
 * How far each file was read, and whether the table can still be trusted, is kept by flow_logs. The text files stay what counts. The table is made anew from them when it is missing, damaged, or when one of them was
 * shortened, changed or deleted. Lines without a date aren't kept in it, since they move once the clock is set. Portable C.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* path: a full one; track, artist, title: "" if not known */
typedef void (*plays_fn)(const char *path, const char *track, const char *artist, const char *title, uint32_t order, uint32_t times);

void plays_init(const char *root);          /* the TapeDeck folder */
/* Every song of the history once (more than once if its tags, ID or place changed). begin: called before the first, and again if it has to
 * start over because the table turns out to be damaged. false: it couldn't; history_played_all still can. */
bool plays_all(void (*begin)(void), plays_fn fn);
void plays_forget(void);                    /* the history was erased */

typedef struct { uint32_t rows, lines, files; bool anew, written; } plays_info_t;
void plays_last(plays_info_t *out);         /* of the last plays_all: songs, new lines, files with new lines */
