#include "lib/fits.h"
#include "lib/library.h"
#include "lib/sounds.h"
#include "lib/tags.h"
#include "streamdb/flow.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MARK  0x31544946u                                    /* "FIT1" */
#define KEY   12                                             /* bytes of a row before its tags: the file ID, and what its tags are made of */
#define COLS  (KEY + TAGS)
#define NEW   300                                            /* so many new ones, or an eighth, and the big table is made anew */

typedef struct { uint32_t mark, version, made; tag_scale_t scale; } head_t;        /* made: which big one a small one belongs to */
typedef struct { uint64_t file; uint32_t facts; } row_t;

static char s_main[180], s_side[180];
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;   /* files are read, or replaced */
static pthread_cond_t s_begun = PTHREAD_COND_INITIALIZER;
static _Atomic uint32_t s_count;

void fits_init(const char *root)
{
    pthread_mutex_lock(&s_lock);
    snprintf(s_main, sizeof s_main, "%s/Tables/fits.grid", root);
    snprintf(s_side, sizeof s_side, "%s/Tables/fits-new.grid", root);
    pthread_cond_broadcast(&s_begun);
    pthread_mutex_unlock(&s_lock);
}
uint32_t fits_count(void) { return s_count; }

static flow_grid_t *grid(const char *path, head_t *h)
{
    flow_grid_t *g = flow_grid(path, h, sizeof *h);
    if (g && h->mark == MARK && h->version == TAGS_VERSION && flow_grid_cols(g) == COLS) return g;
    flow_grid_free(g);
    return NULL;
}
static flow_grid_t *side_of(const head_t *big, head_t *h)
{
    flow_grid_t *g = grid(s_side, h);
    if (g && h->made == big->made) return g;
    flow_grid_free(g);
    return NULL;
}

/* the songs of a table, in its order. NULL: no memory, or damaged */
static row_t *rows_of(flow_grid_t *g)
{
    const uint32_t n = flow_grid_rows(g);
    uint8_t *col = malloc(n + 1);
    row_t *r = calloc(n + 1, sizeof *r);
    bool ok = col && r;
    for (uint32_t c = 0; ok && c < KEY; c++) {
        ok = !n || flow_grid_read(g, c, 0, n, col);
        for (uint32_t i = 0; ok && i < n; i++) {
            if (c < 8) r[i].file |= (uint64_t)col[i] << 8 * c;
            else r[i].facts |= (uint32_t)col[i] << 8 * (c - 8);
        }
    }
    free(col);
    if (ok) return r;
    free(r);
    return NULL;
}
static int by_file(const void *a, const void *b) { const uint64_t x = ((const row_t *)a)->file, y = ((const row_t *)b)->file; return x < y ? -1 : x > y; }
static const row_t *has(const row_t *r, uint32_t n, uint64_t file) { const row_t k = { .file = file }; return n ? bsearch(&k, r, n, sizeof *r, by_file) : NULL; }

/* ---- a song of the library ---- */
typedef struct { uint64_t file, song; uint32_t id, ms, facts; } song_t;
static uint32_t add(uint32_t h, const char *t) { do h = (h ^ (uint8_t)*t) * 16777619u; while (*t++); return h; }

/* The next one that has a record. false: no more, or stopped */
static bool next(uint32_t *from, song_t *s, uint32_t *looked, bool (*on)(void *), void *ctx, bool *stopped)
{
    while ((s->id = library_next_file(*from, &s->file, &s->ms)) != LIB_NONE) {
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
static bool put(flow_grid_out_t *o, const tag_scale_t *c, const song_t *s, uint32_t *n)
{
    uint8_t row[COLS], *rec = sounds_get(s->song, TAG_MODEL);
    const tag_facts_t f = { library_text(s->id, LIB_GENRE), library_text(s->id, LIB_ALBUM), library_text(s->id, LIB_ARTIST) };
    if (!rec || !tags_of(c, rec, &f, row + KEY)) memset(row + KEY, 0, TAGS);           /* damaged, or silent: it is there, and fits nothing */
    free(rec);
    for (int i = 0; i < 8; i++) row[i] = (uint8_t)(s->file >> 8 * i);
    for (int i = 0; i < 4; i++) row[8 + i] = (uint8_t)(s->facts >> 8 * i);
    ++*n;
    return flow_grid_put(o, row);
}
static flow_grid_out_t *out(const char *path, const head_t *h)
{
    static const size_t EACH[] = { 4096, 1024, 256 };
    flow_grid_out_t *o = NULL;
    for (size_t i = 0; !o && i < sizeof EACH / sizeof *EACH; i++) o = flow_grid_out(path, h, sizeof *h, COLS, EACH[i] * COLS);
    return o;
}
static bool done(flow_grid_out_t *o, bool ok)
{
    pthread_mutex_lock(&s_lock);
    ok = flow_grid_done(o, ok) && ok;
    pthread_mutex_unlock(&s_lock);
    return ok;
}

/* all of it, with a scale of its own */
static bool anew(uint32_t songs, bool (*on)(void *), void *ctx)
{
    head_t *h = calloc(1, sizeof *h);
    song_t s;
    bool stopped = false, ok = h != NULL;
    uint32_t looked = 0, n = 0;
    if (ok) h->scale = TAG_USUAL;
    if (ok && songs >= TAGS_FEW) {
        tags_learn_t *l = tags_learn();
        ok = l != NULL;
        for (int pass = 0; ok && pass < 2; pass++) {
            if (pass) tags_learn_again(l);
            for (uint32_t from = 0; ok && next(&from, &s, &looked, on, ctx, &stopped);) {
                uint8_t *rec = sounds_get(s.song, TAG_MODEL);
                ok = !rec || tags_learn_song(l, rec);
                free(rec);
            }
            ok = ok && !stopped;
        }
        if (ok) tags_learned(l, &h->scale);
        tags_learn_free(l);
    }
    flow_grid_out_t *o = NULL;
    if (ok) {
        h->mark = MARK;
        h->version = TAGS_VERSION;
        h->made = songs;
        for (size_t i = 0; i < sizeof h->scale / 4; i++) { uint32_t v; memcpy(&v, (const uint8_t *)&h->scale + i * 4, 4); h->made = (h->made ^ v) * 16777619u; }
        ok = (o = out(s_main, h)) != NULL;
    }
    for (uint32_t from = 0; ok && next(&from, &s, &looked, on, ctx, &stopped);) ok = put(o, &h->scale, &s, &n);
    if (o) ok = done(o, ok && !stopped);
    if (ok) {
        remove(s_side);                                      /* it belongs to the one before; and wouldn't be taken */
        s_count = n;
    }
    free(h);
    return ok;
}

bool fits_update(bool (*on)(void *), void *ctx)
{
    head_t *h = calloc(2, sizeof *h);
    if (!h || !s_main[0]) { free(h); return false; }
    flow_grid_t *g = grid(s_main, h), *small = g ? side_of(h, h + 1) : NULL;
    const uint32_t nb = g ? flow_grid_rows(g) : 0, ns = small ? flow_grid_rows(small) : 0;
    row_t *big = g ? rows_of(g) : NULL, *few = small ? rows_of(small) : NULL;
    flow_grid_free(g);
    flow_grid_free(small);
    if (big) qsort(big, nb, sizeof *big, by_file);
    if (few) qsort(few, ns, sizeof *few, by_file);

    song_t s;
    bool stopped = false, ok = true;
    uint32_t looked = 0, all = 0, same = 0, fresh = 0;
    /* same: as in the big one. fresh: in neither, or something else now */
    #define IN_BIG(s)  (big && (q = has(big, nb, (s).file)) && q->facts == (s).facts)
    #define IN_SIDE(s) (few && (q = has(few, ns, (s).file)) && q->facts == (s).facts)
    const row_t *q;
    for (uint32_t from = 0; next(&from, &s, &looked, on, ctx, &stopped); all++) {
        if (IN_BIG(s) && !(few && has(few, ns, s.file))) same++;
        else if (!IN_SIDE(s)) fresh++;
    }
    const uint32_t late = all - same, gone = nb > same ? nb - same : 0;
    if (stopped) ok = false;
    else if (!big && !all) s_count = 0;
    else if (!big || late > (nb / 8 > NEW ? nb / 8 : NEW) || gone > (nb / 8 > NEW ? nb / 8 : NEW) || (nb < TAGS_FEW && all >= TAGS_FEW)) ok = anew(all, on, ctx);
    else {
        if (fresh) {
            uint32_t n = 0;
            h[1] = h[0];
            flow_grid_out_t *o = out(s_side, h + 1);
            ok = o != NULL;
            for (uint32_t from = 0; ok && next(&from, &s, &looked, on, ctx, &stopped);)
                if (!IN_BIG(s) || (few && has(few, ns, s.file))) ok = put(o, &h->scale, &s, &n);
            if (o) ok = done(o, ok && !stopped);
        }
        if (ok) s_count = all;
    }
    free(big);
    free(few);
    free(h);
    return ok;
}

/* ---- questions ---- */
typedef struct { fits_hit_t *h; uint32_t n, cap; } hits_t;

/* What fits in one table. not_in: songs that another table knows better, by file */
static bool ask(flow_grid_t *g, const int *tags, int count, const row_t *not_in, uint32_t nots, hits_t *out)
{
    const uint32_t n = flow_grid_rows(g);
    if (!n) return true;
    uint8_t *set = malloc((n + 7) / 8), *col = malloc(n);
    uint16_t *sum = calloc(n, sizeof *sum);
    uint8_t *least = malloc(n);
    row_t *r = NULL;
    uint32_t left = 0;
    bool ok = set && col && sum && least;
    if (ok) { memset(set, 0xff, (n + 7) / 8); memset(least, 0x7f, n); }
    for (int t = 0; ok && t < count; t++) ok = tags[t] >= 0 && tags[t] < TAGS && flow_grid_pick(g, (uint32_t)(KEY + tags[t]), TAG_FITS, set, true, &left);
    if (ok && left && (r = rows_of(g)) == NULL) ok = false;
    for (int t = 0; ok && left && t < count; t++) {
        ok = flow_grid_read(g, (uint32_t)(KEY + tags[t]), 0, n, col);
        for (uint32_t i = 0; ok && i < n; i++) { const uint8_t v = col[i] & 0x7f; sum[i] += v; if (v < least[i]) least[i] = v; }
    }
    if (ok && left > out->cap - out->n) {
        fits_hit_t *h = realloc(out->h, (out->n + left) * sizeof *h);
        if (h) { out->h = h; out->cap = out->n + left; }
        ok = h != NULL;
    }
    for (uint32_t i = 0; ok && left && i < n; i++) {
        if (!(set[i / 8] >> i % 8 & 1) || has(not_in, nots, r[i].file)) continue;
        const uint32_t id = library_of_file(r[i].file);      /* it may be gone since */
        if (id != LIB_NONE) out->h[out->n++] = (fits_hit_t){ id, (uint8_t)(sum[i] / count + least[i] / 2) };
    }
    free(set);
    free(col);
    free(sum);
    free(least);
    free(r);
    return ok;
}
static int best_first(const void *pa, const void *pb)
{
    const fits_hit_t *a = pa, *b = pb;
    return a->like != b->like ? (a->like > b->like ? -1 : 1) : a->id < b->id ? -1 : a->id > b->id;
}
fits_hit_t *fits_find(const int *tags, int count, uint32_t *n)
{
    *n = 0;
    if (!s_main[0] || count < 1) return NULL;
    head_t *h = calloc(2, sizeof *h);
    if (!h) return NULL;
    hits_t out = { .h = malloc(sizeof *out.h) };
    row_t *few = NULL;
    uint32_t ns = 0;
    pthread_mutex_lock(&s_lock);
    flow_grid_t *g = grid(s_main, h), *small = g ? side_of(h, h + 1) : NULL;
    bool ok = g && out.h;
    if (ok && small) {
        ns = flow_grid_rows(small);
        ok = ask(small, tags, count, NULL, 0, &out) && (few = rows_of(small)) != NULL;
        if (ok) qsort(few, ns, sizeof *few, by_file);
    }
    ok = ok && ask(g, tags, count, few, ns, &out);
    flow_grid_free(g);
    flow_grid_free(small);
    pthread_mutex_unlock(&s_lock);
    free(few);
    free(h);
    if (!ok) { free(out.h); return NULL; }
    qsort(out.h, out.n, sizeof *out.h, best_first);
    *n = out.n;
    return out.h;
}

/* ---- column by column ---- */
struct fits_look { uint32_t made, main, side, *id; tag_scale_t scale; };
/* Whose files these are, in their order; r is sorted by file then. LIB_NONE also for what is in not_in, which is sorted */
static bool ids_of(row_t *r, uint32_t n, const row_t *not_in, uint32_t nots, uint32_t *id)
{
    enum { SOME = 512 };
    uint64_t *f = malloc(SOME * sizeof *f);
    uint32_t *got = malloc(SOME * sizeof *got);
    const bool ok = f && got;
    for (uint32_t i = 0; i < n; i++) r[i].facts = i;         /* nobody asks for them any more: where it was */
    if (n) qsort(r, n, sizeof *r, by_file);
    for (uint32_t from = 0, k; ok && from < n; from += k) {
        k = n - from < SOME ? n - from : SOME;
        for (uint32_t i = 0; i < k; i++) f[i] = r[from + i].file;
        library_of_files(f, k, got);
        for (uint32_t i = 0; i < k; i++) id[r[from + i].facts] = has(not_in, nots, f[i]) ? LIB_NONE : got[i];
    }
    free(f);
    free(got);
    return ok;
}
fits_look_t *fits_look(void)
{
    head_t *h = calloc(2, sizeof *h);
    fits_look_t *l = calloc(1, sizeof *l);
    row_t *big = NULL, *few = NULL;
    pthread_mutex_lock(&s_lock);
    while (!s_main[0]) pthread_cond_wait(&s_begun, &s_lock);
    flow_grid_t *g = h && l ? grid(s_main, h) : NULL, *small = g ? side_of(h, h + 1) : NULL;
    bool ok = g != NULL;
    if (ok) {
        l->main = flow_grid_rows(g);
        l->side = small ? flow_grid_rows(small) : 0;
        l->made = h->made;
        l->scale = h->scale;
        big = rows_of(g);
        few = small ? rows_of(small) : NULL;
        l->id = malloc((l->main + l->side + 1) * sizeof *l->id);
        ok = big && (few || !small) && l->id;
    }
    flow_grid_free(g);
    flow_grid_free(small);
    pthread_mutex_unlock(&s_lock);
    ok = ok && ids_of(few, l->side, NULL, 0, l->id + l->main) && ids_of(big, l->main, few, l->side, l->id);
    free(big);
    free(few);
    free(h);
    if (ok) return l;
    fits_look_done(l);
    return NULL;
}
void fits_look_done(fits_look_t *l) { if (l) free(l->id); free(l); }
uint32_t *fits_look_rows(fits_look_t *l, uint32_t *rows) { uint32_t *id = l->id; l->id = NULL; *rows = l->main + l->side; return id; }
const tag_scale_t *fits_look_scale(const fits_look_t *l) { return &l->scale; }
bool fits_look_read(const fits_look_t *l, const int *tags, int count, void (*fn)(void *ctx, int k, const uint8_t *col), void *ctx)
{
    head_t *h = calloc(2, sizeof *h);
    uint8_t *col = malloc(l->main + l->side + 1);
    pthread_mutex_lock(&s_lock);
    flow_grid_t *g = h && col ? grid(s_main, h) : NULL, *small = g && l->side ? side_of(h, h + 1) : NULL;
    bool ok = g && h->made == l->made && flow_grid_rows(g) == l->main && (!l->side || (small && flow_grid_rows(small) == l->side));
    for (int k = 0; ok && k < count; k++) {
        const uint32_t c = (uint32_t)(KEY + tags[k]);
        ok = (!l->main || flow_grid_read(g, c, 0, l->main, col)) && (!l->side || flow_grid_read(small, c, 0, l->side, col + l->main));
        if (ok) fn(ctx, k, col);
    }
    flow_grid_free(g);
    flow_grid_free(small);
    pthread_mutex_unlock(&s_lock);
    free(col);
    free(h);
    return ok;
}
