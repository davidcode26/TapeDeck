#pragma once
/*
 * Finding stations: the directory at radio-browser.info, asked by a task of its own, and the stations saved on the
 * card (stations.m3u). What it is told is the words searched for and which station is being listened to, as it asks all
 * its users to. Results are announced as TD_EVT_STATIONS.
 */
#include "musicweb/stations.h"

typedef enum { DIR_STATIONS, DIR_COUNTRIES, DIR_STATES, DIR_KINDS } dir_list_t;
typedef enum { DIR_IDLE, DIR_BUSY, DIR_NO_WIFI, DIR_FAILED } dir_state_t;

void        dir_ask(dir_list_t what);        /* with the query as it is now; a newer question replaces an older one */
dir_state_t dir_state(dir_list_t what);
int         dir_count(dir_list_t what);
bool        dir_station(int i, station_t *out);
bool        dir_area(dir_list_t what, int i, area_t *out);

typedef struct { st_query_t q; char country[48]; } dir_where_t;          /* country: the full name of q.code */
void        dir_where(dir_where_t *out);
void        dir_set_where(const dir_where_t *w);                        /* the place is kept in flash, the words aren't */
void        dir_listening(const station_t *s);                          /* told to the directory, if it is one of its own */

/* ---- saved ---- */
void        saved_init(const char *path);
int         saved_count(void);
bool        saved_get(int i, station_t *out);
int         saved_find(const station_t *s);                              /* its place, or -1 */
typedef enum { SAVED_IN, SAVED_OUT, SAVED_FULL, SAVED_ERROR } saved_t;
saved_t     saved_toggle(const station_t *s);                            /* writes the card */
