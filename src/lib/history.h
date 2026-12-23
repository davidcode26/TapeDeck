#pragma once
/*
 * What was heard, recorded and added, for life. One text file a month (History/2026-12.tsv: date, time,
 * played|recorded|played+recorded|added, seconds, title, artist, album, file; added: and of what), only ever added to, so it grows by a
 * few hundred KB a month, opens in any spreadsheet, and showing a month never reads more than that month.
 * Entries carry their own names: they outlive the songs. Portable C.
 *
 * An entry is one thing that happened, with two facts about it: heard, recorded, or both. The radio's songs are
 * written twice when they are taped, once by the listening (no file) and once by the recording, each as soon as
 * it is over, so neither waits for the other and a power cut can't lose what is done. Reading a month makes
 * one entry of the two. Songs that came from elsewhere, copied from a server or put on the card by a computer, are
 * written one by one as they come; those of one album or playlist make one entry.
 *
 * Without a clock, entries go to undated.tsv. When the clock is set, those made since the deck was
 * switched on get their dates after all.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { HIST_HEARD = 1, HIST_RECORDED = 2, HIST_ADDED = 4 };    /* the first two: one or both */
typedef enum { HIST_TITLE, HIST_ARTIST, HIST_ALBUM, HIST_PATH } hist_field_t;
typedef struct {
    uint32_t text;                  /* into hist_month_t.text */
    uint32_t at;                    /* seconds since midnight; without a date: since power-on */
    uint32_t secs;                  /* listened to; how long it is if it wasn't */
    uint8_t  day, kind;
    uint8_t  from;                  /* only while reading */
    bool     fresh;                 /* heard, and new on the card that day */
    uint32_t songs, list;           /* added together: how many, and where they are in hist_month_t.list; else 1 */
} hist_entry_t;
typedef struct {
    int           year, month;      /* 0, 0: the entries without a date, all under day 1 */
    char         *text;
    hist_entry_t *e;                /* in time order */
    uint32_t     *list;
    uint32_t      n;
    uint32_t      first[33];        /* day d is e[first[d]] up to e[first[d + 1]] */
    uint32_t      heard[32];        /* seconds per day */
    uint32_t      recorded[32];     /* how many */
    uint32_t      added[32];        /* how many songs */
} hist_month_t;

void        history_init(const char *root);              /* the TapeDeck folder */
void        history_enable(bool on);                     /* off: nothing more is written */
void        history_play_start(const char *title, const char *artist, const char *album, const char *path, uint32_t duration_ms);
void        history_play_pos(uint32_t ms);               /* about once a second while playing */
void        history_play_moved(uint32_t ms);             /* wound there: not heard */
void        history_play_end(void);                      /* kept if heard for 30 s, or half of a short song */
/* A recording is finished. heard_ms: how much of it was also heard as it was made. path "": it wasn't kept, only heard. */
void        history_recorded(const char *title, const char *artist, const char *album, const char *path, uint32_t duration_ms, uint32_t heard_ms);
/* A song that is new on the card. of: the album or playlist it came with; "": it came alone */
void        history_added(const char *title, const char *artist, const char *album, const char *path, uint32_t duration_ms, const char *of);
void        history_clock_was_set(void);
bool        history_clear(void);                         /* everything; false if a file wouldn't go */

bool        history_month(int year, int month, hist_month_t *m);      /* false: out of memory */
void        history_month_free(hist_month_t *m);
const char *history_text(const hist_month_t *m, uint32_t i, hist_field_t f);
void        history_full_path(const hist_month_t *m, uint32_t i, char *out, size_t n);
const char *history_added_of(const hist_month_t *m, uint32_t i);                /* what the songs of entry i came with; "" */
bool        history_same_artist(const hist_month_t *m, uint32_t i);             /* all of them */
void        history_song_path(const hist_month_t *m, uint32_t i, uint32_t song, char *out, size_t n);    /* song < e[i].songs */
bool        history_range(int *y0, int *m0, int *y1, int *m1);        /* first and last month; false: none */
bool        history_has_undated(void);
uint32_t    history_generation(void);                    /* changes with every entry */

/* For shuffling what hasn't been heard lately. order: later is larger; 0 = just now, with no clock to
 * say when. path is a full one and may no longer exist. Don't call back into history from it. */
typedef void (*hist_played_fn)(const char *path, uint32_t order);
void        history_on_played(hist_played_fn fn);        /* told of every song as it is logged */
void        history_played_all(hist_played_fn fn, void (*tick)(void));   /* the whole of it; slow. tick: between months */

int         hist_days_in(int year, int month);
int         hist_weekday(int year, int month, int day);  /* 0 = Sunday */
