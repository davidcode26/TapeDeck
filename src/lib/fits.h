#pragma once
/*
 * Which songs fit "Mood/Sad" and "Instrument/Bells": a table with a byte for each song and each tag (lib/tags.h), made of the songs' records
 * (lib/sounds.h) and of what their files say. Each device has its own, in Tables/, as it only has the songs that this device can play, and it can be
 * deleted: it is made again.
 *
 * What came since goes into a small table beside the big one, by the scale of that. When it has grown the big one is made anew, with a new scale.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void fits_init(const char *root);                            /* the TapeDeck folder */
/* Brings the tables up to date with the library and the records. on: asked again and again; false: leave it, it is begun again later.
 * Returns false if it was left, or couldn't be done. The task that sounds.h is for */
bool fits_update(bool (*on)(void *ctx), void *ctx);

typedef struct { uint32_t id; uint8_t like; } fits_hit_t;    /* library.h's; like: 0 to 190, how well it fits all of them */
/* The files that have all these tags, the best ones first; free() them. Copies of one song each come by themselves. Any task. *n: how many. NULL: no
 * memory, or no tables yet */
fits_hit_t *fits_find(const int *tags, int count, uint32_t *n);
uint32_t    fits_count(void);                                /* songs in the tables */
