#include "lib/plays.h"
#include "streamdb/flow.h"
#include "lib/history.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define ROOM  (256 * 1024)                  /* for sorting new lines: some 1,500. Only the first time are there more */
#define VERSION 2                           /* 1 counted songs heard from another device of the group */
#define FILES 4096                          /* 10 devices for 30 years */
#define WORTH 16384                        /* bytes of new lines, some 80 songs, before the table is written again */
#define NEAR  64                            /* bytes before where reading ended: changed, if the file was */

typedef struct { uint64_t name; uint32_t to, near; } file_t;           /* a file of the history, as far as it is in the table */
typedef struct { uint32_t version, n; file_t f[]; } head_t;

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static char s_root[128], s_dir[160], s_path[180], s_tmp[180];
static plays_info_t s_info;

void plays_init(const char *root)
{
    snprintf(s_root, sizeof s_root, "%s", root);
    snprintf(s_dir, sizeof s_dir, "%s/Tables", root);
    snprintf(s_path, sizeof s_path, "%s/plays.tbl", s_dir);
    snprintf(s_tmp, sizeof s_tmp, "%s/plays-", s_dir);
}

void plays_last(plays_info_t *out) { pthread_mutex_lock(&s_lock); *out = s_info; pthread_mutex_unlock(&s_lock); }

static _Atomic bool s_forget;
static void forget_now(void) { if (s_forget && s_path[0]) { s_forget = false; remove(s_path); } }       /* lock held */

void plays_forget(void)
{
    s_forget = true;
    if (pthread_mutex_trylock(&s_lock)) return;                        /* it is being read: whoever does that sees to it */
    forget_now();
    pthread_mutex_unlock(&s_lock);
}

/* ---- the history's files ------------------------------------------------------------------------- */
typedef struct { char *path; uint32_t size, from; int y, m; } todo_t;                /* by month */
typedef struct { todo_t *f; uint32_t n, cap; bool ok; } list_t;

static bool list_one(void *arg, const char *path, int y, int m, uint32_t size)
{
    list_t *l = arg;
    if (l->n == l->cap) {
        const uint32_t cap = l->cap ? l->cap * 2 : 64;
        todo_t *t = cap <= FILES ? realloc(l->f, cap * sizeof *t) : NULL;
        if (!t) return l->ok = false;
        l->f = t;
        l->cap = cap;
    }
    char *p = strdup(path);
    if (!p) return l->ok = false;
    l->f[l->n++] = (todo_t){ p, size, 0, y, m };
    return true;
}

static int by_month(const void *a, const void *b) { const todo_t *x = a, *y = b; return (x->y * 12 + x->m) - (y->y * 12 + y->m); }
static void list_free(list_t *l) { for (uint32_t i = 0; i < l->n; i++) free(l->f[i].path); free(l->f); }

static uint64_t name_key(const char *path) { const size_t r = strlen(s_root); return flow_key(path + r, strlen(path + r)); }

static uint32_t near_end(const char *path, uint32_t to)
{
    char b[NEAR];
    const size_t n = to < NEAR ? to : NEAR;
    FILE *f = n ? fopen(path, "rb") : NULL;
    const bool ok = f && fseek(f, (long)(to - n), SEEK_SET) == 0 && fread(b, 1, n, f) == n;
    if (f) fclose(f);
    return ok ? (uint32_t)flow_key(b, n) : 0;
}

/* where to go on in each file. false: one that is in the table isn't what it was */
static bool compare(list_t *l, const head_t *h)
{
    uint32_t found = 0;
    for (uint32_t i = 0; i < l->n; i++) {
        todo_t *t = &l->f[i];
        t->from = 0;
        const uint64_t name = name_key(t->path);
        for (uint32_t k = 0; t->y && k < h->n; k++) {
            if (h->f[k].name != name) continue;
            if (t->size < h->f[k].to || (h->f[k].to && near_end(t->path, h->f[k].to) != h->f[k].near)) return false;
            t->from = h->f[k].to;
            found++;
            break;
        }
    }
    return found == h->n;
}

/* ---- new lines, as rows --------------------------------------------------------------------------- */
/* A file is read at once, which the history is kept waiting for; its lines wait here until they are drawn. */
typedef struct {
    const list_t *l;
    head_t       *head;                     /* gets how far it was read; NULL for the lines without a date */
    uint32_t      at, lines, files, month;  /* month: up to here x is good */
    hist_echo_t  *x;                        /* what in it was heard from another device; NULL: it has nothing new */
    char         *b;                        /* rows: order, length, text */
    size_t        len, cap, pos;
    bool          bad;
} new_t;

static void keep_line(void *arg, const char *path, const char *track, const char *artist, const char *title, uint32_t order, int times)
{
    new_t *w = arg;
    const char *const part[] = { path, track, artist, title };
    size_t n = 0;
    for (int i = 0; i < 4; i++) n += strlen(part[i]) + 1;
    if (n > FLOW_TEXT || w->bad) return;                               /* no line is that long: see LINE_CAP in history.c */
    if (w->len + 7 + n > w->cap) {
        const size_t cap = (w->cap ? w->cap * 2 : 16384) + n;
        char *b = realloc(w->b, cap);
        if (!b) { w->bad = true; return; }
        w->b = b;
        w->cap = cap;
    }
    const uint16_t len = (uint16_t)n;
    memcpy(w->b + w->len, &order, 4);
    memcpy(w->b + w->len + 4, &len, 2);
    w->b[w->len + 6] = times < 0;
    w->len += 7;
    for (int i = 0; i < 4; i++) { const size_t k = strlen(part[i]) + 1; memcpy(w->b + w->len, part[i], k); w->len += k; }
    w->lines++;
}

static uint32_t read_to(void *arg, const char *file)
{
    const list_t *l = ((const new_t *)arg)->l;
    for (uint32_t i = 0; i < l->n; i++) if (!strcmp(l->f[i].path, file)) return l->f[i].from;
    return UINT32_MAX;
}
/* A new line in one file may show that an old one in another was the same music: all files of a month are looked at together */
static void month_from(new_t *w, uint32_t i)
{
    const todo_t *f = w->l->f;
    bool grown = false;
    history_echoes_free(w->x);
    w->x = NULL;
    for (w->month = i; w->month < w->l->n && f[w->month].y == f[i].y && f[w->month].m == f[i].m; w->month++) grown |= f[w->month].size > f[w->month].from;
    if (grown && !(w->x = history_echoes(f[i].y, f[i].m, read_to, w))) w->bad = true;
}

static bool new_row(void *arg, flow_row_t *r)
{
    new_t *w = arg;
    while (w->pos == w->len) {
        if (w->bad || w->at == w->l->n) return false;
        const todo_t *t = &w->l->f[w->at++];
        if (!t->y != !w->head) continue;
        w->pos = w->len = 0;
        if (t->y && w->at > w->month) month_from(w, w->at - 1);
        if (w->bad) return false;
        uint32_t to = t->from;
        if (t->y ? w->x != NULL : t->size > 0) {
            to = history_heard(t->path, t->y, t->m, w->x, t->from, keep_line, w);
            if (to == UINT32_MAX) { w->bad = true; return false; }
            w->files += to > t->from;
        }
        if (w->head) w->head->f[w->head->n++] = (file_t){ name_key(t->path), to, near_end(t->path, to) };
    }
    if (w->bad) return false;
    uint32_t order;
    uint16_t len;
    memcpy(&order, w->b + w->pos, 4);
    memcpy(&len, w->b + w->pos + 4, 2);
    const char *text = w->b + w->pos + 7;
    *r = (flow_row_t){ flow_key(text, len), w->b[w->pos + 6] ? (uint32_t)-1 : 1, order, len, text };       /* -1: sums go round, so that takes one away */
    w->pos += 7 + (size_t)len;
    return true;
}

/* ---- the graph -------------------------------------------------------------------------------------- */
/* The new table can begin only when all new lines have been read, for it begins with how far that was. The sorting reads them all before it
 * gives the first row; so the first row that comes by here is early enough. */
typedef struct { flow_out_t *out; const head_t *head; bool tried; } save_t;
static size_t head_size(uint32_t n) { return sizeof(head_t) + n * sizeof(file_t); }

static bool save_row(void *arg, const flow_row_t *r)
{
    save_t *s = arg;
    if (!s->tried) { s->tried = true; s->out = flow_out(s_path, s->head, head_size(s->head->n)); }
    if (s->out && !flow_put(s->out, r)) { flow_done(s->out, false); s->out = NULL; }        /* a full card: the counts are right all the same */
    return true;
}

/* the table there is; NULL: none that can be used. head: what it was written with, to be freed */
static flow_t *open_table(head_t **head)
{
    FILE *f = fopen(s_path, "rb");
    uint32_t v[4];                                                     /* what every table begins with (flow.c), then version and n */
    const bool ok = f && fread(v, 1, sizeof v, f) == sizeof v && v[2] == VERSION && v[3] <= FILES && v[1] == head_size(v[3]);
    if (f) fclose(f);
    *head = ok ? calloc(1, v[1]) : NULL;
    return *head ? flow_table(s_path, *head, v[1]) : NULL;
}

/* use: go on from the table there is */
static bool run(list_t *l, bool use, plays_fn fn)
{
    char tmp2[200];
    snprintf(tmp2, sizeof tmp2, "%su", s_tmp);
    head_t *old = NULL;
    flow_t *table = use ? open_table(&old) : NULL;
    if (use && (!table || !compare(l, old))) { flow_free(table); free(old); return false; }
    if (!use) for (uint32_t i = 0; i < l->n; i++) l->f[i].from = 0;

    head_t *head = calloc(1, head_size(l->n));
    if (!head) { flow_free(table); free(old); return false; }
    head->version = VERSION;
    uint32_t more = 0;
    for (uint32_t i = 0; i < l->n; i++) if (l->f[i].y) more += l->f[i].size - l->f[i].from;

    new_t dated = { .l = l, .head = head }, loose = { .l = l };
    save_t save = { .head = head };
    flow_t *f = table;
    if (!use || more) {
        f = flow_sort(flow_calls(new_row, &dated), ROOM, s_tmp);
        if (table) f = flow_merge(table, f);
        f = flow_sum(f);
        if (!use || more >= WORTH) f = flow_tee(f, save_row, &save);
    }
    f = flow_sum(flow_merge(f, flow_sort(flow_calls(new_row, &loose), ROOM / 4, tmp2)));

    flow_row_t r;
    char full[400];
    s_info = (plays_info_t){ .anew = !use };
    while (f && flow_next(f, &r)) {
        const char *part[4], *p = r.text, *end = r.text + r.len;
        int k = 0;
        for (; k < 4 && p < end; k++) { part[k] = p; p += strnlen(p, (size_t)(end - p)) + 1; }
        if (k < 4 || p != end || r.text[r.len - 1]) continue;
        snprintf(full, sizeof full, "%s/%s", s_root, part[0]);
        if (r.n) fn(full, part[1], part[2], part[3], r.at, r.n);
        s_info.rows++;
    }
    const bool ok = flow_ok(f) && !dated.bad && !loose.bad;
    s_info.lines = dated.lines + loose.lines;
    s_info.files = dated.files + loose.files;
    flow_free(f);                                                      /* the old table is closed before the new one takes its place */
    s_info.written = save.out && flow_done(save.out, ok);
    history_echoes_free(dated.x);
    free(dated.b);
    free(loose.b);
    free(head);
    free(old);
    return ok;
}

bool plays_all(void (*begin)(void), plays_fn fn)
{
    if (!s_root[0]) return false;
    pthread_mutex_lock(&s_lock);
    forget_now();
    mkdir(s_dir, 0775);
    list_t l = { .ok = true };
    bool ok = history_files(list_one, &l) && l.ok;
    if (ok && l.n) qsort(l.f, l.n, sizeof *l.f, by_month);
    if (ok) {
        begin();
        ok = run(&l, true, fn);
        if (!ok) { remove(s_path); begin(); ok = run(&l, false, fn); }
    }
    list_free(&l);
    forget_now();
    pthread_mutex_unlock(&s_lock);
    if (s_forget) plays_forget();                                      /* said just between the two */
    return ok;
}
