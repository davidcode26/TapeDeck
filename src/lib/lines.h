#pragma once
/*
 * What the screen needs from the card, fetched by a task of its own. A memory stick at times takes a second for a read, and others stand in line
 * for it: a screen that reads by itself neither draws nor feels a finger until then. So the screen's task never waits for the card. It asks here,
 * shows what is known without it, and puts in the rest when lines_generation() is another number.
 *
 * On a board. In the apps, whose disk answers at once, there is no such task, and everything is there when it is asked for.
 */
#include "lib/library.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint32_t id, duration_ms;
    uint16_t track_no;
    uint8_t  format;
    char     title[LIB_TITLE_MAX], path[LIB_PATH_MAX];
} line_t;
typedef struct { uint32_t count, decks; uint64_t ms; } lines_all_t;     /* library_count, library_decks, library_ms */

void     lines_init(void);                              /* once, before the screen */
bool     lines_get(uint32_t id, line_t *out);           /* false: it is being fetched, the newest first. Until then out has what it was before a change, or only the format */
uint32_t lines_generation(void);                        /* something that was asked for has come, or the numbers of lines_all are others */
void     lines_all(lines_all_t *out);                   /* as of the last time that somebody counted */
void     lines_changed(void);                           /* the library has: all is fetched again. Until then what was there stays */
bool     lines_do(void (*fn)(void *arg), void *arg);    /* on that task, one after the other: what the screen has to write or read. false: too many wait */
/* board_sd_space, as it was when that was asked last: it reads the card, too. known: false: not asked yet */
bool     lines_space(uint64_t *total, uint64_t *left, bool *known);
