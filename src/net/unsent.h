#pragma once
/*
 * When a device holds on to the others to sync (net/reach.h), apart from how, so that it can be tested on a computer. Only if both are
 * true: another device is near, and one of the two has something the other lacks (net/knows.h). What is far away costs nothing, however
 * much it lacks: it gets it when it comes near.
 *
 * Not for each song: while the deck plays or records, it collects for ten minutes; once it has stopped, it goes ahead almost at once,
 * before it falls asleep. It lets go as soon as they are alike.
 */
#include <stdbool.h>
#include <stdint.h>

#define UN_SETTLE_MS 10000                   /* more may come: a tape is changed song by song */
#define UN_BATCH_MS  (10 * 60 * 1000)
#define UN_TRY_MS    90000                   /* at most: a board that is woken needs up to 45 s to be on the Wi-Fi */
#define UN_WAKE_MS   4000                    /* so long whoever is on the Wi-Fi anyway may take */
#define UN_AGAIN_MS  60000                   /* so long after an attempt that came to nothing; then five times that */

typedef struct {
    bool     near;                           /* one is near, and one of the two lacks something */
    bool     busy;                           /* this device plays or records */
    bool     board;                          /* an app: it is a board whose Wi-Fi is off */
    uint32_t have;                           /* what is here, as a number: another one, and there is something new */
    uint32_t synced;                         /* goes up whenever one has synced */
} unsent_in_t;
typedef struct {
    bool try;                                /* now: hold on to the network */
    bool soon;                               /* in a moment: don't fall asleep before */
    bool wake;                               /* once in an attempt: wake that board */
} unsent_out_t;
typedef struct { bool on, trying, woke, was_busy; uint8_t tries; uint32_t have, synced; int64_t due, since, ended; } unsent_t;     /* zeroed at first */

unsent_out_t unsent_next(unsent_t *u, const unsent_in_t *in, int64_t now_ms);          /* every few seconds, or more often */
