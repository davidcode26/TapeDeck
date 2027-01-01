#pragma once
/*
 * What the songs sound like, song by song (songparts/record.h), the same on all devices of a group (docs/SYNC.md, 4): each song is listened to
 * once, by a device that has the model for it, and the others take over what it found.
 *
 * A device only adds to a file of its own, Sync/<device>/sounds.rec, and reads those of all. About 1.2 KB a song. A song is known by what is the same on
 * all devices, library_song_key. For one task. Where each record is takes 24 bytes a song, only while it is open.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool     sounds_open(const char *root);                      /* the TapeDeck folder; again if it is open. false: no memory */
void     sounds_close(void);
uint32_t sounds_count(void);
/* That model has listened to it. *none: and there was nothing to be heard, or it can't be read; only of this device's own files,
 * as another one may have a better copy */
bool     sounds_has(uint64_t song, uint16_t model, bool *none);
/* Its record, to be freed. NULL: there is none, or it is damaged */
uint8_t *sounds_get(uint64_t song, uint16_t model);
/* size 0: there is none to be had. false: the card can't be written to */
bool     sounds_add(uint64_t song, uint32_t ms, uint16_t model, const uint8_t *rec, size_t size);
/* While it is open: the devices of the group that listen (each that has written something, and this one), as numbers that are the same everywhere, in
 * order. Returns how many; me: which of them is this one */
#define SOUNDS_DEVICES 32
int      sounds_devices(uint64_t who[SOUNDS_DEVICES], int *me);
/* How much there is from the others, in bytes: another number, and it is worth opening it again */
uint64_t sounds_others(const char *root);
/* Any task: something came from another device (net/group.c). And how often that was said */
void     sounds_arrived(void);
uint32_t sounds_arrivals(void);

/* ---- for another task: a look at them as they are now, which stays that way while more are added. Its own, to be given back ---- */
typedef struct sounds sounds_t;
sounds_t *sounds_look(const char *root);                     /* NULL: no memory */
void      sounds_look_done(sounds_t *l);
uint8_t  *sounds_look_get(const sounds_t *l, uint64_t song, uint16_t model);          /* as sounds_get */
/* Those of some songs, in this order, with the file opened once. fn false: that's enough */
bool      sounds_look_some(const sounds_t *l, const uint64_t *song, uint32_t n, uint16_t model, bool (*fn)(void *ctx, uint64_t song, const uint8_t *rec), void *ctx);
/* Every record, in the order they are read fastest. fn returns false: enough. False: that, or no memory */
bool      sounds_look_each(const sounds_t *l, uint16_t model, bool (*fn)(void *ctx, uint64_t song, const uint8_t *rec), void *ctx);
/* How far each device's file went. Files are only added to: later, what came since is behind that */
typedef struct { uint64_t dev; uint32_t end; } sounds_end_t;
int       sounds_look_ends(const sounds_t *l, sounds_end_t out[SOUNDS_DEVICES]);      /* returns how many */
/* Every record that came since then, and e (room for SOUNDS_DEVICES) says how far they go now. False: more than `most` bytes came, or a file is another
 * one, or fn said that's enough. fn NULL: only whether it is that little; e stays. Without a look: that is a pass through all files */
bool      sounds_since(const char *root, sounds_end_t *e, int *n, uint64_t most, uint16_t model, bool (*fn)(void *ctx, uint64_t song, const uint8_t *rec), void *ctx);
