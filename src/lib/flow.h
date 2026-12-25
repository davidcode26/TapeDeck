#pragma once
/*
 * Tables on the card, and questions put to them as a graph of small steps, the way sound flows through one: rows are drawn
 * from the last step, which draws them from those before it, one at a time. No SQL, no index, and as little memory for a
 * million rows as for ten. Portable C.
 *
 * A row is a text and two numbers. A table is a file of rows in the order of flow_order(), no two with the same text. It ends
 * with a checksum: a table that is damaged or was cut short says so when it is read to its end. It is written beside the old
 * one, which it replaces only once it is whole.
 *
 *     table ──┐
 *             merge ── sum ── tee ── ...
 *     sort ───┘                └──── into a new table
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FLOW_TEXT 1400                      /* the longest text */
#define FLOW_IN   5                         /* files a graph has open at once, at most: the board has 12 for everything (board.h) */

typedef struct {
    uint64_t    key;                        /* of the text, flow_key() */
    uint32_t    n, at;                      /* how often; when last */
    uint16_t    len;                        /* of the text, which may have zeros in it */
    const char *text;                       /* good until the next row is drawn */
} flow_row_t;

typedef struct flow flow_t;                 /* a step. It owns those it draws from. */

uint64_t flow_key(const char *text, size_t len);
int      flow_order(const flow_row_t *a, const flow_row_t *b);

/* false: no more rows, or something went wrong: see flow_ok */
bool     flow_next(flow_t *f, flow_row_t *r);
bool     flow_ok(const flow_t *f);          /* of all steps behind it, too */
void     flow_free(flow_t *f);

/* Each returns NULL without memory, or if a step it is given is NULL; the others are freed then. */
flow_t  *flow_table(const char *path, void *head, size_t head_len);     /* head: what the table was written with. NULL too: no such table */
flow_t  *flow_calls(bool (*next)(void *arg, flow_row_t *r), void *arg);  /* rows that come from elsewhere */
flow_t  *flow_merge(flow_t *a, flow_t *b);                               /* both in order */
flow_t  *flow_sum(flow_t *in);              /* in order: rows with the same text become one. The same moment twice counts once; 0 and 1 are no moments */
flow_t  *flow_tee(flow_t *in, bool (*also)(void *arg, const flow_row_t *r), void *arg);      /* shows every row to another branch as it goes by */
/* Puts rows in order, and those with the same text together. room: the memory it may take. What doesn't fit goes to files that begin with tmp */
flow_t  *flow_sort(flow_t *in, size_t room, const char *tmp);

typedef struct flow_out flow_out_t;
flow_out_t *flow_out(const char *path, const void *head, size_t head_len);       /* writes beside path: path.tmp */
bool        flow_put(void *out, const flow_row_t *r);                            /* fits flow_tee */
bool        flow_done(flow_out_t *o, bool keep);                                 /* keep: it takes the place of path. false: it couldn't */
