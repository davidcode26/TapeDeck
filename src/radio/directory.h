#pragma once
/* TD_NO_RADIO: no stations to look up or to save on the boards (src/CMakeLists.txt) */
#include <string.h>
/*
 * Finding stations: the directory at radio-browser.info, asked by a task of its own, and the stations saved on the
 * card (stations.m3u). What it is told is the words searched for and which station is being listened to, as it asks all
 * its users to. Results are announced as TD_EVT_STATIONS.
 */
#include "musicweb/stations.h"

typedef enum { DIR_STATIONS, DIR_COUNTRIES, DIR_STATES, DIR_KINDS } dir_list_t;
typedef enum { DIR_IDLE, DIR_BUSY, DIR_NO_WIFI, DIR_FAILED } dir_state_t;

#ifndef TD_NO_RADIO
void        dir_ask(dir_list_t what);        /* with the query as it is now; a newer question replaces an older one */
#else
static inline void        dir_ask(dir_list_t what) { (void)what; }
#endif
#ifndef TD_NO_RADIO
dir_state_t dir_state(dir_list_t what);
#else
static inline dir_state_t dir_state(dir_list_t what) { (void)what; return DIR_IDLE; }
#endif
#ifndef TD_NO_RADIO
int         dir_count(dir_list_t what);
#else
static inline int         dir_count(dir_list_t what) { (void)what; return 0; }
#endif
#ifndef TD_NO_RADIO
bool        dir_station(int i, station_t *out);
#else
static inline bool        dir_station(int i, station_t *out) { (void)i; (void)out; return false; }
#endif
#ifndef TD_NO_RADIO
bool        dir_area(dir_list_t what, int i, area_t *out);
#else
static inline bool        dir_area(dir_list_t what, int i, area_t *out) { (void)what; (void)i; (void)out; return false; }
#endif

typedef struct { st_query_t q; char country[48]; } dir_where_t;          /* country: the full name of q.code */
#ifndef TD_NO_RADIO
void        dir_where(dir_where_t *out);
#else
static inline void        dir_where(dir_where_t *out) { memset(out, 0, sizeof *out); }
#endif
#ifndef TD_NO_RADIO
void        dir_set_where(const dir_where_t *w);                        /* the place is kept in flash, the words aren't */
#else
static inline void        dir_set_where(const dir_where_t *w) { (void)w; }
#endif
#ifndef TD_NO_RADIO
void        dir_listening(const station_t *s);                          /* told to the directory, if it is one of its own */
#else
static inline void        dir_listening(const station_t *s) { (void)s; }
#endif

/* ---- saved ---- */
#ifndef TD_NO_RADIO
void        saved_init(const char *path);
#else
static inline void        saved_init(const char *path) { (void)path; }
#endif
#ifndef TD_NO_RADIO
int         saved_count(void);
#else
static inline int         saved_count(void) { return 0; }
#endif
#ifndef TD_NO_RADIO
bool        saved_get(int i, station_t *out);
#else
static inline bool        saved_get(int i, station_t *out) { (void)i; (void)out; return false; }
#endif
#ifndef TD_NO_RADIO
int         saved_find(const station_t *s);                              /* its place, or -1 */
#else
static inline int         saved_find(const station_t *s) { (void)s; return -1; }
#endif
typedef enum { SAVED_IN, SAVED_OUT, SAVED_FULL, SAVED_ERROR } saved_t;
#ifndef TD_NO_RADIO
saved_t     saved_toggle(const station_t *s);                            /* writes the card */
#else
static inline saved_t     saved_toggle(const station_t *s) { (void)s; return SAVED_ERROR; }
#endif
