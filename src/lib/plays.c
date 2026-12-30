#include "lib/plays.h"
#include "streamdb/flow.h"
#include "lib/history.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define ROOM  (256 * 1024)                  /* for sorting new lines: some 1,500. Only the first time are there more */
#define VERSION 3                           /* 1 counted songs heard from another device of the group; 2 a song anew each time the ear had lost it */
#define FILES 4096                          /* 10 devices for 30 years */
#define WORTH 16384                        /* bytes of new lines, some 80 songs, before the table is written again */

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

/* ---- new lines, as rows --------------------------------------------------------------------------- */
/* A file is read at once, which the history is kept waiting for; its lines wait here until they are drawn. */
typedef struct {
    const list_t *l;
    flow_log_t   *logs;                     /* the files with a date, which get how far they were read; NULL for the lines without a date */
    uint32_t      first;                    /* of them, in l */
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
        if (!t->y != !w->logs) continue;
        w->pos = w->len = 0;
        if (t->y && w->at > w->month) month_from(w, w->at - 1);
        if (w->bad) return false;
        uint32_t to = t->from;
        if (t->y ? w->x != NULL : t->size > 0) {
            to = history_heard(t->path, t->y, t->m, w->x, t->from, keep_line, w);
            if (to == UINT32_MAX) { w->bad = true; return false; }
            w->files += to > t->from;
        }
        if (w->logs) w->logs[w->at - 1 - w->first].to = to;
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
/* use: go on from the table there is. What keeps the table up to date with the files is flow_logs */
static bool run(list_t *l, bool use, plays_fn fn)
{
    char tmp2[200];
    snprintf(tmp2, sizeof tmp2, "%su", s_tmp);
    uint32_t first = 0;                                                /* those without a date come first: see by_month */
    while (first < l->n && !l->f[first].y) first++;
    const uint32_t n = l->n - first;
    const size_t root = strlen(s_root);
    flow_log_t *logs = calloc(n + 1, sizeof *logs);
    if (!logs) return false;
    for (uint32_t i = 0; i < l->n; i++) l->f[i].from = 0;
    for (uint32_t i = 0; i < n; i++) logs[i] = (flow_log_t){ .path = l->f[first + i].path, .name = l->f[first + i].path + root, .size = l->f[first + i].size };
    flow_logs_t *t = flow_logs(s_path, VERSION, logs, n, !use);
    if (!t) { free(logs); return false; }
    for (uint32_t i = 0; i < n; i++) l->f[first + i].from = logs[i].from;

    new_t dated = { .l = l, .logs = logs, .first = first }, loose = { .l = l };
    flow_t *f = flow_logs_rows(t, new_row, &dated, ROOM, s_tmp, WORTH);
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
    s_info.written = flow_logs_done(t, ok);
    history_echoes_free(dated.x);
    free(dated.b);
    free(loose.b);
    free(logs);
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
