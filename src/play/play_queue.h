#pragma once
/*
 * The order songs are played in. The player task is the only one that changes it; the screen reads
 * it from its own task, so everything here takes a lock, held only for a few instructions. Portable C.
 */
#include <stdbool.h>
#include <stdint.h>

#define QUEUE_NONE 0xFFFFFFFFu
enum { REPEAT_OFF, REPEAT_ALL, REPEAT_ONE };      /* deck_settings_t.repeat */

/* Nobody holds the tape. Its songs are read from where they come from whenever some are needed: when it is put in, when the songs
 * kept run out, and when the source has other songs (queue_again). Kept are the song that plays and the next QUEUE_SHOWN - 1, which is
 * what a screen shows. So a song that comes to the library or to what was picked is on the tape without anything being written. */
#define QUEUE_SHOWN 32
typedef bool     (*queue_next_fn)(void *arg, uint32_t *id);       /* the next song; false: that was all */
/* The songs, read from the first to the last as often as needed, always in the same order while nothing changes. open: NULL: `arg`
 * itself is read, once. Called from the player's task only. It has to stay until the next queue_make */
typedef struct { void *(*open)(void *arg); queue_next_fn next; void (*close)(void *it); void *arg; } queue_src_t;
/* Where a song plays when the tape is shuffled, 0 … UINT32_MAX: its own place, whatever else is on the tape, and the same each time it
 * is asked. So songs that come and go leave the others where they are */
typedef uint32_t (*queue_pos_fn)(void *arg, uint32_t id);
/* The tape is these songs. pos: NULL: in the order they come; else shuffled, and `first` is at the top. It starts at
 * `first`, if that is there. False: they couldn't be read */
bool     queue_make(const queue_src_t *src, queue_pos_fn pos, void *pos_arg, uint32_t first);
/* The source has other songs now. False: the song that plays isn't one of them any more; it plays on, and what follows is what would */
bool     queue_again(void);
bool     queue_order(queue_pos_fn pos, void *pos_arg);    /* shuffled anew, with the song that plays at the top; NULL: as they come, again */
/* the player's */
void     queue_set(uint32_t *ids, uint32_t n, uint32_t first);      /* queue_make of a list. Takes ids (malloc) */
bool     queue_whole(void);                        /* queue_len() is all of it. As they come the tape is read no further than is needed, so mostly not; shuffled, always */
void     queue_look(uint32_t at, uint32_t rows);   /* a screen shows `rows` rows from `at` on (QUEUE_SHOWN at most) and queue_id had none for one: just those are read and kept, until it looks elsewhere */
uint32_t queue_fetch(uint32_t at);                /* queue_id that reads the songs if that row isn't kept */
void     queue_go(uint32_t at);
/* queue_set's list is this one now; as queue_again */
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
    bool     whole;                               /* len is all of it; else as far as it is known */
    uint32_t next;                                /* library id of the song that plays next by itself, or QUEUE_NONE */
    uint32_t ahead;                               /* songs still to come; repeating the tape, all the others */
} queue_view_t;
void     queue_view(uint8_t repeat, queue_view_t *v);
bool     queue_ahead(uint32_t k, uint32_t *at, uint32_t *id);   /* the k-th song from here, 0 = the next one; false past the last one kept */
void     queue_be(uint32_t at, uint32_t id);       /* that song from somewhere else */
uint32_t queue_id(uint32_t at);                   /* QUEUE_NONE past the end, and for a row that isn't kept */
uint32_t queue_generation(void);                  /* changes whenever any of this does */
