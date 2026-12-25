#pragma once
/*
 * Covers from the Cover Art Archive (coverartarchive.org), which anybody can ask. It knows an album by its number at
 * MusicBrainz, so that is asked first, for the album's name and artist: the addresses to ask, and which answers can be
 * the album. Portable C, host-tested.
 */
#include "webtext/webtext.h"

#define AF_HITS 12
#define AF_ASKS 2                           /* for exactly that name, then for names like it */

typedef struct { char album[128], artist[128]; } af_want_t;                      /* artist "": there are several */
/* LIKE: only something like it. Whoever looks at the pictures has to say */
typedef enum { AF_SAME, AF_SAME_CORE, AF_NEARLY, AF_LIKE } af_level_t;
typedef struct { char id[37], title[128], kind[16], year[5]; uint8_t level; } af_hit_t;

typedef struct {
    web_json_t j, who;                       /* the albums; their artists, deeper in it */
    af_want_t want;
    af_hit_t  now, hit[AF_HITS];
    char      artist[128];
    int       n;
} af_t;

int  af_url(char *out, size_t cap, const af_want_t *w, int ask);                 /* its length; 0: can't be asked like that */
void af_begin(af_t *f, const af_want_t *w);
bool af_feed(af_t *f, const char *p, size_t n);                                  /* false: that is no JSON */
int  af_done(af_t *f);                                                           /* how many there are in hit, the likeliest first; -1: it was no JSON */
int  af_cover_url(char *out, size_t cap, const af_hit_t *h);
