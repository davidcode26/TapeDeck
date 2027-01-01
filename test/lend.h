#pragma once
/* For tests: what other decks have, said of all of them at once. lend_begin; lend_put for a song somebody has (its mtime: who), lend_on for one that is in
 * the library already; lend_end: nobody has anything else any more */
#include "lib/library.h"
#include <stdio.h>
#include <stdlib.h>
static struct { lib_track_t t; uint32_t place; } *s_lends;
static uint32_t s_nlends, s_lends_cap;
static inline void lend_begin(void) { s_nlends = 0; }
static inline uint32_t lend_put(const lib_track_t *t, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        if (s_nlends == s_lends_cap) s_lends = realloc(s_lends, (s_lends_cap = s_lends_cap * 2 + 16) * sizeof *s_lends);
        s_lends[s_nlends].t = t[i];
        s_lends[s_nlends++].place = (uint32_t)t[i].mtime;
    }
    return n;
}
static inline void lend_on(uint32_t id, uint32_t place)
{
    lib_track_t *t = malloc(sizeof *t);
    char track[64];
    if (library_get(id, t) && library_track(id, track)) { snprintf(t->path, sizeof t->path, LIB_LENT "%s", track); t->mtime = place; lend_put(t, 1); }
    free(t);
}
static inline void lend_end(void)
{
    for (uint32_t p = 1; p <= LIB_DECKS; p++) {
        bool ok = library_lend_begin(p, true);
        for (uint32_t i = 0; i < s_nlends; i++) if (s_lends[i].place == p) ok = library_lend(&s_lends[i].t, i + 1) && ok;
        library_lend_end(ok);
    }
    library_lend_done(true);
}
