#pragma once
/*
 * The world's radio stations as a tree: countries, the states of one, kinds of music, in whatever order they were asked for, and under
 * them the stations, the most listened to first. What is opened is asked of the directory once (musicweb/station_list.h) and written
 * into the folder Radio on the card; from then on it is read from there, for a month. Only what is open is in memory: one country,
 * or one kind of music. Everything here comes back at once; a task of its own does the work.
 */
#include "musicweb/station_list.h"

#define BROWSE_LEVELS 3
#define BROWSE_NAME 48
/* Begins: divided by these, the outermost first. n 0: the most popular stations of the world. With a name only those that have this in
 * theirs: the directory is asked for them, wherever they are, and what they are divided into is made of these alone. That isn't kept on the card.
 * In: only the stations there; a state needs its country. Open: what is open in the headings from the start, the outermost first */
typedef struct {
    sl_by_t    by[BROWSE_LEVELS];
    int        n;
    char       name[BROWSE_NAME];
    sl_where_t in;
    area_t     open[BROWSE_LEVELS];
    int        opened;
} browse_t;
void     browse_by(const browse_t *b);
void     browse_over(void);                         /* nobody looks any more: the memory is given back */
uint32_t browse_changes(void);                      /* another number: there is something new to show */

typedef struct {
    int       level;                                /* a heading's, from 0. -1: a station */
    int       deep;                                 /* under so many headings */
    bool      open;
    area_t    area;                                 /* the heading */
    station_t station;
} browse_row_t;
uint32_t browse_rows(void);
uint32_t browse_shape(uint32_t *from, uint32_t *n);  /* the same, and which of the rows are stations: n of them, from that one on. All others are headings */
bool     browse_row(uint32_t row, browse_row_t *out);
int32_t  browse_tap(uint32_t row);                  /* a heading opens, and the one that was open beside it closes; or it closes. In which row it is now; -1: it is none */
int      browse_open(area_t open[BROWSE_LEVELS]);   /* what is open now, for the next time */
bool     browse_only(uint32_t row, sl_where_t *in, char *country, size_t cap);      /* where that heading is: what stands over it, too. country: its name, if one of them is one */
/* What one of the filters could be set to: all there are, or, in a list of stations that is there anyway, what is in that one. It takes
 * a moment, see browse_changes */
void     browse_want(int by);                       /* -1: nothing any more */
int      browse_values(area_t *out, int max);       /* -1: not known yet */
void     browse_say(char *out, size_t cap);         /* what goes on, or why there is nothing; "": nothing to say */
