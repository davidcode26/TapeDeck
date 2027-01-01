#pragma once
/*
 * Tables on the card, and questions put to them as a graph of small steps, the way sound flows through one: rows are drawn
 * from the last step, which draws them from those before it, one at a time. No SQL, no index, and as little memory for a
 * million rows as for ten. Portable C.
 *
 * A row is a text and two numbers; the text may be made of columns. A table is a file of rows in the order of flow_order(). It ends
 * with a checksum: a table that is damaged or was cut short says so when it is read to its end. It is written beside the old
 * one, which it replaces only once it is whole.
 *
 *     table ──┐
 *             merge ── sum ── tee ── ...
 *     sort ───┘                └──── into a new table
 *
 * What a row's key is depends on the table:
 *  - of the text: flow_key(), and the same text means the same row. For counting.
 *  - the ID of a thing: one row for each thing, or for each version of it: flow_latest, flow_join.
 *  - the beginning of the text: flow_by_text(), so the table is sorted by it. For lists on the screen: flow_list.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FLOW_TEXT 1400                      /* the longest text */
/* Files that are open at once, at most, while a table is sorted into another: an ESP32 board has about 12 for everything */
#define FLOW_FILES 6

typedef struct {
    uint64_t    key;                        /* of the text, flow_key() */
    uint32_t    n, at;                      /* how often; when last */
    uint16_t    len;                        /* of the text, which may have zeros in it */
    const char *text;                       /* good until the next row is drawn */
} flow_row_t;

/* A row being made. Columns sort as one would expect, one after another: texts by their bytes, a shorter one first, numbers by their size */
typedef struct { flow_row_t r; bool full; char text[FLOW_TEXT]; } flow_new_t;
void     flow_new(flow_new_t *to, uint64_t key, uint32_t n, uint32_t at);
void     flow_add_text(flow_new_t *to, const char *s);       /* full: it doesn't fit */
void     flow_add_num(flow_new_t *to, uint64_t v);
void     flow_by_text(flow_new_t *to);                       /* when all columns are there */

typedef struct { const char *p, *end; bool bad; } flow_cols_t;
flow_cols_t flow_cols(const flow_row_t *r);
const char *flow_text(flow_cols_t *c);      /* the next column, as good as the row. bad and "": there is none */
uint64_t    flow_num(flow_cols_t *c);

typedef struct flow flow_t;                 /* a step. It owns those it draws from. */

uint64_t flow_key(const char *text, size_t len);
int      flow_order(const flow_row_t *a, const flow_row_t *b);

/* false: no more rows, or something went wrong: see flow_ok */
bool     flow_next(flow_t *f, flow_row_t *r);
bool     flow_ok(const flow_t *f);          /* of all steps behind it, too */
void     flow_free(flow_t *f);

/* Each returns NULL without memory, or if a step it is given is NULL; the others are freed then. */
flow_t  *flow_table(const char *path, void *head, size_t head_len);     /* head: what the table was written with. NULL too: no such table */
/* The same in pieces of `room` bytes instead of 4 KB, a multiple of that: a large table comes from a card many times faster in 64 KB */
flow_t  *flow_read(const char *path, void *head, size_t head_len, size_t room);
flow_t  *flow_calls(bool (*next)(void *arg, flow_row_t *r), void *arg);  /* rows that come from elsewhere */
flow_t  *flow_merge(flow_t *a, flow_t *b);                               /* both in order */
flow_t  *flow_sum(flow_t *in);              /* in order: rows with the same text become one. The same moment twice counts once; 0 and 1 are no moments */
flow_t  *flow_tee(flow_t *in, bool (*also)(void *arg, const flow_row_t *r), void *arg);      /* shows every row to another branch as it goes by */
flow_t  *flow_pick(flow_t *in, bool (*want)(void *arg, const flow_row_t *r), void *arg);     /* only those that are wanted */
/* Makes another row of each, or none: false. Out of order then, unless key and text go up as before. Too long a row is an error */
flow_t  *flow_map(flow_t *in, bool (*to)(void *arg, const flow_row_t *r, flow_new_t *out), void *arg);
/* Of the rows with the same key only the one with the largest `at`, and not even that if its n is 0: that thing was deleted */
flow_t  *flow_latest(flow_t *in);
/* Each row of a with the one of b that has the same key, NULL if there is none. Both in order; b has a key only once. The rest as flow_map */
flow_t  *flow_join(flow_t *a, flow_t *b, bool (*to)(void *arg, const flow_row_t *a, const flow_row_t *b, flow_new_t *out), void *arg);
/* Puts rows in order, and those with the same text together. room: the memory it may take. What doesn't fit goes to files that begin with tmp */
flow_t  *flow_sort(flow_t *in, size_t room, const char *tmp);

typedef struct flow_out flow_out_t;
flow_out_t *flow_out(const char *path, const void *head, size_t head_len);       /* writes beside path: path.tmp */
flow_out_t *flow_out_list(const char *path, const void *head, size_t head_len);  /* with an index: also for flow_list */
bool        flow_put(void *out, const flow_row_t *r);                            /* fits flow_tee */
bool        flow_done(flow_out_t *o, bool keep);                                 /* keep: it takes the place of path. false: it couldn't */

/* A table by numbers, for a list on the screen: any row, forwards and backwards, with one or two reads from the card. Memory: 16 KB
 * for the index at most, however long the table is, and two pieces of the table. Each piece is checked before anything of it is given out.
 * One task at a time. The table must not be replaced while its file is open: flow_list_rest closes it until it is needed again;
 * if it was replaced then, reads fail. */
typedef struct flow_list flow_list_t;
flow_list_t *flow_list(const char *path);                                        /* NULL: no such table, it has no index, or no memory */
uint32_t     flow_list_rows(const flow_list_t *l);
bool         flow_list_bad(const flow_list_t *l);                                /* a piece that was asked for was damaged: the table should be made anew. Opening it doesn't look at its rows */
bool         flow_list_at(flow_list_t *l, uint32_t i, flow_row_t *r);            /* good until the next call. false: beyond the end, or damaged */
/* The first row that doesn't come before this one; the number of rows: they all do. Tables by text: key is flow_text_key(text, len) */
bool         flow_list_find(flow_list_t *l, uint64_t key, const char *text, size_t len, uint32_t *at);
uint64_t     flow_text_key(const char *text, size_t len);
void         flow_list_rest(flow_list_t *l);
void         flow_list_free(flow_list_t *l);

/* A grid: a byte for every thing and each of many columns, such as how well every song fits every mood. Things go by numbers from 0. A question
 * reads only the columns it is about: a byte a thing, some kilobytes at a time, and each piece is checked. What fits is a set, a bit for each
 * thing (thing i: bit i % 8 of byte i / 8), so questions can be put to it one after the other, those of other tables too.
 * Memory: 4 KB to read. room: what writing may take; with less than 4 KB for each column the pieces are smaller, and reading is slower.
 * One task at a time, and as with flow_list: replaced only while it rests. */
typedef struct flow_grid_out flow_grid_out_t;
flow_grid_out_t *flow_grid_out(const char *path, const void *head, size_t head_len, uint32_t cols, size_t room);  /* NULL: no memory, no file, or less than 64 bytes a column */
bool     flow_grid_put(flow_grid_out_t *o, const uint8_t *row);                  /* the next thing: its byte in each column */
bool     flow_grid_done(flow_grid_out_t *o, bool keep);                          /* as flow_done */
typedef struct flow_grid flow_grid_t;
flow_grid_t *flow_grid(const char *path, void *head, size_t head_len);           /* NULL: no such grid, damaged, another head_len, or no memory */
uint32_t flow_grid_rows(const flow_grid_t *g);
uint32_t flow_grid_cols(const flow_grid_t *g);
bool     flow_grid_read(flow_grid_t *g, uint32_t col, uint32_t from, uint32_t n, uint8_t *out);                   /* false: beyond the end, or damaged */
/* How many of a set have at least so much in this column. keep: the others leave the set. set: (rows + 7) / 8 bytes. false: damaged, and the set is
 * worth nothing then */
bool     flow_grid_pick(flow_grid_t *g, uint32_t col, uint8_t least, uint8_t *set, bool keep, uint32_t *n);
void     flow_grid_rest(flow_grid_t *g);
void     flow_grid_free(flow_grid_t *g);

/* A grid that keeps up with things that come and go: a big one, and a small one beside it for what came since, so that the big one needn't be
 * written for every new thing. Both are asked as one. When the small one has grown, the big one is made anew, and the small one goes.
 * Rows are the big one's, then the small one's. Each has a thing's key, and a number for what its row was made of: when that is another
 * one, the row is made again. A thing in both is the small one's, and its row in the big one is old. A thing that is gone keeps its row until
 * the big one is made anew: whoever asks knows which things there still are. */
typedef struct { uint64_t key; uint32_t of; } flow_thing_t;
typedef struct {
    void *arg;
    int  (*next)(void *arg, bool first, flow_thing_t *t);          /* 1: the next thing there is; first: from the beginning. 0: no more. -1: leave it */
    bool (*row)(void *arg, const flow_thing_t *t, uint8_t *row);   /* the byte in each column of the thing that next gave last. false: it can't */
    void (*hold)(void *arg, bool on);                              /* NULL, or called around the moment a file takes another's place */
} flow_pair_of_t;
/* Brings both up to date: things are gone through once or twice. kind, version: yours; a pair of another kind or version is made anew. least: so
 * many new or gone things, or an eighth of all if that is more, and the big one is made anew. *rows: so many things there are. *written:
 * files that were. false: it was left, or couldn't be done. Memory: 16 bytes a thing, and up to 4 KB a column */
bool flow_pair_update(const char *big, const char *small, uint32_t kind, uint32_t version, uint32_t cols, uint32_t least,
                      const flow_pair_of_t *of, uint32_t *rows, int *written);
typedef struct flow_pair flow_pair_t;
flow_pair_t *flow_pair(const char *big, const char *small, uint32_t kind, uint32_t version, uint32_t cols);     /* NULL: no big one that can be used, or no memory */
uint32_t flow_pair_rows(const flow_pair_t *p);
uint32_t flow_pair_made(const flow_pair_t *p);                                   /* another number: the big one was made anew */
/* The thing of each row. old: NULL, or a set as for flow_grid_pick: the rows that are old. false: no memory, or damaged */
bool     flow_pair_things(flow_pair_t *p, flow_thing_t *out, uint8_t *old);
bool     flow_pair_read(flow_pair_t *p, uint32_t col, uint8_t *out);             /* a column, a byte a row */
bool     flow_pair_pick(flow_pair_t *p, uint32_t col, uint8_t least, uint8_t *set, bool keep, uint32_t *n);     /* as flow_grid_pick */
void     flow_pair_free(flow_pair_t *p);

/* Changes to a table, added to a small file as they happen, so that the table needn't be written anew each time. A row that was cut off
 * by a power cut is passed over, those after it are not. They come out as they were written:
 *     flow_latest(flow_merge(flow_table(path), flow_sort(flow_notes(notes))))  is the table as it is now.
 * Once that is written, the notes can go. If the power goes in between, they are merged in twice, which changes nothing.
 * A change has to have a larger `at` than the one before it to the same thing. */
bool    flow_note(const char *path, const flow_row_t *rows, int n);              /* on the card when it returns true */
bool    flow_note_all(const char *path, flow_t *rows);                           /* however many, brought to the card once, at the end. rows is freed */
flow_t *flow_notes(const char *path);                                            /* no file: no rows */
/* The table as it is now, which is the line above. table: its step, or NULL if there is none yet. room, tmp: as for flow_sort */
flow_t *flow_now(flow_t *table, const char *notes, size_t room, const char *tmp);
/* The same without sorting, and so without writing to the card, for when the rows needn't come in order: first which notes count, of each
 * thing the one written last; then the table, without the rows that flow_noted_of finds; then flow_notes, and of them those whose `at` is the
 * one found. list: by key, free() it; NULL if there are none. false: no memory */
typedef struct { uint64_t key; uint32_t at; } flow_noted_t;
bool          flow_noted(const char *notes, flow_noted_t **list, uint32_t *n);
flow_noted_t *flow_noted_of(flow_noted_t *list, uint32_t n, uint64_t key);       /* NULL: nothing was noted about it */

/* A table made of files that only grow, such as logs. It keeps how far each file was read, so that the next time only what was added is:
 *
 *     the table ──────────────────┐
 *     what was added ── sort ── merge ── sum ── tee ── the rows, to you
 *                                                └──── the table anew, if enough was added
 *
 * The files stay what counts, and the table can be deleted. It isn't taken if it is missing, damaged or of another version, or if one of its
 * files is gone, shorter, or another just before where it was read to. Then begin once more with anew: every file is read from its beginning. */
typedef struct {
    const char *path;                       /* to open it */
    const char *name;                       /* what it is known by the next time: the path, or the part of it that stays when the card is elsewhere */
    uint32_t    size;                       /* now */
    uint32_t    from;                       /* set for you: what comes before was read the last time */
    uint32_t    to;                         /* yours: how far you read it. Left alone: no further */
} flow_log_t;
typedef struct flow_logs flow_logs_t;
/* files: n of them, yours, and they last until flow_logs_done. version: of what your rows mean. NULL: no memory; or, if not anew, the table isn't taken */
flow_logs_t *flow_logs(const char *table, uint32_t version, flow_log_t *files, uint32_t n, bool anew);
uint32_t     flow_logs_more(const flow_logs_t *l);                               /* bytes that were added, of all files */
/* The table's rows and the new ones as one: in order, each text once, its counts added up as by flow_sum. added: the new rows in any order, as for
 * flow_calls; it sets each file's `to`. It isn't asked if nothing was added. room, tmp: as for flow_sort. worth: with fewer new bytes the table
 * isn't written again, and they are read once more the next time. Once only; free it before flow_logs_done */
flow_t      *flow_logs_rows(flow_logs_t *l, bool (*added)(void *arg, flow_row_t *r), void *arg, size_t room, const char *tmp, uint32_t worth);
/* ok: every row was drawn, and every new line read. true: there is a new table. Frees l */
bool         flow_logs_done(flow_logs_t *l, bool ok);
