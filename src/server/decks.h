#pragma once
/*
 * Songs that are on another Tape Deck of the group (docs/SYNC.md, 7). Each deck has a music server of its own (server/own.h). What the
 * others have that isn't on this card stands in the library as "lent" songs (lib/library.h), under the track ID it has there. So
 * history, tapes and search find them like any other. The lists are kept, so the songs of a deck that isn't here now stay, only paler;
 * they go when this one leaves the group.
 *
 * Each deck writes down its own songs in Sync/<deck>/have.tsv, and that travels as the history does (net/share): this one also has the
 * songs of a deck it has never met, if a third one has. An older version is asked for its list instead (Tables/lent-<deck>.tsv).
 *
 * Their slices (lib/slicebook.h) are fetched, too, a few songs at a time: then such a song is recognized when it is on in the room (audio/ear).
 *
 * To be played, a song's file is fetched as it is, all of it, into TapeDeck/.lent, and then it is a file like any other: every format,
 * winding, cross-fades. It can be begun before (decks_early). The next one is fetched while one plays. Only the last few stay, until the deck restarts: nothing is
 * copied into the library.
 */
#include "audiofiles/bigfile.h"
#include "audiofiles/media_read.h"
#include "lib/library.h"
#include "net/group.h"

/* For the group's asking task: who is there now, and their login. Asks them what they have, if that has changed. sure: nobody can be
 * there, as there is no network; else whoever is missed only once is still counted. true: the library has changed */
void decks_found(const group_peer_t *peer, int n, const char *pass);            /* these are there, at once; decks_look does the rest, which may take long */
bool decks_look(const group_peer_t *peer, int n, const char *pass, bool sure, bool (*go_on)(void));
void decks_write(void);                      /* the same task, before: what has changed on this card goes into its own list */
uint32_t decks_own(void);                    /* changes with that */
bool decks_written(void);                    /* all its songs are in there; server/own tells the others, who needn't ask for them then */
bool decks_forget(void);                     /* it has left the group: their songs go, and the lists. true: there were some */
void decks_none(void);                       /* it is in no group. One of these two is said at the start */
void decks_expect(void);                     /* it is in a group: there may be lists, which decks_look is going to read */
bool decks_ready(void);                      /* they have been read, or it was said that there are none. Until then slices may be of a song that isn't known yet */
#define DECKS_PATH 128
bool decks_reach(uint32_t id);               /* a lent song: is a deck that has it there, or can it be woken (net/near.h)? */

bool decks_reach_name(const char *name);     /* the same of a deck by its name (library_deck). This one: always */

/* Lent songs for the workbench, apart from what the player wants (work/listener.h). Is the deck there now that has it? No deck is woken for this */
bool     decks_here(uint32_t id);
bool     decks_makes(uint32_t id);           /* does that one make the slices of its songs itself? false: it has said that it doesn't, as the boards do */
/* What the others say without being asked (group_heard). true: that is news, so the group is to look again. Any task */
bool     decks_heard(const char *name, bool here);
void     decks_asking(void);                 /* the asking task, before it looks who is there: who has left before now may be back */
bool     decks_doubt(void);                  /* somebody was missed the last time, and counts once more: look again soon */
uint32_t decks_there(void);                  /* another number: one has come or gone */
/* Fetches such a song's file, in the caller's task: to is the path without its ending, path gets the whole of it, and the caller deletes the file.
 * Any task, but not more than two at a time: a deck answers three, and one is for playing. false: it didn't come, or on said to stop */
#define DECKS_BORROW 2
bool     decks_borrow(uint32_t id, const char *to, char path[DECKS_PATH], bool (*on)(void *arg), void *arg);

typedef enum { DECKS_COMING, DECKS_HERE, DECKS_GONE } decks_song_t;      /* GONE: nobody who has it answered */
/* The player's: these two are wanted, the first one first; LIB_NONE: none. One that was GONE is tried again. Ones that aren't lent are left out */
void         decks_want(uint32_t now, uint32_t next);
decks_song_t decks_song(uint32_t id, char path[DECKS_PATH]);              /* path: only if it is HERE */

/* A song that is COMING, played before all of it is there: MP3, FLAC, WAV, and M4A if what is in it stands at its beginning. Ready: so much
 * has come that it can go on from ms to its end if the rest comes as fast. Somewhere in the middle: not FLAC, which is searched all over for
 * that. Any task */
typedef struct decks_early decks_early_t;
#define DECKS_LOST UINT64_MAX
extern const bf_source_t decks_early_file;                /* its ctx: what decks_early gave; closing it gives that back */
bool           decks_early_ready(uint32_t id, uint32_t ms);
decks_early_t *decks_early(uint32_t id, media_fmt_t *fmt);  /* NULL: not ready */
uint64_t       decks_early_have(void *early);              /* so many bytes of it; its size: all; DECKS_LOST: no more is coming, not for this one */
bool           decks_early_enough(const decks_early_t *e, uint64_t at);     /* as ready, from this byte on */
void           decks_early_tell(void (*more)(void));       /* called whenever there is more, or it is lost; by the task that fetches */
