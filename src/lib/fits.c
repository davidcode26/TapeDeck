#include "lib/fits.h"
#include "lib/library.h"
#include "lib/sounds.h"
#include "soundcategories/tags.h"
#include "streamdb/flow.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define MARK  0x31544946u                                    /* "FIT1" */
#define NEW   300                                            /* so many new ones, or an eighth, and the big table is made anew */

static char s_main[180], s_side[180];
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;   /* files are read, or replaced */
static pthread_cond_t s_begun = PTHREAD_COND_INITIALIZER;
static _Atomic uint32_t s_count, s_made;
/* The big table and the small one beside it are a pair of grids (streamdb/flow.h): a thing is a file, and what its row is made of are its facts */
static flow_pair_t *pair(void) { return flow_pair(s_main, s_side, MARK, TAGS_VERSION, TAGS); }

void fits_init(const char *root)
{
    pthread_mutex_lock(&s_lock);
    snprintf(s_main, sizeof s_main, "%s/Tables/fits.grid", root);
    snprintf(s_side, sizeof s_side, "%s/Tables/fits-new.grid", root);
    pthread_cond_broadcast(&s_begun);
    pthread_mutex_unlock(&s_lock);
}
uint32_t fits_count(void) { return s_count; }
uint32_t fits_made(void)  { return s_made; }

/* ---- a song of the library ---- */
typedef struct { uint64_t file, song; uint32_t id, ms, facts; } song_t;
static uint32_t add(uint32_t h, const char *t) { do h = (h ^ (uint8_t)*t) * 16777619u; while (*t++); return h; }

/* The songs of the card, then those that another deck of the group has: they are in the library as well, and are found by what they sound like, too.
 * *lent: the card's are through */
static uint32_t next_id(uint32_t from, bool *lent, uint64_t *file, uint32_t *ms)
{
    uint32_t id = *lent ? LIB_NONE : library_next_file(from, file, ms);
    if (id != LIB_NONE) return id;
    if (!*lent) { *lent = true; from = 0; }
    return library_lent_next(from, file, ms);
}
/* The next one that has a record. false: no more, or stopped */
static bool next(uint32_t *from, bool *lent, song_t *s, uint32_t *looked, bool (*on)(void *), void *ctx, bool *stopped)
{
    while ((s->id = next_id(*from, lent, &s->file, &s->ms)) != LIB_NONE) {
        *from = s->id + 1;
        if (++*looked % 32 == 0 && !on(ctx)) { *stopped = true; return false; }
        bool none;
        s->song = library_song_key(s->id);
        if (!s->file || !s->song || !sounds_has(s->song, TAG_MODEL, &none) || none) continue;
        s->facts = add(add(add(2166136261u ^ s->ms, library_text(s->id, LIB_GENRE)), library_text(s->id, LIB_ALBUM)), library_text(s->id, LIB_ARTIST));
        return true;
    }
    return false;
}

/* the songs, for the pair */
typedef struct { uint32_t from, looked; bool lent; song_t s; bool (*on)(void *); void *ctx; bool stopped; } songs_t;
static int next_thing(void *arg, bool first, flow_thing_t *t)
{
    songs_t *x = arg;
    if (first) { x->from = 0; x->lent = false; }
    if (!next(&x->from, &x->lent, &x->s, &x->looked, x->on, x->ctx, &x->stopped)) return x->stopped ? -1 : 0;
    *t = (flow_thing_t){ x->s.file, x->s.facts };
    return 1;
}
static bool row_of(void *arg, const flow_thing_t *t, uint8_t *row)
{
    const song_t *s = &((songs_t *)arg)->s;
    (void)t;
    uint8_t *rec = sounds_get(s->song, TAG_MODEL);
    const tag_facts_t f = { library_text(s->id, LIB_GENRE), library_text(s->id, LIB_ALBUM), library_text(s->id, LIB_ARTIST) };
    if (!rec || !tags_of(rec, &f, row)) memset(row, 0, TAGS);          /* damaged, or silent: it is there, and fits nothing */
    free(rec);
    return true;
}
static void hold(void *arg, bool on) { (void)arg; if (on) pthread_mutex_lock(&s_lock); else pthread_mutex_unlock(&s_lock); }

bool fits_update(bool (*on)(void *), void *ctx)
{
    if (!s_main[0]) return false;
    songs_t x = { .on = on, .ctx = ctx };
    const flow_pair_of_t of = { &x, next_thing, row_of, hold };
    uint32_t rows = 0;
    int written = 0;
    const bool ok = flow_pair_update(s_main, s_side, MARK, TAGS_VERSION, TAGS, NEW, &of, &rows, &written);
    if (written) s_made++;
    if (ok) s_count = rows;
    return ok;
}

/* ---- questions ---- */
static int best_first(const void *pa, const void *pb)
{
    const fits_hit_t *a = pa, *b = pb;
    return a->like != b->like ? (a->like > b->like ? -1 : 1) : a->id < b->id ? -1 : a->id > b->id;
}
fits_hit_t *fits_find(const int *tags, int count, uint32_t *n)
{
    *n = 0;
    if (!s_main[0] || count < 1) return NULL;
    pthread_mutex_lock(&s_lock);
    flow_pair_t *p = pair();
    const uint32_t rows = p ? flow_pair_rows(p) : 0;
    uint8_t *set = malloc(rows / 8 + 1), *old = malloc(rows / 8 + 1), *col = malloc(rows + 1), *least = malloc(rows + 1);
    uint16_t *sum = calloc(rows + 1, sizeof *sum);
    flow_thing_t *t = malloc((rows + 1) * sizeof *t);
    fits_hit_t *h = NULL;
    uint32_t left = 0, got = 0;
    bool ok = p && set && old && col && least && sum && t;
    if (ok) { memset(set, 0xff, rows / 8 + 1); memset(least, 0x7f, rows + 1); }
    for (int k = 0; ok && k < count; k++) ok = tags[k] >= 0 && tags[k] < TAGS && flow_pair_pick(p, (uint32_t)tags[k], TAG_FITS, set, true, &left);
    ok = ok && (!left || flow_pair_things(p, t, old));
    for (int k = 0; ok && left && k < count; k++) {
        ok = flow_pair_read(p, (uint32_t)tags[k], col);
        for (uint32_t i = 0; ok && i < rows; i++) { const uint8_t v = col[i] & 0x7f; sum[i] += v; if (v < least[i]) least[i] = v; }
    }
    ok = ok && (h = malloc((left + 1) * sizeof *h)) != NULL;
    for (uint32_t i = 0; ok && left && i < rows; i++) {
        if (!(set[i / 8] >> i % 8 & 1) || old[i / 8] >> i % 8 & 1) continue;
        const uint32_t id = library_of_file(t[i].key);       /* it may be gone since */
        if (id != LIB_NONE) h[got++] = (fits_hit_t){ id, (uint8_t)(sum[i] / count + least[i] / 2) };
    }
    flow_pair_free(p);
    pthread_mutex_unlock(&s_lock);
    free(set);
    free(old);
    free(col);
    free(least);
    free(sum);
    free(t);
    if (!ok) { free(h); return NULL; }
    qsort(h, got, sizeof *h, best_first);
    *n = got;
    return h;
}

/* ---- column by column ---- */
struct fits_look { uint32_t made, rows, *id; };
static int by_file(const void *a, const void *b) { const uint64_t x = ((const flow_thing_t *)a)->key, y = ((const flow_thing_t *)b)->key; return x < y ? -1 : x > y; }
/* Whose files these are, in their order; t is sorted by file then. LIB_NONE also for the rows that are old */
static bool ids_of(flow_thing_t *t, uint32_t n, const uint8_t *old, uint32_t *id)
{
    enum { SOME = 512 };
    uint64_t *f = malloc(SOME * sizeof *f);
    uint32_t *got = malloc(SOME * sizeof *got);
    const bool ok = f && got;
    for (uint32_t i = 0; i < n; i++) t[i].of = i;            /* nobody asks for it any more: where it was */
    if (n) qsort(t, n, sizeof *t, by_file);
    for (uint32_t from = 0, k; ok && from < n; from += k) {
        k = n - from < SOME ? n - from : SOME;
        for (uint32_t i = 0; i < k; i++) f[i] = t[from + i].key;
        library_of_files(f, k, got);
        for (uint32_t i = 0; i < k; i++) { const uint32_t r = t[from + i].of; id[r] = old[r / 8] >> r % 8 & 1 ? LIB_NONE : got[i]; }
    }
    free(f);
    free(got);
    return ok;
}
fits_look_t *fits_look(void)
{
    fits_look_t *l = calloc(1, sizeof *l);
    flow_thing_t *t = NULL;
    uint8_t *old = NULL;
    pthread_mutex_lock(&s_lock);
    while (!s_main[0]) pthread_cond_wait(&s_begun, &s_lock);
    flow_pair_t *p = l ? pair() : NULL;
    bool ok = p != NULL;
    if (ok) {
        l->rows = flow_pair_rows(p);
        l->made = flow_pair_made(p);
        t = malloc((l->rows + 1) * sizeof *t);
        old = malloc(l->rows / 8 + 1);
        l->id = malloc((l->rows + 1) * sizeof *l->id);
        ok = t && old && l->id && flow_pair_things(p, t, old);
    }
    flow_pair_free(p);
    pthread_mutex_unlock(&s_lock);
    ok = ok && ids_of(t, l->rows, old, l->id);
    free(t);
    free(old);
    if (ok) return l;
    fits_look_done(l);
    return NULL;
}
void fits_look_done(fits_look_t *l) { if (l) free(l->id); free(l); }
uint32_t fits_look_made(const fits_look_t *l) { return l->made; }
uint32_t *fits_look_rows(fits_look_t *l, uint32_t *rows) { uint32_t *id = l->id; l->id = NULL; *rows = l->rows; return id; }
bool fits_look_read(const fits_look_t *l, const int *tags, int count, void (*fn)(void *ctx, int k, const uint8_t *col), void *ctx)
{
    uint8_t *col = malloc(l->rows + 1);
    pthread_mutex_lock(&s_lock);
    flow_pair_t *p = col ? pair() : NULL;
    bool ok = p && flow_pair_made(p) == l->made && flow_pair_rows(p) == l->rows;
    for (int k = 0; ok && k < count; k++) {
        ok = flow_pair_read(p, (uint32_t)tags[k], col);
        if (ok) fn(ctx, k, col);
    }
    flow_pair_free(p);
    pthread_mutex_unlock(&s_lock);
    free(col);
    return ok;
}
