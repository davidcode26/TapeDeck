#pragma once
/*
 * A long list of radio stations: those of a country, or of a kind of music, as the directory at radio-browser.info sends them, the
 * most listened to first. A country may have 13,000, in an answer of 15 MB: it is taken in as it comes, only what a deck needs is
 * kept (some 120 bytes a station), and that is a text file on the card, so that it is asked for once.
 * In memory it is in pieces that never move: one task adds to it while others read. Portable C, host-tested.
 */
#include "audiofiles/bigfile.h"
#include "musicweb/stations.h"
#include "webtext/webtext.h"
#include <stdatomic.h>

#define SL_PIECE  65536u
#define SL_PIECES 64                        /* 4 MB: twice the largest there is */
#define SL_MOST   24000                     /* stations; the United States have 12,900 */
#define SL_GROUPS 300                       /* kinds of music, states: those with the most stations */

typedef struct {
    char       *piece[SL_PIECES];
    int         pieces;
    size_t      used;                       /* of the last one */
    uint32_t   *at;                         /* where each begins: piece << 16 | bytes */
    atomic_uint n;                          /* so many are whole, and stay as they are */
    uint32_t   *seen;                       /* of their addresses, while it is filled: each once */
} sl_t;

bool sl_begin(sl_t *l);                     /* an empty one. false: no memory */
void sl_free(sl_t *l);
bool sl_add(sl_t *l, const station_t *s, const char *code, const char *state);   /* false: it is there already, or no room */
bool sl_station(const sl_t *l, uint32_t i, station_t *out);      /* place: its state */
bool sl_code(const sl_t *l, uint32_t i, char out[3]);            /* its country's */

/* ---- which of them ---- "": any */
typedef struct { char code[3], state[48], genre[48]; } sl_where_t;
#define SL_NONE "-"                         /* as a state or a genre: of those that have none */
bool sl_fits(const sl_t *l, uint32_t i, const sl_where_t *w);
uint32_t sl_pick(const sl_t *l, const sl_where_t *w, uint32_t *out, uint32_t cap);       /* their numbers */
/* What those are divided into, the largest first; the last one may be SL_NONE */
typedef enum { SL_COUNTRY, SL_STATE, SL_GENRE } sl_by_t;
int  sl_groups(const sl_t *l, const sl_where_t *w, sl_by_t by, area_t *out, int max);     /* a country's name is its code */

/* ---- the directory ---- */
typedef struct { sl_t *l; station_t now; char code[3], state[48]; bool hls, ok, video; } sl_found_t;
void sl_found_pair(void *ctx, const char *key, const char *value);       /* for web_json_begin; HLS stations too */
int  sl_url_country(char *out, size_t cap, const char *code);
int  sl_url_genre(char *out, size_t cap, const char *genre);
int  sl_url_name(char *out, size_t cap, const char *part);      /* all whose name has this in it, wherever they are */
int  sl_url_popular(char *out, size_t cap);
int  sl_url_countries(char *out, size_t cap);                    /* its answers: st_areas_pair, in that order */
int  sl_url_genres(char *out, size_t cap);

/* ---- the card ---- a file is only taken if it is whole. when: the time it was asked for, 0: not known */
bool sl_save(const char *path, const sl_t *l, int64_t when);
bool sl_load(const char *path, sl_t *l, int64_t *when);          /* into an empty one */
bool sl_save_areas(const char *path, const area_t *a, int n, int64_t when);
int  sl_load_areas(const char *path, area_t *a, int max, int64_t *when);         /* how many; 0: none */
