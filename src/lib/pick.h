#pragma once
/*
 * What plays is said, not listed: a few picks, each of which takes songs by something they have, such as their artist, their genre or
 * the tape they are on. The tape that plays is the songs of all its picks, each song once, pick after pick. Nobody holds a list of
 * them: they are read from the library's tables when the tape is made (play/play_queue.h), and again when a pick comes or goes.
 * Portable C.
 */
#include "lib/library.h"

typedef enum {
    PICK_ALL,            /* every song that is shown */
    PICK_ARTIST, PICK_ALBUM, PICK_GENRE, PICK_TITLE,     /* text: its name */
    PICK_ANY,            /* text: words that its title, artist and album have between them, as a search finds them */
    PICK_TAPE,           /* text: the tape's name (lib/playlist.h) */
    PICK_SONGS,          /* ids: these, in this order */
    PICK_TRACK,          /* key: one song, whichever file of it is the best (library_song_key) */
    PICK_FILE,           /* key: one file (library_file_key) */
    /* what a music server has (server/server.h), while it is connected: its songs stand in the library then, and these say which of them */
    PICK_SERVER,         /* all of its songs */
    PICK_SERVER_TAPE,    /* text: one of its playlists, by name, in the server's order: asked of pick_server()'s function when a view opens */
    PICK_PATH,           /* text: one song by where it is (library_find): a served one, which has no key */
    PICK_ORIGIN,         /* text: where it came from, as the ORIGINS shelf names it (library_from_name): "Radio", "Bluetooth", … */
} pick_by_t;

/* Small, since a mix has one for each song pulled out by itself: 32 bytes on the board */
typedef struct {
    uint8_t   by;                    /* pick_by_t */
    bool      part;                  /* text is words of the name, as a search takes them (lib/search.h); else it is the whole name, any case */
    bool      except;                /* it gives no songs: what it takes is left out of what the other picks give, wherever it stands among them */
    uint8_t   order;                 /* of all the picks of a group, said by its first: 0: pick after pick. Else lib_by_t + 1: see picks_in_order */
    uint32_t  n;                     /* PICK_SONGS */
    uint64_t  key;                   /* PICK_TRACK, PICK_FILE */
    char     *text;                  /* malloc'd, the pick's own; NULL as "" */
    char     *dir;                   /* PICK_ALBUM: only in this folder; NULL: wherever */
    uint32_t *ids;                   /* PICK_SONGS; malloc'd, the pick's own */
} pick_t;

/* One song as a pick: by its song if it has one, else by its file; a server's, which has neither, by its number. False: no memory */
bool     pick_song(pick_t *p, uint32_t id);
bool     pick_named(pick_t *p, pick_by_t by, const char *text, const char *dir);      /* copies them */
void     pick_tapes(const char *dir);                     /* where the tapes are (lib/playlist.h); once, at the start */
/* who knows the server's playlists: the songs of the one of that name as library ids, malloc'd, and how many (sv_tape_named). None set: they have none */
/* A tape's or a server playlist's songs, read once: for whoever asks about many songs. malloc'd; 0 and NULL for the other kinds */
uint32_t pick_list(const pick_t *p, uint32_t **ids);
void     pick_server(uint32_t (*list)(const char *name, uint32_t **ids));
void     pick_free(pick_t *p, uint32_t n);                /* the picks and what they hold */
void     pick_drop(pick_t *p);                            /* what one holds */
pick_t  *pick_copy(const pick_t *p, uint32_t n);          /* NULL: no memory, or none */
bool     pick_takes(const pick_t *p, uint32_t id);        /* this song is one of its, whether the pick gives or leaves out */
bool     picks_take(const pick_t *p, uint32_t n, uint32_t id);    /* of all of them together: one gives it, and none leaves it out */
bool     pick_same(const pick_t *a, const pick_t *b);       /* whatever their order */
/* The same songs in the order of a shelf: a new group, malloc'd, that takes what this one takes, and gives it as that shelf has it,
 * all of it together and no longer pick after pick: by album the albums one after another, each in the order of its tracks; by
 * artist an artist's albums one after another; by genre one genre to its end before the next. by < 0: pick after pick again.
 * A list of songs or a tape among them loses its own order then. NULL: no memory, or none */
pick_t  *picks_in_order(const pick_t *p, uint32_t n, int by);

/* The songs of these picks one after another; a song of two picks comes twice. The picks have to stay until it is closed. */
typedef struct picked picked_t;
picked_t *picked_open(const pick_t *p, uint32_t n);
bool      picked_next(void *picked, uint32_t *id);        /* fits queue_next_fn */
void      picked_close(picked_t *c);

/* A list for the screen: the songs one pick takes, in the library's order. It reads on from where it stands, either way, so scrolling
 * back finds the earlier ones and scrolling on the later ones, and nothing is kept of those passed. It stands between two songs: next gives
 * the one after and goes past it, prev the one before. Not for PICK_TAPE and PICK_SONGS. */
typedef struct pick_view pick_view_t;
pick_view_t *pick_view(const pick_t *p, bool reverse);       /* reverse: it starts behind the last song, for a list looked at from its end */
bool         pick_view_next(pick_view_t *v, uint32_t *id);
bool         pick_view_prev(pick_view_t *v, uint32_t *id);
void         pick_view_free(pick_view_t *v);

/* The same over any number of picks, as the tape that plays has them: pick after pick, and a song that an earlier pick takes isn't
 * given again. The picks have to stay until it is freed. A tape's songs are read once, when it is opened. reverse goes to each pick's
 * own reading: the view starts behind the last song of the last pick. */
typedef struct picks_view picks_view_t;
picks_view_t *picks_view(const pick_t *p, uint32_t n, bool reverse);
bool          picks_view_next(picks_view_t *v, uint32_t *id);
bool          picks_view_prev(picks_view_t *v, uint32_t *id);
void          picks_view_free(picks_view_t *v);
/* Nobody knows how many songs a pick gives before it has been gone through, so the view counts as it goes: a pick's count is known
 * once the view has left it at the far side from where it came in. The row it stands at is counted from the first song, in a reverse
 * view from the last, and known while the counts of the picks it has been through are. All rows: once every pick has a count. False:
 * not known yet. A scroll bar is drawn from these, and gets exact as the list is looked at. */
bool          picks_view_count(const picks_view_t *v, uint32_t k, uint32_t *n);
bool          picks_view_row(const picks_view_t *v, uint32_t *row);
bool          picks_view_rows(const picks_view_t *v, uint32_t *n);
/* A song came to the library (after it is there) or went (before it is gone): it is run through the picks, and the count of the first
 * one that takes it follows, if it has one. */
void          picks_view_changed(picks_view_t *v, uint32_t id, bool came);
/* The same for all that happened in the library since it last looked (library_changes). next and prev do it by themselves; this is for
 * a screen that only asks for the counts. */
void          picks_view_sync(picks_view_t *v);

/* Written down for the next start, and read again: malloc'd, *n of them. A list of songs is kept without those of a server */
bool     pick_save(const char *path, const pick_t *p, uint32_t n);
pick_t  *pick_load(const char *path, uint32_t *n);

/* ---- the items of a shelf (artists, albums, genres, songs, origins), one after another, both ways ----
 * Nothing is held but the place: an item is read from the card's tables when it is asked for. With picks, only the songs that all of
 * them take (the filter of the library screen), and an item has only those. */
typedef struct pick_rows pick_rows_t;
typedef struct { uint32_t song, n; lib_at_t at, end; } pick_row_t;       /* its first song, how many it has, where it begins and ends */
pick_rows_t *pick_rows(lib_by_t by, const pick_t *all, uint32_t n);      /* the picks are copied */
bool     pick_rows_next(pick_rows_t *v, pick_row_t *out);                /* the item behind where it stands, and it stands behind that then */
bool     pick_rows_prev(pick_rows_t *v, pick_row_t *out);                /* the one before, and it stands before that then */
lib_at_t pick_rows_tell(const pick_rows_t *v);                           /* where it stands */
void     pick_rows_seek(pick_rows_t *v, lib_at_t at);                    /* pick_row_t.at or .end */
void     pick_rows_letter(pick_rows_t *v, char letter);                  /* before the first item under that letter; 0: the first of all */
bool     pick_rows_song(pick_rows_t *v, uint32_t id);                    /* before the item with this song. false: before the first of all */
uint32_t pick_rows_songs(pick_rows_t *v, const pick_row_t *r, uint32_t *ids, uint32_t cap);     /* its songs, cap at most; it stands where it stood */
void     pick_rows_free(pick_rows_t *v);
