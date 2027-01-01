#include "play/play_queue.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Nobody holds the tape. Its songs are read from where they come from (queue_src_t) whenever some are needed, and kept are only the
 * song that plays and the few after it that a screen shows. A song's row: key: its place; seq: the how-manieth it is as they come,
 * which is its place while nothing is shuffled. */
typedef struct { uint32_t key, id, seq; } row_t;
#define W    QUEUE_SHOWN
#define HIST 1024

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static queue_src_t  s_src;                        /* the player's task reads it, and nobody else */
static queue_pos_fn s_pos_fn;
static void        *s_pos_arg;
static uint32_t     s_first = QUEUE_NONE;         /* shuffled: this one is at the top */
/* Two runs of rows are kept: from the song that plays on, for the player, and the ones a screen is at when it was scrolled away from there */
typedef struct { row_t r[W]; uint32_t w0, n, cap; } win_t;    /* cap: so many are kept, W at most */
static win_t        s_p = { .cap = W }, s_l = { .cap = W };
#define s_win s_p.r
#define s_w0  s_p.w0
#define s_nw  s_p.n
static row_t        s_cur, s_head;                /* the one that plays; the very first */
static uint32_t     s_len, s_pos;                 /* s_len: as far as the tape is known: nobody reads on to count it */
static bool         s_whole;                      /* and that is all of it */
static bool         s_has, s_has_head, s_ghost;   /* s_ghost: the song that plays isn't on the tape any more: s_pos is where it would be */
static struct { uint32_t at, id; } s_be[4];       /* queue_be */
static int          s_nbe;
static _Atomic uint32_t s_gen;
static uint32_t    *s_own, s_nown;                /* queue_set's list */

#define LOCK()   pthread_mutex_lock(&s_lock)
#define UNLOCK() pthread_mutex_unlock(&s_lock)

static int cmp(const row_t *a, const row_t *b) { return a->key != b->key ? (a->key < b->key ? -1 : 1) : (a->seq > b->seq) - (a->seq < b->seq); }

/* One reading of all the songs. Kept: the first `cap` from `bound` on (after), or the last `cap` before it; counted: those before it, and all */
typedef struct {
    row_t    bound;
    bool     after;
    uint32_t find, hint;                          /* and where is this song: of several the one nearest to hint */
    row_t    out[W], found, head;
    uint32_t n, below, total, cap;
    bool     got, has_head, whole;                /* whole: read to the end, so total is how many there are */
    uint32_t *hist;                               /* how many in each 1024th of the places */
} scan_t;

static bool scan(scan_t *c)
{
    c->n = c->below = c->total = 0;
    c->got = c->has_head = false;
    c->whole = true;
    if (!c->cap || c->cap > W) c->cap = W;
    const uint32_t cap = c->cap;
    const bool stops = !s_pos_fn && !c->hist;     /* as they come, what is wanted is all had at some row: no reading on from there */
    if (!s_src.next) return false;
    void *it = s_src.open ? s_src.open(s_src.arg) : s_src.arg;
    if (!it) return false;
    uint32_t id;
    for (uint32_t seq = 0; s_src.next(it, &id); seq++) {
        const row_t r = { s_pos_fn ? (id == s_first ? 0 : s_pos_fn(s_pos_arg, id)) : seq, id, seq };
        c->total++;
        if (c->hist) c->hist[r.key >> 22]++;
        if (!c->has_head || cmp(&r, &c->head) < 0) { c->head = r; c->has_head = true; }
        if (id == c->find) {
            const uint32_t d = seq > c->hint ? seq - c->hint : c->hint - seq, was = c->found.seq > c->hint ? c->found.seq - c->hint : c->hint - c->found.seq;
            if (!c->got || d < was) { c->found = r; c->got = true; }
        }
        const bool before = cmp(&r, &c->bound) < 0;
        c->below += before;
        if (stops && !before && (c->after ? c->n == cap && cmp(&r, &c->out[cap - 1]) > 0 : true)
            && (c->find == QUEUE_NONE || (c->got && seq >= c->hint && seq - c->hint >= (c->hint > c->found.seq ? c->hint - c->found.seq : 0)))) {
            c->whole = false;                     /* this row says there are more */
            break;
        }
        if (before == c->after) continue;
        if (c->n == cap && (c->after ? cmp(&r, &c->out[cap - 1]) >= 0 : cmp(&r, &c->out[0]) <= 0)) continue;
        if (c->n == cap) { if (c->after) c->n--; else { memmove(c->out, c->out + 1, (cap - 1) * sizeof *c->out); c->n--; } }
        uint32_t i = c->n;
        while (i && cmp(&r, &c->out[i - 1]) < 0) i--;
        memmove(c->out + i + 1, c->out + i, (c->n - i) * sizeof *c->out);
        c->out[i] = r;
        c->n++;
    }
    if (s_src.close) s_src.close(it);
    return true;
}

static void install(win_t *w, const scan_t *c)    /* lock held */
{
    memcpy(w->r, c->out, c->n * sizeof *w->r);
    w->n = c->n;
    w->w0 = c->after ? c->below : c->below - c->n;
    if (c->whole) {
        if (w == &s_p && s_whole && c->total != s_len) s_l.n = 0;        /* other songs: what the screen was at is read again when it asks */
        s_len = c->total;
        s_whole = true;
    } else if (c->total > s_len) { s_len = c->total; s_whole = false; }       /* known a little further */
    s_head = c->head;
    s_has_head = c->has_head;
    s_gen++;
}

static bool in(const win_t *w, uint32_t at) { return at >= w->w0 && at < w->w0 + w->n; }
static bool in_win(uint32_t at) { return in(&s_p, at); }

/* The rows from the song that plays on; `find` is that song from now on if it is there (hint: where it was). Player task. */
static bool around(uint32_t find, uint32_t hint, bool keep)
{
    scan_t *c = calloc(1, sizeof *c);
    if (!c) return false;
    c->after = true;
    c->find = find;
    c->hint = hint;
    bool ok = scan(c);
    row_t cur = s_cur;
    bool has = keep && s_has, ghost = false;
    if (ok) {
        if (c->got) { cur = c->found; has = true; }
        else if (has) { ghost = true; if (!s_pos_fn) cur.key = cur.seq; else cur.key = cur.id == s_first ? 0 : s_pos_fn(s_pos_arg, cur.id); }
        else if (c->n) { cur = c->out[0]; has = true; }
        uint32_t i = 0, pos = 0;
        while (i < c->n && cmp(&c->out[i], &cur)) i++;
        if (has && !(i < c->n && !ghost && (i + 1 < c->n || c->n == c->total))) {        /* not among the first: once more, from it on */
            c->bound = cur;
            ok = scan(c);
            pos = c->below;
        } else pos = i < c->n ? i : 0;
        if (ok) {
            LOCK();
            const uint32_t old = s_pos;
            s_len = 0; s_whole = false;
            install(&s_p, c);
            s_l.n = 0;
            s_cur = cur; s_has = has; s_ghost = ghost; s_pos = pos;
            int k = 0;
            for (int j = 0; j < s_nbe; j++) if (s_be[j].at == old && !ghost && keep) { s_be[k] = s_be[j]; s_be[k++].at = pos; }
            s_nbe = k;
            UNLOCK();
        }
    }
    free(c);
    return ok;
}

/* row `at` is among those kept in w; first: as its first. Player task. */
static bool ensure(win_t *w, uint32_t at, bool first)
{
    scan_t *c = NULL;
    bool ok = false;
    for (int tries = 0; tries < 100; tries++) {
        LOCK();
        const bool has = in(w, at) && (!first || w->w0 == at || (s_whole && w->w0 + w->n == s_len)), past = at >= s_len && s_whole;
        const uint32_t w0 = w->w0, nw = w->n;
        const row_t a = w->r[0], z = w->r[nw ? nw - 1 : 0], it = w->r[in(w, at) ? at - w0 : 0];
        const bool from = in(w, at) && !has;
        UNLOCK();
        if (has) { ok = true; break; }
        if (past || (!c && !(c = calloc(1, sizeof *c)))) break;
        free(c->hist); c->hist = NULL;
        c->find = QUEUE_NONE;
        c->cap = w->cap;
        if (from) { c->after = true; c->bound = it; }             /* from that very row on */
        else if (nw && at >= w0 + nw && at - (w0 + nw) < w->cap) { c->after = true; c->bound = z; c->bound.seq++; if (!c->bound.seq) c->bound.key++; }
        else if (nw && at < w0 && w0 - at <= w->cap) { c->after = false; c->bound = a; }
        else if (!s_pos_fn) { c->after = true; c->bound = (row_t){ at, 0, 0 }; }
        else {
            c->after = true;
            c->bound = (row_t){ 0, 0, 0 };
            if (!(c->hist = calloc(HIST, sizeof *c->hist)) || !scan(c)) break;
            uint32_t b = 0, sum = 0;
            while (b + 1 < HIST && sum + c->hist[b] <= at) sum += c->hist[b++];
            free(c->hist); c->hist = NULL;
            c->bound = (row_t){ b << 22, 0, 0 };
        }
        if (!scan(c)) break;
        LOCK();
        install(w, c);
        UNLOCK();
    }
    if (c) free(c->hist);
    free(c);
    return ok;
}

bool queue_make(const queue_src_t *src, queue_pos_fn pos, void *pos_arg, uint32_t first)
{
    LOCK();
    s_src = *src;
    s_pos_fn = pos;
    s_pos_arg = pos_arg;
    s_first = pos ? first : QUEUE_NONE;
    UNLOCK();
    return around(first, 0, false);           /* whoever looks meanwhile sees the tape before, whole */
}

bool queue_again(void)
{
    LOCK();
    const uint32_t id = s_has ? s_cur.id : QUEUE_NONE, hint = s_cur.seq;
    UNLOCK();
    if (!around(id, hint, true)) return true;
    LOCK();
    const bool stays = !s_ghost;
    UNLOCK();
    return stays;
}

bool queue_order(queue_pos_fn pos, void *pos_arg)
{
    LOCK();
    const uint32_t id = s_has ? s_cur.id : QUEUE_NONE, hint = s_cur.seq;
    s_pos_fn = pos;
    s_pos_arg = pos_arg;
    s_first = pos ? id : QUEUE_NONE;
    UNLOCK();
    return around(id, pos ? 0 : hint, true);
}

/* ---- a plain list as the tape ---- */
static void *own_open(void *arg) { (void)arg; return calloc(1, sizeof(uint32_t)); }
static bool own_next(void *it, uint32_t *id) { uint32_t *i = it; if (*i >= s_nown) return false; *id = s_own[(*i)++]; return true; }
static void own_close(void *it) { free(it); }
static const queue_src_t s_own_src = { own_open, own_next, own_close, NULL };

void queue_set(uint32_t *ids, uint32_t n, uint32_t first)
{
    free(s_own);
    s_own = ids;
    s_nown = ids ? n : 0;
    queue_make(&s_own_src, NULL, NULL, first);
}

bool queue_change(const uint32_t *ids, uint32_t n)
{
    uint32_t *mine = malloc((n + 1) * sizeof *mine);
    if (!mine) return true;
    if (n) memcpy(mine, ids, n * sizeof *mine);
    free(s_own);
    s_own = mine;
    s_nown = n;
    return queue_again();
}

static uint32_t id_at(uint32_t at)                /* lock held */
{
    for (int k = 0; k < s_nbe; k++) if (s_be[k].at == at) return s_be[k].id;
    if (at >= s_len && !(s_ghost && at == s_pos)) return QUEUE_NONE;
    if (at == s_pos && s_has && !s_ghost) return s_cur.id;
    if (in_win(at)) return s_win[at - s_w0].id;
    if (in(&s_l, at)) return s_l.r[at - s_l.w0].id;
    if (!at && s_has_head) return s_head.id;
    return QUEUE_NONE;
}

void queue_go(uint32_t at)
{
    LOCK();
    const bool same = at == s_pos && s_has && !s_ghost;
    UNLOCK();
    if (same || !ensure(&s_p, at, false)) return;
    LOCK();
    const bool in = in_win(at);
    if (in) { s_pos = at; s_cur = s_win[at - s_w0]; s_has = true; s_ghost = false; s_gen++; }
    const bool more = in && at + 1 < s_len && !in_win(at + 1);
    UNLOCK();
    if (more) ensure(&s_p, at + 1, false);        /* the one after it is always at hand */
}

uint32_t queue_fetch(uint32_t at)
{
    LOCK();
    uint32_t id = id_at(at);
    UNLOCK();
    if (id != QUEUE_NONE || !ensure(&s_p, at, false)) return id;
    LOCK();
    id = id_at(at);
    UNLOCK();
    return id;
}

/* A screen shows `rows` rows from `at` on, and not all of them are kept: those are read, and no more than those. Player task. */
void queue_look(uint32_t at, uint32_t rows)
{
    if (!rows || rows > W) rows = W;
    LOCK();
    bool have = true;
    for (uint32_t k = at; have && k < at + rows && !(k >= s_len && s_whole); k++) have = id_at(k) != QUEUE_NONE;
    if (!have && s_l.cap != rows) { s_l.cap = rows; s_l.n = 0; }
    UNLOCK();
    if (!have) ensure(&s_l, at, true);
}

bool queue_whole(void) { LOCK(); bool w = s_whole; UNLOCK(); return w; }
uint32_t queue_len(void) { LOCK(); uint32_t n = s_len; UNLOCK(); return n; }
uint32_t queue_pos(void) { LOCK(); uint32_t n = s_pos; UNLOCK(); return n; }
void queue_be(uint32_t at, uint32_t id)
{
    LOCK();
    int k = 0;
    while (k < s_nbe && s_be[k].at != at) k++;
    if (k == s_nbe && s_nbe == (int)(sizeof s_be / sizeof *s_be)) { memmove(s_be, s_be + 1, sizeof s_be - sizeof *s_be); k--; s_nbe--; }
    if (at < s_len) { s_be[k].at = at; s_be[k].id = id; if (k == s_nbe) s_nbe++; }
    UNLOCK();
}
uint32_t queue_id(uint32_t at) { LOCK(); uint32_t id = id_at(at); UNLOCK(); return id; }
uint32_t queue_generation(void) { return s_gen; }

static uint32_t next(uint8_t repeat, bool user)
{
    if (!s_len) return QUEUE_NONE;
    if (s_ghost) return s_pos < s_len ? s_pos : repeat != REPEAT_OFF || user ? 0 : QUEUE_NONE;      /* what took its place */
    if (repeat == REPEAT_ONE && !user) return s_pos;
    if (s_pos + 1 < s_len) return s_pos + 1;
    return repeat != REPEAT_OFF || user ? 0 : QUEUE_NONE;
}

uint32_t queue_next(uint8_t repeat, bool user) { LOCK(); uint32_t at = next(repeat, user); UNLOCK(); return at; }

void queue_view(uint8_t repeat, queue_view_t *v)
{
    LOCK();
    uint32_t at = next(repeat, false);
    const uint32_t rest = s_len > s_pos ? s_len - s_pos - !s_ghost : 0;
    *v = (queue_view_t){ .len = s_len, .whole = s_whole, .pos = s_pos, .next = at == QUEUE_NONE ? QUEUE_NONE : id_at(at),
                         .ahead = !s_len ? 0 : repeat == REPEAT_ALL ? s_len - !s_ghost : rest };
    UNLOCK();
}

bool queue_ahead(uint32_t k, uint32_t *at, uint32_t *id)
{
    LOCK();
    bool ok = s_len && k < s_len - !s_ghost;
    if (ok) {
        const uint64_t a = (uint64_t)s_pos + !s_ghost + k;
        *at = (uint32_t)(a % s_len);
        *id = a >= s_len && !s_whole ? QUEUE_NONE : id_at(*at);       /* not known to end there: no going round */
        ok = *id != QUEUE_NONE;                   /* further on than is kept: the list ends there until the tape gets there */
    }
    UNLOCK();
    return ok;
}

/* ---- the file: magic, how many, the ids, their sum ---- */
#define MAGIC 0x45504154u                         /* "TAPE" */
#define MOST  1000000u

static uint32_t sum(const uint32_t *ids, uint32_t n)
{
    uint32_t h = 2166136261u ^ n;
    for (uint32_t i = 0; i < n; i++) h = (h ^ ids[i]) * 16777619u;
    return h;
}

bool queue_save(const char *path, const uint32_t *ids, uint32_t n)
{
    char tmp[128];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp || n > MOST) return false;
    if (!n) { remove(tmp); remove(path); return true; }
    FILE *f = fopen(tmp, "wb");
    if (!f) return false;
    const uint32_t head[2] = { MAGIC, n }, end = sum(ids, n);
    bool ok = fwrite(head, sizeof head, 1, f) == 1 && fwrite(ids, sizeof *ids, n, f) == n && fwrite(&end, sizeof end, 1, f) == 1;
    ok = fclose(f) == 0 && ok;
    if (ok) { remove(path); ok = rename(tmp, path) == 0; }
    else remove(tmp);
    return ok;
}

static uint32_t load(const char *path, uint32_t **ids)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    uint32_t head[2], end, n = 0, *q = NULL;
    if (fread(head, sizeof head, 1, f) == 1 && head[0] == MAGIC && head[1] && head[1] <= MOST && (q = malloc(head[1] * sizeof *q))
        && fread(q, sizeof *q, head[1], f) == head[1] && fread(&end, sizeof end, 1, f) == 1 && end == sum(q, head[1])) n = head[1];
    fclose(f);
    if (n) *ids = q; else free(q);
    return n;
}

uint32_t queue_load(const char *path, uint32_t **ids)
{
    char tmp[128];
    *ids = NULL;
    const uint32_t n = load(path, ids);
    if (n || snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) return n;
    return load(tmp, ids);                        /* the power went between remove and rename */
}
