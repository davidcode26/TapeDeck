#pragma once
/*
 * Music from a server in the house: finds it, and plays or copies what it has. Either it speaks Subsonic (server/subsonic.h, found by
 * minimdns/mdns_ask.h, wants a login), or DLNA (server/dlna.h, no login; it is known by its udn, and looked for when it has moved).
 *
 * It is the user who connects and disconnects. While connected, the Wi-Fi is held, and the server's songs stand in the library as
 * "served" ones (lib/library.h): the player streams them (radio/radio.h). Its playlists are the sv_tape ones. Disconnected, they
 * are gone, and the Wi-Fi may go off; a tape keeps its lines, and has the songs again next time. The deck starts disconnected.
 *
 * Copying puts the files as they are on the server into the library, if it gives them out; else what it streams. A playlist
 * becomes a tape; a tape's served songs are copied, and it lists the files from then on. One task asks for what the screen shows, another copies. Copying keeps out of
 * the way: not while recording, and it steps back when playback's lead shrinks. An interrupted file goes on where
 * it was, if the server can do that. The list of what to copy isn't kept over a power cut.
 *
 * Changes are announced as TD_EVT_SERVER (td_server_ev_t). Login and address are in the deck's flash, not encrypted.
 */
#include "radio/fetch.h"
#include "server/subsonic.h"

#define SV_SERVICE "_subsonic._tcp.local"
#define SV_QUEUE   100

typedef enum { SV_FIND, SV_LOGIN, SV_ALBUMS, SV_SONGS, SV_COVER, SV_LIBRARY, SV_TIDY, SV_KINDS } sv_ask_t;
typedef enum { SV_FINE, SV_BUSY, SV_NO_WIFI, SV_NO_ANSWER, SV_NO_SERVER, SV_WRONG_LOGIN, SV_NO_TOKEN, SV_NO_MEMORY, SV_STOPPED } sv_state_t;    /* NO_SERVER: something else answers there */
typedef enum { SV_NEWEST, SV_BY_ARTIST, SV_BY_NAME, SV_FREQUENT, SV_RECENT, SV_STARRED, SV_RANDOM, SV_SORTS, SV_PLAYLISTS = SV_SORTS, SV_SEARCH } sv_list_t;
typedef struct { char name[64], where[140]; sub_server_t s; } sv_found_t;     /* s: without a login. s.udn[0]: DLNA. url "": it hasn't said yet */

void       sv_init(void);
sv_state_t sv_state(sv_ask_t what);

/* ---- which one ---- */
void       sv_find(void);
int        sv_found_count(void);
bool       sv_found(int i, sv_found_t *out);
bool       sv_server(char *name, size_t cap, sub_server_t *out);           /* the one in use; false: none. Both may be NULL */
void       sv_login(const char *name, const sub_server_t *s);              /* it is in use once that has worked */
void       sv_tried(char *name, size_t cap, sub_server_t *out);            /* by sv_login, last */
void       sv_forget(void);
void       sv_save(void);                                                  /* for the event task, when TD_EVT_SERVER says so */

/* ---- connected or not ---- */
void       sv_connect(void);                                               /* to the one in use; a login that has worked does it too */
void       sv_disconnect(void);                                            /* stops copying as well */
bool       sv_connected(void);                                             /* sv_state(SV_LIBRARY): BUSY while its songs come in. What went wrong is tried again */
int        sv_tape_count(void);                                            /* its playlists, those with songs */
bool       sv_tape(int i, char *name, size_t cap);
uint32_t   sv_tape_songs(int i, uint32_t **ids);                           /* malloc'd, for the library */
uint32_t   sv_tape_named(const char *name, uint32_t **ids);                 /* the one of that name, for lib/pick.h; 0 and NULL: there is none, or it isn't connected */
bool       sv_tape_get(int i, sub_album_t *out);                           /* for sv_get */

/* ---- tapes with songs this server no longer has ---- */
/* Asks for all of its songs again, then looks through the tapes; sv_state(SV_TIDY). Only what was put on them from this server
 * counts. A song it has under another id now (or that is on the card), by artist and title, isn't gone but moved. */
void       sv_tidy_look(void);
bool       sv_tidy(void);                                                  /* takes the gone ones off, and lists the moved ones where they are. false: not looked yet */
int        sv_tidy_count(int *moved);                                      /* gone */
bool       sv_tidy_gone(int i, char *text, size_t cap, int *tapes);        /* "Artist - Title" */

/* ---- for the tuner's task: these wait ---- */
/* raw: the file as it is; else as an MP3, which some have to make first, from that second on. CANT_PLAY: it can't be had like that */
fetch_t    sv_song_url(char *out, size_t cap, const char *song, bool raw, uint32_t from_s, bool (*go_on)(void *), void *arg);
void       sv_song_lost(void);                                             /* it didn't answer there */
bool       sv_can_start_at(void);                                          /* from_s works */

/* ---- covers of served songs ---- */
/* 1: this file has it, 0: it has been asked for, TD_EVT_SERVER says when it is there; -1: there is none */
int        sv_cover(const char *cover, char *path, size_t cap);

/* ---- what it has ---- */
bool       sv_has(sv_list_t what);                                         /* a DLNA server's albums are sorted here, from the library: not in every way */
void       sv_ask_albums(sv_list_t what, const char *words);
int        sv_album_count(void);
bool       sv_album(int i, sub_album_t *out);
void       sv_open(const sub_album_t *a);
int        sv_song_count(void);
bool       sv_song(int i, sub_song_t *out, bool *here);                    /* here: on the card already */

/* ---- copying ---- */
typedef enum { GET_NO, GET_WAITING, GET_RUNNING, GET_DONE, GET_FAILED } get_state_t;
typedef enum { GET_GOES, GET_HOLD_REC, GET_HOLD_PLAY, GET_HOLD_WIFI } get_hold_t;
typedef enum { GET_FINE, GET_NO_WIFI, GET_NO_ANSWER, GET_LOGIN, GET_CARD, GET_FULL, GET_NOT_GIVEN } get_trouble_t;     /* NOT_GIVEN: not at all, or in nothing we can play */
typedef struct {
    bool          busy;
    get_hold_t    hold;
    get_trouble_t trouble;                  /* the last there was */
    char          title[96];
    uint16_t      no, of;                   /* in this album */
    uint16_t      permille;                 /* of this song */
    uint16_t      waiting;                  /* albums and songs after this one */
    uint16_t      got, had, failed;         /* songs, since it began */
} get_info_t;
bool        sv_get(const sub_album_t *a, const sub_song_t *s);              /* s NULL: all of it. false: the list is full, or no memory. a->list without an id: the tape a->name of the card */
bool        sv_keep(uint32_t id);                                             /* a served song of the library, to where its album would go; not if it's there */
void        sv_get_stop(void);                                              /* and forgets the rest */
get_state_t sv_get_state(const sub_album_t *a, const char *song);           /* song NULL: the album */
void        sv_get_info(get_info_t *out);
