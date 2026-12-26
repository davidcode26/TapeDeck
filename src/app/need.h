#pragma once
/*
 * A need: something that is asked for now and is there later, or never: a song of another Tape Deck that has to be fetched, a deck that
 * has to be woken for it, a music server that has to answer. Who needs it asks, gets a handle at once, and is told when it has been
 * gathered; or waits for it, for several of them at once if it needs several. Like a promise, in C.
 *
 * What kinds of things there are is said by who can gather them (app/needs.h has the deck's): how to ask for one, and how to see, without
 * waiting, whether it is there. So nothing here knows of songs or networks, and it takes no task and no memory but the handle.
 *
 * A handle is one task's: the one that asked looks, waits and drops it.
 */
#include <stdbool.h>
#include <stdint.h>

typedef enum { NEED_COMING, NEED_HERE, NEED_GONE } need_is_t;          /* GONE: it can't be had now. Asked again, it may come */

typedef struct {
    const char *name;                         /* for the log */
    void      (*ask)(uint32_t what);          /* start gathering it; again for one that was GONE. NULL: it comes by itself */
    need_is_t (*look)(uint32_t what);         /* is it there? Without waiting */
} need_kind_t;

typedef struct need need_t;
typedef void (*need_told_t)(need_t *n, need_is_t is, void *arg);

/* Asks for it. told: called once, when it is HERE or GONE for the first time, on the task that looks or waits then; NULL: nobody.
 * NULL: no memory */
need_t   *need_ask(const need_kind_t *kind, uint32_t what, need_told_t told, void *arg);
need_is_t need_is(need_t *n);                 /* now, without waiting. Tells, if this is the first time it isn't COMING */
uint32_t  need_what(const need_t *n);
void      need_drop(need_t *n);               /* NULL: nothing */

/* Waits for several, ms at most. all: until every one is HERE; else until one is. What is GONE is asked for again every second: so a
 * deck that wakes up late still counts. How many are HERE in the end */
int       need_wait(need_t *const *n, int count, bool all, int ms);
