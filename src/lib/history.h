#pragma once
/*
 * What was heard, recorded and added, for life. One text file a month (Sync/<device>/2026-12.tsv: date, time,
 * played|recorded|played+recorded|added, seconds, title, artist, album, path, added: with what, track ID, file ID, its length in ms),
 * only ever added to, so it grows by a few hundred KB a month, opens in any spreadsheet, and showing a month never reads more than
 * that month. Each device writes to its own file (lib/device.h); all of them are shown together, with those in History/ from
 * before there were devices, whose lines end with the path (added: with what it came with).
 * Entries carry their own names: they outlive the songs. Portable C.
 *
 * A song that one device of the group played and another heard in the room (nearby) is in both files. It is one listening, so the
 * second one is left out wherever the history is read, also when the other's file arrives days later. The same for a song two of
 * them heard: one line of the two is left. The files stay as they are.
 *
 * One device that hears a song in the room may lose it and find it again, and writes a line each time. Lines of one song that begin
 * within its own length from the first of them are one listening, too: nobody can have begun it again and heard it through by then.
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

enum { HIST_HEARD = 1, HIST_RECORDED = 2, HIST_ADDED = 4, HIST_NEARBY = 8 };    /* the first two: one or both; NEARBY with HEARD: something else played it */
typedef enum { HIST_TITLE, HIST_ARTIST, HIST_ALBUM, HIST_PATH, HIST_OF, HIST_TRACK, HIST_FILE, HIST_MS } hist_field_t;      /* the last four: "" in old lines */
typedef struct {
    uint32_t text;                  /* into hist_month_t.text */
    uint32_t at;                    /* seconds since midnight; without a date: since power-on */
    uint32_t secs;                  /* listened to; how long it is if it wasn't */
    uint8_t  day, kind;
    uint8_t  from;                  /* only while reading; so is dev */
    uint32_t dev;
    bool     fresh;                 /* heard, and new on the card that day */
    bool     ids;                   /* the line has them */
    uint32_t songs, list;           /* added together: how many, and where they are in hist_month_t.list; else 1 */
} hist_entry_t;
typedef struct {
    int           year, month;      /* 0, 0: the entries without a date, all under day 1 */
    char         *text;
    hist_entry_t *e;                /* in time order */
    uint32_t     *list;             /* per song: where its text is, times 2, plus 1 if the line has IDs */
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
/* A song of the library was heard from something else in the room (audio/ear): it counts as if it had been played here. ago: seconds since
 * it began to be heard. The line says "nearby" where one of a song that was added says what it came with. */
void        history_nearby(const char *title, const char *artist, const char *album, const char *path, uint32_t duration_ms, uint32_t heard_ms, uint32_t ago);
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
const char *history_song_text(const hist_month_t *m, uint32_t i, uint32_t song, hist_field_t f);
bool        history_range(int *y0, int *m0, int *y1, int *m1);        /* first and last month; false: none */
bool        history_has_undated(void);
uint32_t    history_own(void);                           /* the same, for what this device wrote or erased */
void        history_came(void);                          /* the files of other devices have grown */
uint32_t    history_generation(void);                    /* changes with every entry */

/* For the play counts, and for shuffling what hasn't been heard lately. order: later is larger; 0 = just now, with no clock to
 * say when. path is a full one and may no longer exist, "" for the radio; track: the song's ID, or "". Don't call back into history from it. */
typedef void (*hist_played_fn)(const char *path, const char *track, const char *artist, const char *title, uint32_t order);
/* Who knows the IDs of the file at path; SONG_ID_TEXT and FILE_ID_TEXT long (lib/song_id.h) */
typedef void (*hist_ids_fn)(const char *path, char *track, char *file);
void        history_ids(hist_ids_fn fn);
void        history_on_played(hist_played_fn fn);        /* told of every song as it is logged */
void        history_played_all(hist_played_fn fn, void (*tick)(void));   /* the whole of it; slow. tick: between months */

/* The files it is in, for lib/plays, which remembers how far it has read them. fn returns whether to go on; so does this. year 0: undated */
typedef bool (*hist_file_fn)(void *arg, const char *file, int year, int month, uint32_t size);
bool        history_files(hist_file_fn fn, void *arg);
/* What of a month was heard from another device of the group. from: how far a file was read before; UINT32_MAX: leave it out.
 * NULL: out of memory */
typedef struct hist_echo hist_echo_t;
typedef uint32_t (*hist_from_fn)(void *arg, const char *file);
hist_echo_t *history_echoes(int year, int month, hist_from_fn from, void *arg);
void        history_echoes_free(hist_echo_t *x);
/* The songs of the library heard in one of them, from a line's beginning on. path: below the TapeDeck folder. times: 1, or -1 for one
 * from before `from` that turns out to have been another device's. x: of that month; NULL: without all that. Returns where the last
 * whole line ends; UINT32_MAX: out of memory */
typedef void (*hist_heard_fn)(void *arg, const char *path, const char *track, const char *artist, const char *title, uint32_t order, int times);
uint32_t    history_heard(const char *file, int year, int month, const hist_echo_t *x, uint32_t from, hist_heard_fn fn, void *arg);

int         hist_days_in(int year, int month);
int         hist_weekday(int year, int month, int day);  /* 0 = Sunday */
