#pragma once
/*
 * The library: every .mp3 / .m4a / .opus under /sdcard/TapeDeck/Library/, in any folders.
 *
 * Built for many thousands of songs. Tags are read once and kept in /sdcard/TapeDeck/Tables/songs.tbl (streamdb/flow.h), with what
 * changed since as notes beside it, so boot is one file read.
 * Memory has some 100 bytes a song: what the lists are made and sorted with. Paths and titles are only on the card,
 * the titles once more in their order, in Tables/titles.tbl (streamdb/flow.h): a list by title reads them as they stand there.
 * library_scan() then compares the card with the index in the background: it only opens
 * new or changed files, and everything stays usable meanwhile.
 *
 * Tracks have stable ids (their slot in the index; never reused), so a play queue survives
 * songs being added and removed. The browse order is Artist → Album → track number → title.
 *
 * Songs of a music server can stand among them ("served"): they have no file, only a path that begins with
 * LIB_SERVED, aren't in the index, and are gone after a restart. Their ids are from another range.
 *
 * Several files can be the same song: they share a track ID (lib/song_id.h), and songs and the shuffled queue have only the best of
 * them, while an album has all its songs. Every file that comes gets a line in Sync/<device>/songs.tsv, which is only added to: there the IDs outlive the index.
 *
 * Portable C; thread-safe on the device.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <strings.h>

#ifdef __cplusplus
extern "C" {
#endif

#define LIB_NONE UINT32_MAX
#define LIB_PATH_MAX 384                 /* a song's path with the card's root, and its end */
#define LIB_BESIDE (LIB_PATH_MAX + 16)   /* a file beside a song: its path with another ending */
#define LIB_TITLE_MAX 128
#define LIB_ROOM ((char[LIB_TITLE_MAX]){ 0 })       /* for a title that is used at once: good to the end of the block */
#define LIB_SERVED "sub:/"               /* "sub:/<album>/<song>", with the server's ids */

typedef struct {
    uint32_t id;
    char     path[LIB_PATH_MAX];
    char     title[128], artist[128], album[128], genre[64];
    uint16_t track_no, track_total;
    uint32_t duration_ms;
    uint32_t sample_rate;
    uint8_t  channels;
    uint8_t  format;         /* media_fmt_t */
    bool     has_art, partial;
    bool     ours;           /* recorded or made here: it can be labelled */
    bool     served;         /* on a music server: has to be streamed */
    uint8_t  from;           /* media_from_t: how it got here */
    uint16_t year;           /* it came out, as its file says; 0: that doesn't say. For others: library_year */
    char     place[64];      /* where, as it was labelled; served: the server's id of its cover */
    uint64_t size;
    uint32_t plays;          /* of the song, whichever of its files it was; see library_heard */
    int64_t  mtime;          /* only compared, never shown: see dir_t in library.c. served: a number for the server, see library_served_by */
} lib_track_t;

typedef struct {
    bool     whole;             /* the last scan read all of the card: what isn't in the library isn't there */
    bool     scanning;
    uint32_t added;          /* songs read by this (or the last) scan */
    uint32_t removed;
    uint32_t unreadable;     /* files that look like music but couldn't be read */
    uint32_t too_long;       /* skipped: path over 255 bytes */
    bool     full;           /* out of memory for more songs */
    uint64_t bytes;          /* what the songs' files take, as this (or the last) scan found them */
    uint32_t again;          /* how often this (or the last) scan began anew, because something else changed a folder it was in */
    uint32_t same;            /* songs that were as the last look had left them: no other table was asked */
} lib_status_t;

/* Loads the index and scans. lib_dir: folder to scan; index_path: cache file (NULL = none). 0 on success. */
int      library_init_at(const char *lib_dir, const char *index_path);
int      library_init(void);                 /* device: loads the index only; call library_scan() next */
/* Brings the library up to date with the card. Can take minutes for a large new library, so give it a
 * task of its own. tick (may be NULL) runs before each file is looked at and may block. 0 on success. */
int      library_scan(void (*tick)(void));
/* told by the scan of every song that wasn't in the library: something put it on the card. Not of the deck's own recordings, and
 * not while there was nothing in the library: a first look at a card, or a rebuilt index */
void     library_on_new(void (*fn)(const lib_track_t *t));
void     library_status(lib_status_t *out);

uint32_t library_count(void);
/* How long all songs play, each once, without soundscapes. The scan adds that up, as it looks at each of them anyway: 0 before the first has
 * come to its end */
uint64_t library_ms(void);
/* pos-th track in browse order. false if out of range. */
bool     library_at(uint32_t pos, lib_track_t *out);
bool     library_get(uint32_t id, lib_track_t *out);         /* path, title and size come from the card: "" and 0 if that can't be read */
/* Where its file is, from the card. out: LIB_PATH_MAX. Returns out; "" if the id is unknown, the song has been gone for some time, or the
 * card can't be read */
const char *library_path(uint32_t id, char *out);
bool     library_is_at(uint32_t id, const char *path);       /* that is its file, or was. Without the card, like library_find */
uint64_t library_path_hash(uint32_t id);     /* FNV-1a of its path */
uint32_t library_pos_of(uint32_t id);        /* browse position, LIB_NONE if gone. It counts its way there: library_in and library_order are for the usual questions */
uint16_t library_year(uint32_t id);          /* 0: its file doesn't say, or hasn't been asked yet: the next scan does. Without the card */
bool     library_in(uint32_t id);            /* it is there, and in the lists */
int      library_order(uint32_t a, uint32_t b);      /* which comes first in browse order: below 0, a */
uint32_t library_add(const char *path);      /* after a recording is saved; returns id */
uint32_t library_add_copied(const char *path);       /* the same, of a music server's file. It stays as it was there, so that is noted beside the index */

uint32_t library_remove_all(char *const *paths, uint32_t n);   /* the same for many, with the index written once; returns how many it knew */
bool     library_remove(const char *path);   /* before a file is deleted: nothing can start to play it any more */
/* Another title and place for a song, which keeps its id. written: the file has them now as well, so its new size
 * and time are taken in and it isn't read again. */
bool     library_label(const char *path, const char *title, const char *place, bool written);
/* ---- a music server's songs ---- */
/* Its catalogue, some at a time: begin, serve …, end. Songs that were there before keep their ids; those not
 * mentioned since begin are gone after end. serve returns how many it could take: fewer than n, memory is full. */
void     library_serve_begin(void);
uint32_t library_serve(const lib_track_t *t, uint32_t n);     /* path, title, artist, album, genre, place, track_no, duration_ms, size, format, mtime */
uint32_t library_serve_has(const char *path);        /* its id if it was served since begin, else LIB_NONE */
void     library_serve_end(void);
void     library_unserve(void);              /* all gone, until they are served again */
uint32_t library_served_by(uint32_t id);     /* which server that was, also when the song is gone. 0: none */
bool     library_served(uint32_t id);        /* whether it still is there or not */
uint32_t library_served_ids(uint32_t **ids);         /* all of them, in browse order, malloc'd. Returns how many */
uint32_t library_served_count(void);         /* library_count has them as well */
/* ---- songs that another Tape Deck of the group has (server/decks.h) ----
 * They are served ones, too, but apart from the music server's, and what is said of served songs above (begin to served_count) is only about the
 * server's, but for library_served, which is about both. They are in the library's tables on the card as its own songs are, so they are there
 * at the start, and there may be tens of thousands. Their path is LIB_LENT and the track ID, which is the one they have on that deck, and their
 * mtime which deck's they are, from 1 to LIB_DECKS. One that is on this card as well is passed over by all lists, and not counted. */
#define LIB_SERVER_IDS 131072                /* a music server's songs have ids from here, all others smaller ones */
#define LIB_LENT  LIB_SERVED "~deck/"
#define LIB_DECKS 16                         /* library_served_by: up to here it is a deck; a music server's are larger */
/* What a deck's list says: begin; for each of its songs lend, or lend_not for one it has no more; end. whole: the list is read from its beginning,
 * and songs of that deck that it doesn't have are gone at the end, if that says ok. Else it is what was added to it since. After the lists of all
 * decks: done, which puts what is new in its places and writes it down; all: every deck's list is known, and a song that is in none is gone.
 * One task at a time. false: memory is full */
bool     library_lend_begin(uint32_t place, bool whole);
bool     library_lend(const lib_track_t *t, uint64_t file);                     /* path, title, artist, album, genre, track_no, year, duration_ms, size, format. file: the ID its file has there */
void     library_lend_not(const char *track);
void     library_lend_end(bool ok);
void     library_lend_done(bool all);
bool     library_lend_waits(void);           /* a table was damaged, or the power went before they were written: done is to be called, or some are in no list */
/* How far each list was read is kept with the songs: at: so many bytes; mark: of what was there then. No name: nobody has that place */
typedef struct { char name[40]; uint32_t at; uint64_t mark; } lib_lender_t;
void     library_lender(uint32_t place, lib_lender_t *out);
void     library_lender_set(uint32_t place, const lib_lender_t *to);
bool     library_lent(uint32_t id);
uint32_t library_lent_count(void);
uint32_t library_lent_after(uint32_t from);  /* as library_lent_next, without what is on the card of it */
#define LIB_DECK_NAME 40
void     library_lend_name(uint32_t place, const char *name);                   /* who that is; place 0: this deck. "": nobody */
bool     library_deck(uint32_t place, char name[LIB_DECK_NAME]);                /* false: nobody. In no group there is nobody at all */
uint32_t library_on(uint32_t id);                                               /* bit 0: this deck has it; bit 1 to LIB_DECKS: those places. Two bytes a song, and none where there is no group. A music server's: 0 */
uint32_t library_decks(void);                /* the places that have songs, as bits like those of library_on, without 1: as of the last library_lend_done */
uint32_t library_lent_next(uint32_t from, uint64_t *file, uint32_t *ms);        /* the first one from this id on, LIB_NONE: that was all. from: 0 at first */
/* The songs that are on this card, each once, in browse order; malloc'd. Returns how many */
uint32_t library_card_songs(uint32_t **ids);
uint32_t library_card_files(uint32_t **ids);  /* and the karaoke copies beside their songs (library_aside) */
bool     library_track(uint32_t id, char *track);      /* its song's ID: SONG_ID_TEXT */
/* Which of them the browser and the queue of "everything" have. With both, a served song that is on the card too is left out.
 * Set at first: both. */
typedef enum { LIB_CARD = 1, LIB_SERVER, LIB_BOTH } lib_from_t;
void       library_show(lib_from_t from);
lib_from_t library_shown(void);

/* false: the title is one the recorder made up (a date, "Track 07"), or nobody knows the artist */
bool     library_named(uint32_t id);
uint32_t library_of_format(uint8_t format, bool lent, uint32_t **ids);   /* media_fmt_t; on the card, in browse order, malloc'd. lent: and those that other decks lend. Returns how many */

/* Recordings from a phone (.m4a, .opus) that are there more than once: same artist and title, and as long to
 * 3 s, or cut short while the other is complete. keep: the best of them: complete, then .m4a (nothing was lost
 * in it), then the larger file. malloc'd; returns how many could go. */
typedef struct { uint32_t drop, keep; } lib_double_t;
uint32_t library_doubles(lib_double_t **out);

/* ---- shelves: songs put together by artist, album and so on ---- */
typedef enum { LIB_BY_ARTIST, LIB_BY_ALBUM, LIB_BY_GENRE, LIB_BY_SONG, LIB_BY_PLAYS, LIB_BY_ORIGIN } lib_by_t;      /* PLAYS: the songs that were played, most often first. ORIGIN: media_from_t, in that order */
typedef struct { uint32_t first, count; } lib_group_t;       /* a run of lib_shelf_t.ids */
typedef struct {
    lib_by_t     by;
    uint32_t    *ids, n;     /* songs, group after group */
    lib_group_t *g;          /* NULL for LIB_BY_SONG and _PLAYS: every song is its own */
    uint32_t     ng;         /* items on the shelf */
} lib_shelf_t;
/* Groups songs, A–Z ("The Beatles" under B; no name last). within: only these songs (n of them), which
 * is how an artist opens into albums; NULL = every file on the card. An album is its name plus its folder, so
 * compilations stay together and two "Greatest Hits" stay apart; of a radio station's songs the name is enough. LIB_BY_SONG sorts all of it by
 * title, and keeps the order of `within`. Free with library_shelf_free. */
bool     library_shelf(lib_by_t by, const uint32_t *within, uint32_t n, lib_shelf_t *out);
bool     library_shelf_shown(lib_by_t by, lib_shelf_t *out);      /* of what library_show says, each song once */
uint64_t library_mark(void);                                      /* made of what such shelves are made of: as long as it is the same, they are. Plays aren't in it, nor who else has a song */
void     library_news(uint32_t of[2]);                            /* for the log: how many changes to songs there were, and how often songs of others came or went */
void     library_shelf_free(lib_shelf_t *s);
/* The songs of item i: a pointer into s->ids, count in *n. */
const uint32_t *library_shelf_songs(const lib_shelf_t *s, uint32_t i, uint32_t *n);
/* What item i is filed under ("" = no name). */
const char *library_shelf_name(const lib_shelf_t *s, uint32_t i, char *out);      /* out: LIB_TITLE_MAX. Returns it */
/* First item under a letter ('A'..'Z') or after it; anything else = the start. */
uint32_t library_shelf_letter(const lib_shelf_t *s, char letter);

/* Names are filed like in record shops: The Cure under Cure. An artist who is spelled both ways in the tags, or in other capitals, is one
 * artist, and library_text, library_get and the shelves say the name the way most of the songs have it. The tags stay as they are. */
static inline const char *library_file_under(const char *name) { return strncasecmp(name, "the ", 4) ? name : name + 4; }
static inline bool library_same_name(const char *a, const char *b) { return a == b || !strcasecmp(library_file_under(a), library_file_under(b)); }

/* A song's text without copying it: stays valid until library_init. "" if the id is unknown. */
typedef enum { LIB_ARTIST, LIB_ALBUM, LIB_GENRE, LIB_FOLDER, LIB_PLACE, LIB_COVER } lib_text_t;      /* FOLDER: its file's, without the / at the end. COVER: a served one's */
const char *library_text(uint32_t id, lib_text_t what);
uint8_t     library_format(uint32_t id);                        /* media_fmt_t */
bool        library_scape(uint32_t id);                         /* a soundscape, no song */
/* Its title, from the card. Songs beside each other in LIB_BY_SONG are read together. out: LIB_TITLE_MAX. Returns it */
/* Those that are in the table, from first to last: much faster than one by one. Not the ones that came just now or are a server's */
void library_titles(void (*on)(void *arg, uint32_t id, const char *title), void *arg);
void library_paths(void (*on)(void *arg, uint32_t id, const char *path), void *arg);        /* and their paths, a folder's together */
const char *library_title(uint32_t id, char *out);
void library_first(bool on);                /* somebody waits for what this task does with all the songs: whoever calls library_let_pass stands aside until false. No lock of the library's is held */
void library_let_pass(void);                /* between two songs of a long work in the background */
void library_reading(bool on);              /* many titles will be asked for, until false: the file stays open meanwhile */
bool     library_has(uint32_t id);           /* still there */
const char *library_from_name(uint32_t id);     /* where it came from, as the LIB_BY_ORIGIN shelf names it: "Radio", "Imported", … */
/* Whether its folder has songs of its album only, so that a cover.jpg there is that album's. Several discs are one album, and songs that
 * don't say which can be of any. artists: they are of several; may be NULL */
bool     library_own_folder(uint32_t id, bool *artists);
uint32_t library_album_next(uint32_t id, uint32_t from);     /* the songs of its album and artist in its folder, from this id on, itself among them. LIB_NONE: no more */
uint32_t library_find(const char *path);     /* id of a file, LIB_NONE if it isn't in the library */
/* The same recording after the workbench changed its format: the name with another ending. */
uint32_t library_find_any(const char *path);
uint32_t library_find_song(const char *artist, const char *title);   /* the first of that name */

/* ---- one song, several files ---- */
/* Its files, the best first: on the card before a server's, whole, lossless, then the higher bitrate, then the one that was there
 * first. malloc'd; returns how many, 1 for most songs. */
uint32_t library_files(uint32_t id, uint32_t **ids);
uint32_t library_karaoke(uint32_t id);       /* the copy of this song with the voice apart, or LIB_NONE; it comes last among library_files */
bool     library_aside(uint32_t id);         /* such a copy, and the song itself is here too: only its own shelf shows it */
uint32_t library_elsewhere(uint32_t id);     /* a lent song: the same one on this card or on the connected music server, or LIB_NONE */
/* As text: SONG_ID_TEXT and FILE_ID_TEXT long. "" for what isn't there, and for a server's file */
void     library_ids(const char *path, char *track, char *file);
uint32_t library_find_track(const char *track);      /* the best file of the song with this ID */
/* dst was made from src and has just been added. same: only in another format, so it is the same song. Else another one */
void     library_made_from(const char *dst, const char *src, bool same);
/* ---- songs for which something is made (work/slicer.h, work/listener.h, work/twins.h) ---- */
/* When the files came, of those of which it is known: their IDs, going up, and for each a number that is larger for a later one.
 * Reads all of songs.tsv. Both malloc'd, returns how many */
uint32_t library_came(uint64_t **file, uint32_t **at);

/* The next song on the card with an id from `from` on; no soundscapes. LIB_NONE: no more. Ids only grow, so going on from the last
 * one finds what came since */
uint32_t library_next_file(uint32_t from, uint64_t *file, uint32_t *ms);
uint32_t library_files_between(uint32_t from, uint32_t to);          /* how many such files have ids from `from` up to, but not, `to` */
/* What a song is known by wherever it is: its song, made of the track ID and the same for all its files (0: it has none yet), and its
 * file. And the best file of a song */
uint64_t library_song_key(uint32_t id);
uint64_t library_file_key(uint32_t id);
uint32_t library_of_song(uint64_t key);
uint64_t library_song_now(uint64_t key);     /* what that song is known by since it turned out to be another one, too (library_same); else the same key */
uint32_t library_of_file(uint64_t file);     /* its id, LIB_NONE if it isn't here any more */
/* The same for many: file goes up. Reads the table of them once from its beginning to its end, where one by one is a look into it each */
void     library_of_files(const uint64_t *file, uint32_t n, uint32_t *id);
bool     library_one_song(uint64_t a, uint64_t b);   /* files of the same song */
/* These two files sound the same: their songs become one, the one that was here first. Every file stays where it is, and nothing of
 * the files is written anew: the pair goes into Tables/same.notes. False if one of
 * them isn't here any more, or if they are to stay two: recordings from a microphone, and what the workbench changed */
bool     library_same(uint64_t a, uint64_t b);
void     library_keep(void);                 /* writes the pairs down, if there are new ones */
/* How the song came here first: written down once, and copying or converting it changes nothing. false: nobody knows */
typedef struct { uint8_t what; char from[64], when[24], device[40]; } lib_origin_t;      /* media_from_t; the station, the phone; ISO, "" if unknown */
bool     library_origin(uint32_t id, lib_origin_t *out);

/* A song was played (history_played_all, history_on_played): counts it, and keeps when it was last heard for shuffling. order: a larger
 * number is later, 0 is just now. If its file is gone, track (its ID) finds another, and without one the names do.
 * Not kept in the index: History has it. */
void     library_heard(const char *path, const char *track, const char *artist, const char *title, uint32_t order);
void     library_played(const char *path, const char *track, const char *artist, const char *title, uint32_t order, uint32_t times);   /* the same, all its plays at once; order: of the last */
void     library_unheard(void);              /* forgets it for every song: all of the history comes next, through library_played */
void     library_heard_done(void);           /* that was all of it: it is summed up, and counts from now on. Until then the songs are as they were before */

/* Play queue of every track shown: browse order, or shuffled with `first` (id) kept first.
 * Shuffled: songs never heard, then those heard longest ago, loosely: a song comes at most three eighths
 * of the list early, so in a long list what was heard last stays out of the first half.
 * Fills up to cap ids, returns how many. */
uint32_t library_queue(uint32_t *ids, uint32_t cap, bool shuffle, uint32_t seed, uint32_t first);
/* Puts a list of songs in playing order, in place: as it is, wherever `first` is in it, or
 * shuffled with `first` at the front. Drops songs that are gone; returns how many are left. */
uint32_t library_arrange(uint32_t *ids, uint32_t n, bool shuffle, uint32_t seed, uint32_t first);
/* Every song that is shown, one after another in browse order, without a list of them: for play_queue.h. A song that is there more than
 * once comes once: its best file, or `first` if that is one of them. Free it when done. */
/* What came to the library and what went or became another song, since `*since`, which is brought up to now (0 at first: since the
 * start). Returns how many are in out; LIB_NONE: more than are kept or than cap, so whatever was counted has to be counted anew */
typedef struct { uint32_t id; bool came; } lib_change_t;
uint32_t library_changes(uint32_t *since, lib_change_t *out, uint32_t cap);
typedef struct lib_all lib_all_t;
lib_all_t *library_all(bool shuffle, uint32_t first);
/* The songs that are shown in the order of a shelf, item after item, from tables on the card: library_all_next, _prev, _end, _free.
 * LIB_BY_PLAYS: as LIB_BY_SONG */
lib_all_t *library_by(lib_by_t by);
void       library_all_aside(lib_all_t *a);                     /* with those library_aside is true for; library_by(LIB_BY_ORIGIN) has them */
typedef struct { uint32_t i, j; } lib_at_t;                     /* a place in such a list, as long as it is open */
lib_at_t   library_all_tell(const lib_all_t *a);
void       library_all_seek(lib_all_t *a, lib_at_t at);
void       library_all_letter(lib_all_t *a, char letter);      /* before the first filed under 'A'..'Z' or later; 0: before the first of all */
bool       library_all_song(lib_all_t *a, uint32_t id);        /* before this song. false: it isn't among them, and it stands somewhere */
bool       library_together(lib_by_t by, uint32_t a, uint32_t b);  /* on that shelf they are on one item */
const char *library_item_name(lib_by_t by, uint32_t id, char *out);        /* what that item is filed under; out: LIB_TITLE_MAX */
bool       library_all_next(void *all, uint32_t *id);           /* fits queue_next_fn */
bool       library_all_prev(void *all, uint32_t *id);           /* the one before where it stands; library_all_next gives that one again */
void       library_all_end(lib_all_t *a);                       /* behind the last one */
void       library_all_free(lib_all_t *a);
/* Where a song plays on a shuffled tape, 0 … UINT32_MAX: its own place, the same whatever else is on the tape, so songs can be added
 * and taken off without the others moving. Songs never heard come first, then those heard longest ago, loosely: a song comes at most
 * three eighths of the tape early. Another seed is another shuffle.
 * often: the other way round. Of the songs left on the tape each is the next one as many times more likely as it was played more often. */
typedef struct lib_shuffle lib_shuffle_t;
lib_shuffle_t *library_shuffle(uint32_t seed, bool often);
uint32_t   library_shuffle_pos(void *shuffle, uint32_t id);     /* fits queue_pos_fn */
void       library_shuffle_free(lib_shuffle_t *s);
uint32_t library_probe_count(void);          /* files probed since init (tests: index hits) */

#ifdef __cplusplus
}
#endif
