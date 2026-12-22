#pragma once
/*
 * Radio stations: the saved ones, in a playlist on the card that any player opens and any editor changes
 * (stations.m3u), and the answers of the directory at radio-browser.info, which anybody may use and add to.
 * Portable C, host-tested.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ST_SAVED 100
#define ST_FOUND 120
#define ST_AREAS 260                        /* there are some 240 countries */

typedef struct {
    char     name[80], url[400];
    char     id[40];                        /* the directory's; "" when added by hand */
    char     place[40], tags[64], codec[8];
    uint16_t kbps;
    uint16_t fm;                            /* 939: its name says 93.9 MHz; 0: it doesn't */
} station_t;
typedef struct { char name[48], code[3]; uint32_t n; } area_t;       /* a country, or a state (without a code) */

uint16_t station_fm(const char *name);
bool     station_same(const station_t *a, const station_t *b);

/* ---- the card ---- */
int  stations_load(const char *path, station_t *s, int max);         /* how many */
bool stations_save(const char *path, const station_t *s, int n);     /* a power cut leaves the old list or the new one */

/* ---- the directory ---- */
typedef struct { char code[3], state[48], text[40]; } st_query_t;    /* "": any */
#define ST_HOST "https://all.api.radio-browser.info"
int  st_url_search(char *out, size_t cap, const st_query_t *q, bool by_tag);    /* the text in the name, or as a kind of music */
int  st_url_countries(char *out, size_t cap);
int  st_url_states(char *out, size_t cap, const char *country);      /* its full name */
int  st_url_click(char *out, size_t cap, const char *id);            /* somebody listens: that is what its order is made of */

/* Reads a JSON list of flat objects as it comes in, keeping nothing but the value it is at. */
typedef struct {
    void (*pair)(void *ctx, const char *key, const char *value);     /* key NULL: that was all of this one */
    void  *ctx;
    char   key[24], val[512];
    char  *to;                              /* set after st_json_begin: where values go instead of val, with their line breaks */
    size_t to_cap;
    uint8_t level;                          /* how deep the objects are: 2 in a list, 1 for a single one */
    size_t n;
    uint8_t depth, at, esc;
    uint16_t uni, high;
    bool   is_val, bad;
} st_json_t;
void st_json_begin(st_json_t *j, void (*pair)(void *, const char *, const char *), void *ctx);
bool st_json_feed(st_json_t *j, const char *p, size_t len);          /* false: that is no JSON */

typedef struct { station_t *s; int n, max; station_t now; bool hls, ok; } st_found_t;     /* for st_found_pair: what we can play, each once */
void st_found_pair(void *ctx, const char *key, const char *value);
typedef struct { area_t *a; int n, max; area_t now; } st_areas_t;
void st_areas_pair(void *ctx, const char *key, const char *value);
void st_areas_sort(st_areas_t *a);
