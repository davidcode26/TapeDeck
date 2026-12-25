#pragma once
/*
 * The order songs are played in. The player task is the only one that changes it; the screen reads
 * it from its own task, so everything here takes a lock, held only for a few instructions. Portable C.
 */
#include <stdbool.h>
#include <stdint.h>

#define QUEUE_NONE 0xFFFFFFFFu
enum { REPEAT_OFF, REPEAT_ALL, REPEAT_ONE };      /* deck_settings_t.repeat */

/* the player's */
void     queue_set(uint32_t *ids, uint32_t n, uint32_t first);      /* takes ids (malloc); starts at that song, if it is there, else at the top */
void     queue_go(uint32_t at);
/* the tape is these songs now: those that left go, new ones come at the end, the others stay in the order they play in.
 * The song that plays stays in any case. False: it is one that left, so call this again once another one plays */
bool     queue_change(const uint32_t *ids, uint32_t n);
uint32_t queue_len(void);
uint32_t queue_pos(void);
/* what follows; QUEUE_NONE: the tape ends. user: F.FWD, which goes round and leaves a repeated song */
uint32_t queue_next(uint8_t repeat, bool user);

/* a list of songs in a file, for the tape that is in. n = 0: no file. queue_load: malloc'd, returns how many, 0 for a damaged one */
bool     queue_save(const char *path, const uint32_t *ids, uint32_t n);
uint32_t queue_load(const char *path, uint32_t **ids);

/* anyone's */
typedef struct {
    uint32_t len, pos;
    uint32_t next;                                /* library id of the song that plays next by itself, or QUEUE_NONE */
    uint32_t ahead;                               /* songs still to come; repeating the tape, all the others */
} queue_view_t;
void     queue_view(uint8_t repeat, queue_view_t *v);
bool     queue_ahead(uint32_t k, uint32_t *at, uint32_t *id);   /* the k-th song from here, 0 = the next one */
void     queue_be(uint32_t at, uint32_t id);       /* that song from somewhere else */
uint32_t queue_id(uint32_t at);                   /* QUEUE_NONE past the end */
uint32_t queue_generation(void);                  /* changes whenever any of this does */
