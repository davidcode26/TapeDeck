#pragma once
/*
 * What the songs sound like, song by song (songparts/record.h), the same on all devices of a group (docs/SYNC.md, 4): each song is listened to
 * once, by a device that has the model for it, and the others take over what it found.
 *
 * A device only adds to a file of its own, Sync/<device>/sounds.bin, and reads those of all. About 1.2 KB a song. A song is known by its file ID
 * and its length, as in lib/prints.h; of several records the latest counts. For one task. Where each record is takes 24 bytes a song, only while it is open.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool     sounds_open(const char *root);                      /* the TapeDeck folder; again if it is open. false: no memory */
void     sounds_close(void);
uint32_t sounds_count(void);
/* That model has listened to it. *none: and there was nothing to be heard, or it can't be read */
bool     sounds_has(uint64_t file, uint32_t ms, uint16_t model, bool *none);
/* Its record, to be freed. NULL: there is none, or it is damaged */
uint8_t *sounds_get(uint64_t file, uint32_t ms, uint16_t model);
/* size 0: there is none to be had. false: the card can't be written to */
bool     sounds_add(uint64_t file, uint32_t ms, uint16_t model, const uint8_t *rec, size_t size);
