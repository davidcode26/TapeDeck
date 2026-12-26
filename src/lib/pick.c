#include "lib/pick.h"
#include "lib/playlist.h"
#include "lib/search.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static char s_tapes[160];
void pick_tapes(const char *dir) { snprintf(s_tapes, sizeof s_tapes, "%s", dir); }
static uint32_t (*s_server)(const char *name, uint32_t **ids);
void pick_server(uint32_t (*list)(const char *, uint32_t **)) { s_server = list; }
static const char *T(const char *s);
/* the kinds whose songs are a list that somebody else has: read when it is needed, and freed */
static bool loaded(const pick_t *p) { return p->by == PICK_TAPE || p->by == PICK_SERVER_TAPE; }
static uint32_t songs_of(const pick_t *p, uint32_t **ids)
{
    *ids = NULL;
    if (p->by == PICK_TAPE) return playlist_load(s_tapes, T(p->text), ids);
    return s_server ? s_server(T(p->text), ids) : 0;
}

static const char *T(const char *s) { return s ? s : ""; }

void pick_drop(pick_t *p) { free(p->ids); free(p->text); free(p->dir); memset(p, 0, sizeof *p); }
void pick_free(pick_t *p, uint32_t n)
{
    for (uint32_t i = 0; p && i < n; i++) pick_drop(&p[i]);
    free(p);
}

static char *copy_of(const char *s) { if (!s || !*s) return NULL; const size_t l = strlen(s) + 1; char *d = malloc(l); if (d) memcpy(d, s, l); return d; }

bool pick_named(pick_t *p, pick_by_t by, const char *text, const char *dir)
{
    memset(p, 0, sizeof *p);
    p->by = (uint8_t)by;
    p->text = copy_of(text);
    p->dir = copy_of(dir);
    if ((text && *text && !p->text) || (dir && *dir && !p->dir)) { pick_drop(p); return false; }
    return true;
}

bool pick_song(pick_t *p, uint32_t id)
{
    memset(p, 0, sizeof *p);
    if ((p->key = library_song_key(id))) { p->by = PICK_TRACK; return true; }
    if ((p->key = library_file_key(id))) { p->by = PICK_FILE; return true; }
    lib_track_t t;
    if (library_served(id) && !library_lent(id) && library_get(id, &t) && t.path[0]) return pick_named(p, PICK_PATH, t.path, NULL);      /* a music server's: by where it is there */
    p->by = PICK_SONGS;
    if (!(p->ids = malloc(sizeof *p->ids))) return false;
    p->ids[0] = id;
    p->n = 1;
    return true;
}

pick_t *pick_copy(const pick_t *p, uint32_t n)
{
    pick_t *c = n ? calloc(n, sizeof *c) : NULL;
    for (uint32_t i = 0; c && i < n; i++) {
        c[i] = p[i];
        c[i].ids = NULL;
        c[i].text = copy_of(p[i].text);
        c[i].dir = copy_of(p[i].dir);
        bool ok = (!*T(p[i].text) || c[i].text) && (!*T(p[i].dir) || c[i].dir);
        if (ok && p[i].n && (c[i].ids = malloc(p[i].n * sizeof *c[i].ids))) memcpy(c[i].ids, p[i].ids, p[i].n * sizeof *c[i].ids);
        else if (p[i].n) ok = false;
        if (!ok) { c[i].n = 0; pick_free(c, n); return NULL; }
    }
    return c;
}

pick_t *picks_in_order(const pick_t *p, uint32_t n, int by)
{
    pick_t *c = pick_copy(p, n);
    for (uint32_t i = 0; c && i < n; i++) c[i].order = by < 0 ? 0 : (uint8_t)(by + 1);
    return c;
}

bool pick_same(const pick_t *a, const pick_t *b)
{
    return a->by == b->by && a->part == b->part && a->except == b->except && a->key == b->key && !strcmp(T(a->text), T(b->text)) && !strcmp(T(a->dir), T(b->dir)) && a->n == b->n &&
           (!a->n || !memcmp(a->ids, b->ids, a->n * sizeof *a->ids));
}

static const char *under(const char *s) { return strncasecmp(s, "the ", 4) ? s : s + 4; }      /* as the shelves file it */
static bool is(const pick_t *p, const char *name) { return p->part ? search_same(name, T(p->text)) : !strcasecmp(under(name), under(T(p->text))); }

/* by what the song has; not for tapes and lists */
static bool takes(const pick_t *p, uint32_t id)
{
    char t[LIB_TITLE_MAX], all[3 * LIB_TITLE_MAX + 4];
    /* a karaoke copy beside its song: only who asks for those, for its own album, or for this very one */
    if ((p->by == PICK_ALL || p->by == PICK_ARTIST || p->by == PICK_GENRE || p->by == PICK_TITLE || p->by == PICK_ANY || (p->by == PICK_ALBUM && p->part)) && library_aside(id)) return false;
    switch (p->by) {
    case PICK_ALL:    return true;
    case PICK_ARTIST: return is(p, library_text(id, LIB_ARTIST));
    case PICK_GENRE:  return is(p, library_text(id, LIB_GENRE));
    case PICK_ORIGIN: return is(p, library_from_name(id));
    case PICK_ALBUM:  return is(p, library_text(id, LIB_ALBUM)) && (!*T(p->dir) || !strcmp(p->dir, library_text(id, LIB_FOLDER)));
    case PICK_TITLE:  return is(p, library_title(id, t));
    case PICK_ANY:
        snprintf(all, sizeof all, "%s %s %s", library_title(id, t), library_text(id, LIB_ARTIST), library_text(id, LIB_ALBUM));
        return search_same(all, T(p->text));
    case PICK_TRACK:  return library_song_key(id) == p->key;
    case PICK_FILE:   return library_file_key(id) == p->key;
    case PICK_SERVER: return library_served(id) && !library_lent(id);
    case PICK_PATH:   return library_find(T(p->text)) == id;
    default:          return false;
    }
}

bool pick_takes(const pick_t *p, uint32_t id)
{
    if (!library_has(id)) return false;
    if (p->by == PICK_SONGS || loaded(p)) {
        uint32_t *ids = p->ids, n = p->n;
        if (loaded(p)) n = songs_of(p, &ids);
        bool in = false;
        for (uint32_t i = 0; i < n && !in; i++) in = ids[i] == id;
        if (loaded(p)) free(ids);
        return in;
    }
    return takes(p, id);
}

bool picks_take(const pick_t *p, uint32_t n, uint32_t id)
{
    bool in = false;
    for (uint32_t k = 0; k < n; k++) {
        if (p[k].except ? !pick_takes(&p[k], id) : in || !pick_takes(&p[k], id)) continue;
        if (p[k].except) return false;
        in = true;
    }
    return in;
}

/* ---- the second step: what the picks that leave out take is dropped from what the others give. A tape among them is read once ---- */
typedef struct { const pick_t *p; uint32_t n; uint32_t **tape, *ntape; bool any; } ex_t;
static bool in_list(const uint32_t *l, uint32_t n, uint32_t id) { for (uint32_t i = 0; i < n; i++) if (l[i] == id) return true; return false; }
static void ex_open(ex_t *x, const pick_t *p, uint32_t n)
{
    memset(x, 0, sizeof *x);
    x->p = p; x->n = n;
    for (uint32_t k = 0; k < n; k++) x->any |= p[k].except;
    if (!x->any) return;
    x->tape = calloc(n, sizeof *x->tape);
    x->ntape = calloc(n, sizeof *x->ntape);
    for (uint32_t k = 0; x->tape && x->ntape && k < n; k++) if (p[k].except && loaded(&p[k])) x->ntape[k] = songs_of(&p[k], &x->tape[k]);
}
static bool ex_takes(const ex_t *x, uint32_t id)
{
    for (uint32_t k = 0; x->any && k < x->n; k++) {
        const pick_t *p = &x->p[k];
        if (!p->except) continue;
        if (loaded(p) ? x->tape && x->ntape && in_list(x->tape[k], x->ntape[k], id) : p->by == PICK_SONGS ? in_list(p->ids, p->n, id) : takes(p, id)) return true;
    }
    return false;
}
static void ex_close(ex_t *x)
{
    for (uint32_t k = 0; x->tape && k < x->n; k++) free(x->tape[k]);
    free(x->tape); free(x->ntape);
    memset(x, 0, sizeof *x);
}

/* the song a pick for one song means now */
static bool one(const pick_t *p) { return p->by == PICK_TRACK || p->by == PICK_FILE || p->by == PICK_PATH; }
static uint32_t one_of(const pick_t *p) { return p->by == PICK_TRACK ? library_of_song(p->key) : p->by == PICK_FILE ? library_of_file(p->key) : library_find(T(p->text)); }

/* ---- a group in the order of a shelf (pick_t.order): the shelf's table is read, and a song is given if the group takes it. The songs
 * that picks name one by one, as a list or a tape, are a bit each, so nobody looks through those lists for every song ---- */
typedef struct { uint8_t *in; uint32_t room; } bits_t;
static void bit_set(bits_t *b, uint32_t id)
{
    if (id == LIB_NONE) return;
    if (id / 8 >= b->room) {
        const uint32_t room = id / 8 + 1024;
        uint8_t *a = realloc(b->in, room);
        if (!a) return;
        memset(a + b->room, 0, room - b->room);
        b->in = a; b->room = room;
    }
    b->in[id / 8] |= (uint8_t)(1u << (id % 8));
}
static bool named(const pick_t *p) { return p->by == PICK_SONGS || loaded(p) || one(p); }
static void bits_open(bits_t *b, const pick_t *p, uint32_t n)
{
    memset(b, 0, sizeof *b);
    for (uint32_t k = 0; k < n; k++) {
        if (p[k].except || !named(&p[k])) continue;
        if (one(&p[k])) { bit_set(b, one_of(&p[k])); continue; }
        uint32_t *ids = p[k].ids, m = p[k].n;
        if (loaded(&p[k])) m = songs_of(&p[k], &ids);
        for (uint32_t i = 0; i < m; i++) bit_set(b, ids[i]);
        if (loaded(&p[k])) free(ids);
    }
}
static bool whole_takes(const pick_t *p, uint32_t n, const bits_t *b, const ex_t *x, uint32_t id)
{
    if (ex_takes(x, id)) return false;
    if (id / 8 < b->room && (b->in[id / 8] >> (id % 8) & 1)) return true;
    for (uint32_t k = 0; k < n; k++) if (!p[k].except && !named(&p[k]) && takes(&p[k], id)) return true;
    return false;
}
static lib_all_t *every(void) { lib_all_t *a = library_all(false, LIB_NONE); library_all_aside(a); return a; }      /* takes() has the say */
static lib_all_t *ordered(const pick_t *p, uint32_t n) { lib_all_t *a = n && p[0].order ? library_by((lib_by_t)(p[0].order - 1)) : NULL; library_all_aside(a); return a; }

struct picked { const pick_t *p; uint32_t n, at, i, nl, one; bool open; ex_t ex; bits_t bits; lib_all_t *all; uint32_t *list; uint8_t *had, *has; uint32_t room; };      /* had: a bit for each song of the picks before this one; has: of this one */

picked_t *picked_open(const pick_t *p, uint32_t n)
{
    picked_t *c = calloc(1, sizeof *c);
    if (c) { c->p = p; c->n = n; ex_open(&c->ex, p, n); }
    return c;
}

static bool mark(picked_t *c, uint32_t id)        /* false: an earlier pick had it */
{
    if (id / 8 >= c->room) {
        const uint32_t room = id / 8 + 1024;
        uint8_t *a = realloc(c->had, room), *b = a ? realloc(c->has, room) : NULL;
        if (a) c->had = a;
        if (!b) return true;
        c->has = b;
        memset(a + c->room, 0, room - c->room);
        memset(b + c->room, 0, room - c->room);
        c->room = room;
    }
    if (c->had[id / 8] >> (id % 8) & 1) return false;
    c->has[id / 8] |= (uint8_t)(1u << (id % 8));
    return !ex_takes(&c->ex, id);
}

static void shut(picked_t *c)
{
    for (uint32_t i = 0; i < c->room; i++) c->had[i] |= c->has[i];
    library_all_free(c->all);
    c->all = NULL;
    if (c->at < c->n && loaded(&c->p[c->at])) free(c->list);
    c->list = NULL;
    c->open = false;
}

bool picked_next(void *picked, uint32_t *id)
{
    picked_t *c = picked;
    if (c->n && c->p[0].order) {                  /* all of them together, as the shelf has them */
        if (!c->open) { c->open = true; bits_open(&c->bits, c->p, c->n); c->all = ordered(c->p, c->n); }
        bool got = false;
        library_reading(true);
        while (!got && c->all && library_all_next(c->all, id)) got = whole_takes(c->p, c->n, &c->bits, &c->ex, *id);
        library_reading(false);
        return got;
    }
    for (; c->at < c->n; shut(c), c->at++) {
        const pick_t *p = &c->p[c->at];
        if (!c->open) {
            c->open = true;
            c->i = c->nl = 0;
            if (p->except) { }                    /* it gives none */
            else if (p->by == PICK_SONGS) { c->list = p->ids; c->nl = p->n; }
            else if (loaded(p)) c->nl = songs_of(p, &c->list);
            else if (one(p)) { c->one = one_of(p); c->list = &c->one; c->nl = c->one != LIB_NONE; }
            else c->all = every();
        }
        if (c->all) {
            library_reading(true);
            bool got = false;
            while (!got && library_all_next(c->all, id)) got = takes(p, *id) && mark(c, *id);
            library_reading(false);
            if (got) return true;
        } else while (c->i < c->nl) {
            *id = c->list[c->i++];
            if (library_has(*id) && mark(c, *id)) return true;
        }
    }
    return false;
}

/* ---- a list on the screen: the songs one pick takes, in the library's order, forwards and backwards from where it stands ---- */
struct pick_view { pick_t p; lib_all_t *all; };

pick_view_t *pick_view(const pick_t *p, bool reverse)
{
    pick_view_t *v = calloc(1, sizeof *v);
    if (!v) return NULL;
    if (!pick_named(&v->p, (pick_by_t)p->by, p->text, p->dir)) { free(v); return NULL; }
    v->p.part = p->part;
    v->p.key = p->key;                  /* by what songs have; a list or a tape is one already */
    if (!(v->all = every())) { pick_drop(&v->p); free(v); return NULL; }
    if (reverse) library_all_end(v->all);
    return v;
}
static bool view_step(pick_view_t *v, uint32_t *id, bool back)
{
    bool got = false;
    library_reading(true);
    while (!got && (back ? library_all_prev(v->all, id) : library_all_next(v->all, id))) got = takes(&v->p, *id);
    library_reading(false);
    return got;
}
bool pick_view_next(pick_view_t *v, uint32_t *id) { return view_step(v, id, false); }
bool pick_view_prev(pick_view_t *v, uint32_t *id) { return view_step(v, id, true); }
void pick_view_free(pick_view_t *v) { if (v) { library_all_free(v->all); pick_drop(&v->p); free(v); } }

/* ---- the same over several picks: pick after pick, a song that an earlier pick takes not again ---- */
/* count: how many songs each pick gives, once the view has been through it; NONE: not yet. Of the pick it is in: idx songs are before
 * where it stands and behind after it, each known or not. A view that starts at the front learns idx, and the count at the pick's end;
 * one that starts at the back (reverse) learns behind, and the count at the pick's front. */
#define NONE UINT32_MAX
struct picks_view {
    const pick_t *p;
    uint32_t n, at, i;
    uint32_t **list, *nl;
    lib_all_t *all;
    uint32_t *count, idx, behind, since;
    bool reverse, idx_known, behind_known;
    ex_t ex;
    bool ord;                                     /* in a shelf's order: it is gone through as one pick, n is 1, and all has pn of them */
    uint32_t pn;
    bits_t bits;
};

uint32_t pick_list(const pick_t *p, uint32_t **ids) { *ids = NULL; return loaded(p) ? songs_of(p, ids) : 0; }
static bool listed(const pick_t *p) { return p->by == PICK_SONGS || loaded(p) || one(p); }
static bool owned(const pick_t *p) { return p->by != PICK_SONGS && listed(p); }      /* the view's own list of them */
/* pick k gives this song, if no pick before it does */
static bool has(const picks_view_t *v, uint32_t k, uint32_t id) { if (v->ord) return whole_takes(v->p, v->pn, &v->bits, &v->ex, id); return !v->p[k].except && (listed(&v->p[k]) ? in_list(v->list[k], v->nl[k], id) : takes(&v->p[k], id)); }
/* the song at place i of pick k counts: it is there, and nothing before it has it */
static bool counts(const picks_view_t *v, uint32_t k, uint32_t i, uint32_t id)
{
    if (!library_has(id)) return false;
    if (v->ord) return whole_takes(v->p, v->pn, &v->bits, &v->ex, id);
    if (listed(&v->p[k]) ? in_list(v->list[k], i, id) : !takes(&v->p[k], id)) return false;
    for (uint32_t j = 0; j < k; j++) if (has(v, j, id)) return false;
    return !ex_takes(&v->ex, id);
}
static bool lst(const picks_view_t *v, uint32_t k) { return !v->ord && (listed(&v->p[k]) || v->p[k].except); }      /* gone through as a list */
static void at_front(picks_view_t *v) { v->idx = 0; v->idx_known = true; v->behind_known = v->count[v->at] != NONE; v->behind = v->behind_known ? v->count[v->at] : 0; }
static void at_back(picks_view_t *v) { v->behind = 0; v->behind_known = true; v->idx_known = v->count[v->at] != NONE; v->idx = v->idx_known ? v->count[v->at] : 0; }
static void view_at(picks_view_t *v, uint32_t k, bool end)
{
    library_all_free(v->all);
    v->all = NULL;
    v->at = k;
    if (k >= v->n) return;
    if (end) at_back(v); else at_front(v);
    if (lst(v, k)) { v->i = end ? v->nl[k] : 0; return; }      /* one that leaves out is gone through as a list of none */
    if ((v->all = v->ord ? ordered(v->p, v->pn) : every()) && end) library_all_end(v->all);
}

picks_view_t *picks_view(const pick_t *p, uint32_t n, bool reverse)
{
    picks_view_t *v = calloc(1, sizeof *v);
    if (!v) return NULL;
    v->p = p; v->n = n;
    v->reverse = reverse;
    v->list = calloc(n + 1, sizeof *v->list);
    v->nl = calloc(n + 1, sizeof *v->nl);
    v->count = malloc((n + 1) * sizeof *v->count);
    if (!v->list || !v->nl || !v->count) { picks_view_free(v); return NULL; }
    for (uint32_t k = 0; k <= n; k++) v->count[k] = NONE;
    ex_open(&v->ex, p, n);
    if (n && p[0].order) { v->ord = true; v->pn = n; v->n = n = 1; bits_open(&v->bits, p, v->pn); }
    for (uint32_t k = 0; !v->ord && k < n; k++) {
        if (p[k].except) continue;
        if (p[k].by == PICK_SONGS) { v->list[k] = p[k].ids; v->nl[k] = p[k].n; }
        else if (loaded(&p[k])) v->nl[k] = songs_of(&p[k], &v->list[k]);
        else if (owned(&p[k]) && (v->list[k] = malloc(sizeof **v->list))) { v->list[k][0] = one_of(&p[k]); v->nl[k] = v->list[k][0] != LIB_NONE; }
    }
    library_changes(&v->since, NULL, 0);          /* from now on */
    if (n) view_at(v, reverse ? n - 1 : 0, reverse);
    return v;
}

/* A song came (after it is there) or went (before it is gone). A song is the first pick's that takes it; if that pick has a count, it
 * follows, and if it is the pick the view is in, where it stands isn't known again until it reaches one of that pick's ends. Picks
 * the view hasn't been through have no count, and nothing to set right. */
void picks_view_changed(picks_view_t *v, uint32_t id, bool came)
{
    if (came && !library_has(id)) return;
    if (ex_takes(&v->ex, id)) return;             /* left out: no pick gives it */
    for (uint32_t k = 0; k < v->n; k++) {
        if (!has(v, k, id)) continue;
        if (v->count[k] != NONE) { if (came) v->count[k]++; else if (v->count[k]) v->count[k]--; }
        if (k == v->at) {
            const bool front = v->idx_known && !v->idx, back = v->behind_known && !v->behind;
            if (front && !back) at_front(v);
            else if (back && !front) at_back(v);
            else v->idx_known = v->behind_known = false;      /* also in a pick that had none: before or behind it? */
        }
        return;
    }
}

/* What happened in the library since it last looked: a song that came is run through the picks; after one that went or changed, or
 * after too many, nothing is known and it counts again as it goes */
void picks_view_sync(picks_view_t *v)
{
    lib_change_t c[64];
    const uint32_t n = library_changes(&v->since, c, 64);
    bool forget = n == LIB_NONE;
    for (uint32_t i = 0; !forget && i < n; i++) forget = !c[i].came;
    if (!forget) { for (uint32_t i = 0; i < n; i++) picks_view_changed(v, c[i].id, true); return; }
    const bool front = v->idx_known && !v->idx, back = v->behind_known && !v->behind;
    for (uint32_t k = 0; k < v->n; k++) v->count[k] = NONE;
    v->idx_known = v->behind_known = false;
    if (v->at < v->n) { if (front) at_front(v); else if (back) at_back(v); }
}

bool picks_view_next(picks_view_t *v, uint32_t *id)
{
    bool got = false;
    picks_view_sync(v);
    library_reading(true);
    while (!got && v->at < v->n) {
        const uint32_t k = v->at;
        if (lst(v, k)) { while (!got && v->i < v->nl[k]) { *id = v->list[k][v->i]; got = counts(v, k, v->i++, *id); } }
        else while (!got && v->all && library_all_next(v->all, id)) got = counts(v, k, 0, *id);
        if (got) { if (v->idx_known) v->idx++; if (v->behind_known && v->behind) v->behind--; continue; }
        if (v->idx_known) v->count[k] = v->idx;       /* past its last one: so many it has */
        at_back(v);
        if (k + 1 >= v->n) break;
        view_at(v, k + 1, false);
    }
    library_reading(false);
    return got;
}

bool picks_view_prev(picks_view_t *v, uint32_t *id)
{
    bool got = false;
    picks_view_sync(v);
    library_reading(true);
    while (!got && v->at < v->n) {
        const uint32_t k = v->at;
        if (lst(v, k)) { while (!got && v->i) { *id = v->list[k][--v->i]; got = counts(v, k, v->i, *id); } }
        else while (!got && v->all && library_all_prev(v->all, id)) got = counts(v, k, 0, *id);
        if (got) { if (v->idx_known && v->idx) v->idx--; if (v->behind_known) v->behind++; continue; }
        if (v->behind_known) v->count[k] = v->behind;     /* before its first one */
        at_front(v);
        if (!k) break;
        view_at(v, k - 1, true);
    }
    library_reading(false);
    return got;
}

void picks_view_free(picks_view_t *v)
{
    if (!v) return;
    library_all_free(v->all);
    for (uint32_t k = 0; v->list && !v->ord && k < v->n; k++) if (owned(&v->p[k])) free(v->list[k]);
    ex_close(&v->ex);
    free(v->bits.in);
    free(v->list); free(v->nl); free(v->count); free(v);
}

bool picks_view_count(const picks_view_t *v, uint32_t k, uint32_t *n)
{
    if (k >= v->n || v->count[k] == NONE) return false;
    *n = v->count[k];
    return true;
}

bool picks_view_row(const picks_view_t *v, uint32_t *row)
{
    uint32_t r = 0;
    if (v->at >= v->n || !(v->reverse ? v->behind_known : v->idx_known)) return false;
    for (uint32_t k = v->reverse ? v->at + 1 : 0; k < (v->reverse ? v->n : v->at); k++) { if (v->count[k] == NONE) return false; r += v->count[k]; }
    *row = r + (v->reverse ? v->behind : v->idx);
    return true;
}

bool picks_view_rows(const picks_view_t *v, uint32_t *n)
{
    *n = 0;
    for (uint32_t k = 0; k < v->n; k++) { if (v->count[k] == NONE) return false; *n += v->count[k]; }
    return true;
}

void picked_close(picked_t *c) { if (c) { if (c->n && c->p[0].order) { library_all_free(c->all); c->all = NULL; c->open = false; } shut(c); ex_close(&c->ex); free(c->bits.in); free(c->had); free(c->has); free(c); } }

/* ---- the file: a line for each pick: what by, exact or not, the text, the folder; of a list the ids ---- */
#define MAGIC "TDPICKS2"                          /* 1: without the key */

bool pick_save(const char *path, const pick_t *p, uint32_t n)
{
    char tmp[160];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) return false;
    if (!n) { remove(tmp); remove(path); return true; }
    uint32_t keeps = 0;
    for (uint32_t i = 0; i < n; i++) {
        if (p[i].by != PICK_SONGS) { keeps++; continue; }
        for (uint32_t j = 0; j < p[i].n; j++) if (!library_served(p[i].ids[j])) { keeps++; break; }
    }
    if (!keeps) return true;                      /* only a server's songs, which are other ones by then: the last one of the card stays */
    FILE *f = fopen(tmp, "wb");
    if (!f) return false;
    uint32_t sum = 2166136261u;
    bool ok = fputs(MAGIC "\n", f) >= 0;
    for (uint32_t i = 0; ok && i < n; i++) {
        uint32_t k = 0;
        for (uint32_t j = 0; j < p[i].n; j++) k += !library_served(p[i].ids[j]);
        if (p[i].by == PICK_SONGS && !k) continue;
        if (strpbrk(T(p[i].text), "\t\n") || strpbrk(T(p[i].dir), "\t\n")) continue;       /* no such name is a tape's or a tag's */
        ok = fprintf(f, "%u\t%u\t%s\t%s\t%u\t%llx\n", (unsigned)p[i].by, (unsigned)(p[i].part | p[i].except << 1 | p[i].order << 2), T(p[i].text), T(p[i].dir), (unsigned)k, (unsigned long long)p[i].key) > 0;
        for (const char *s = T(p[i].text); *s; s++) sum = (sum ^ (uint8_t)*s) * 16777619u;
        sum = (sum ^ (uint32_t)p[i].key ^ (uint32_t)(p[i].key >> 32)) * 16777619u;
        for (uint32_t j = 0; ok && j < p[i].n; j++) {
            if (library_served(p[i].ids[j])) continue;
            ok = fprintf(f, "%u\n", (unsigned)p[i].ids[j]) > 0;
            sum = (sum ^ p[i].ids[j]) * 16777619u;
        }
    }
    ok = ok && fprintf(f, "end\t%u\n", (unsigned)sum) > 0;
    ok = fclose(f) == 0 && ok;
    if (ok) { remove(path); ok = rename(tmp, path) == 0; }
    else remove(tmp);
    return ok;
}

static pick_t *load(const char *path, uint32_t *n)
{
    char line[LIB_TITLE_MAX + LIB_PATH_MAX + 64];
    FILE *f = fopen(path, "rb");
    pick_t *p = NULL;
    uint32_t k = 0, sum = 2166136261u;
    bool ok = f && fgets(line, sizeof line, f) && (!strcmp(line, MAGIC "\n") || !strcmp(line, "TDPICKS1\n")), end = false;
    const bool keyed = ok && line[7] == '2';
    while (ok && !end && fgets(line, sizeof line, f)) {
        char *col[6], *s = line;
        line[strcspn(line, "\n")] = 0;
        if (!strncmp(line, "end\t", 4)) { end = true; ok = strtoul(line + 4, NULL, 10) == sum; break; }
        for (int i = 0; i < 6; i++) { col[i] = s; s = s ? strchr(s, '\t') : NULL; if (s) *s++ = 0; }
        pick_t *more = col[4] ? realloc(p, (k + 1) * sizeof *p) : NULL;
        if (!more) { ok = false; break; }
        p = more;
        pick_t *q = &p[k++];
        memset(q, 0, sizeof *q);
        q->by = (uint8_t)atoi(col[0]);
        q->part = atoi(col[1]) & 1;
        q->except = (atoi(col[1]) & 2) != 0;
        q->order = (uint8_t)(atoi(col[1]) >> 2);
        if (q->order > LIB_BY_ORIGIN + 1) q->order = 0;
        q->text = copy_of(col[2]);
        q->dir = copy_of(col[3]);
        q->key = keyed && col[5] ? strtoull(col[5], NULL, 16) : 0;
        if ((*col[2] && !q->text) || (*col[3] && !q->dir)) { ok = false; break; }
        const uint32_t ids = (uint32_t)strtoul(col[4], NULL, 10);
        for (const char *t = T(q->text); *t; t++) sum = (sum ^ (uint8_t)*t) * 16777619u;
        if (keyed) sum = (sum ^ (uint32_t)q->key ^ (uint32_t)(q->key >> 32)) * 16777619u;
        if (q->by > PICK_ORIGIN || ids > 1000000u || (ids && !(q->ids = malloc(ids * sizeof *q->ids)))) { ok = false; break; }
        for (; ok && q->n < ids; q->n++) {
            ok = fgets(line, sizeof line, f) != NULL;
            q->ids[q->n] = (uint32_t)strtoul(line, NULL, 10);
            sum = (sum ^ q->ids[q->n]) * 16777619u;
        }
    }
    if (f) fclose(f);
    if (!ok || !end) { pick_free(p, k); p = NULL; k = 0; }
    *n = k;
    return p;
}

pick_t *pick_load(const char *path, uint32_t *n)
{
    char tmp[160];
    pick_t *p = load(path, n);
    if (p || snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) return p;
    return load(tmp, n);                          /* the power went between remove and rename */
}

/* ---- the items of a shelf ---- */
struct pick_rows { lib_all_t *a; lib_by_t by; pick_t *all; uint32_t n; bool single; };

pick_rows_t *pick_rows(lib_by_t by, const pick_t *all, uint32_t n)
{
    pick_rows_t *v = calloc(1, sizeof *v);
    if (!v) return NULL;
    v->by = by;
    v->single = by == LIB_BY_SONG || by == LIB_BY_PLAYS;
    v->n = n;
    if (n && !(v->all = pick_copy(all, n))) { free(v); return NULL; }
    if (!(v->a = library_by(by))) { pick_free(v->all, n); free(v); return NULL; }
    if (n) library_all_aside(v->a);
    return v;
}

void pick_rows_free(pick_rows_t *v)
{
    if (!v) return;
    library_all_free(v->a);
    pick_free(v->all, v->n);
    free(v);
}

static bool rows_take(const pick_rows_t *v, uint32_t id)
{
    for (uint32_t k = 0; k < v->n; k++) if (!pick_takes(&v->all[k], id)) return false;
    return true;
}

bool pick_rows_next(pick_rows_t *v, pick_row_t *out)
{
    uint32_t id;
    out->n = 0;
    out->at = library_all_tell(v->a);
    while (library_all_next(v->a, &id)) {
        if (out->n && !library_together(v->by, out->song, id)) { library_all_prev(v->a, &id); break; }     /* the next item's */
        if (!rows_take(v, id)) { if (!out->n) out->at = library_all_tell(v->a); continue; }
        if (!out->n++) out->song = id;
        if (v->single) break;
    }
    out->end = library_all_tell(v->a);
    return out->n != 0;
}

bool pick_rows_prev(pick_rows_t *v, pick_row_t *out)
{
    uint32_t id;
    out->n = 0;
    out->end = library_all_tell(v->a);
    while (library_all_prev(v->a, &id)) {
        if (out->n && !library_together(v->by, out->song, id)) { library_all_next(v->a, &id); break; }
        if (!rows_take(v, id)) { if (!out->n) out->end = library_all_tell(v->a); continue; }
        out->n++;
        out->song = id;                               /* the first of them at last */
        if (v->single) break;
    }
    out->at = library_all_tell(v->a);
    return out->n != 0;
}

lib_at_t pick_rows_tell(const pick_rows_t *v) { return library_all_tell(v->a); }
void pick_rows_seek(pick_rows_t *v, lib_at_t at) { library_all_seek(v->a, at); }
void pick_rows_letter(pick_rows_t *v, char letter) { library_all_letter(v->a, letter); }

bool pick_rows_song(pick_rows_t *v, uint32_t id)
{
    uint32_t x;
    if (!library_all_song(v->a, id)) { library_all_seek(v->a, (lib_at_t){ 0, 0 }); return false; }
    while (library_all_prev(v->a, &x)) if (!library_together(v->by, id, x)) { library_all_next(v->a, &x); break; }     /* to where its item begins */
    return true;
}

uint32_t pick_rows_songs(pick_rows_t *v, const pick_row_t *r, uint32_t *ids, uint32_t cap)
{
    const lib_at_t was = library_all_tell(v->a);
    uint32_t n = 0, id;
    library_all_seek(v->a, r->at);
    while (n < cap && n < r->n && library_all_next(v->a, &id)) if (rows_take(v, id)) ids[n++] = id;
    library_all_seek(v->a, was);
    return n;
}
