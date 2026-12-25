#pragma once
/*
 * The tapes of a group, the same on all of its devices (docs/SYNC.md, 4). The exchange itself is net/share.
 *
 * A tape is an .m3u8 file. Two kinds of comments in it, which other players skip, say which tape it is and in which version, and which
 * song each line is. Nobody has to report a change: tapes_look compares the files with that. Every version of a tape is written down once,
 * whole, in Sync/<device>/tapes.tsv, with the version it was made from, and so is every deletion:
 *
 *   tape  ID  version  made from  time  how many songs  "07" if recorded  on which device  sum of the songs  name
 *   song  track ID  seconds  "Artist - Title"             (so many of them)
 *   gone  ID  version  made from  time
 *   kept  ID  version                                     this one lost against a later one, and has been dealt with
 *
 * From all devices' files each works out the same tapes. The latest version wins. One that was made without knowing of it becomes a tape of
 * its own, "Road Trip (iPhone)", if there are songs to be lost; a new name and new songs go together. A change beats a deletion.
 * What the files don't explain is left alone. Portable C.
 */
#include <stdbool.h>
#include <stdint.h>

void     tapes_init(const char *root, const char *dir);    /* the TapeDeck folder, and the one the tapes are in; after the library */
/* Writes down what has changed here, and puts here what has changed elsewhere. For one task only, and slow; quick if nothing has changed.
 * recording: recorded tapes are left alone for now. true: other tapes are here than before */
bool     tapes_look(bool recording);
uint32_t tapes_own(void);                                  /* changes with everything written down */
