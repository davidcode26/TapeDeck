#include "net/knows.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MOST 200                             /* names: more than that is no group */
typedef struct { char name[KNOWS_NAME]; int64_t near_ms, utc; bool peer; } dev_t_;      /* peer: a device, not only somebody's old files */
typedef struct { uint8_t who, of; knows_far_t far, saved; } cell_t;                       /* saved: as knows_changed() last found it */
struct knows { dev_t_ *d; cell_t *c; int n, cells, room; bool changed; };                /* d[0] is this device */

static bool good(const char *n) { const size_t l = strlen(n); return l > 0 && l < KNOWS_NAME && strspn(n, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-") == l; }
static int find(const knows_t *k, const char *name) { for (int i = 0; i < k->n; i++) if (!strcmp(k->d[i].name, name)) return i; return -1; }
static int find_or_add(knows_t *k, const char *name)
{
    const int i = find(k, name);
    if (i >= 0) return i;
    if (!good(name) || k->n >= MOST) return -1;
    dev_t_ *d = realloc(k->d, (size_t)(k->n + 1) * sizeof *d);
    if (!d) return -1;
    k->d = d;
    d[k->n] = (dev_t_){ 0 };
    snprintf(d[k->n].name, KNOWS_NAME, "%s", name);
    return k->n++;
}
static cell_t *cell(const knows_t *k, int who, int of) { for (int i = 0; i < k->cells; i++) if (k->c[i].who == who && k->c[i].of == of) return &k->c[i]; return NULL; }
static bool more(knows_far_t a, knows_far_t b) { return a.edition != b.edition ? a.edition > b.edition : a.size > b.size; }
static bool same(knows_far_t a, knows_far_t b) { return a.edition == b.edition && a.size == b.size; }
static void is_peer(knows_t *k, int i) { if (i > 0 && !k->d[i].peer) k->d[i].peer = k->changed = true; }

knows_t *knows_new(const char *me)
{
    knows_t *k = calloc(1, sizeof *k);
    if (k && find_or_add(k, me) != 0) { knows_free(k); k = NULL; }
    return k;
}
void knows_free(knows_t *k) { if (k) { free(k->d); free(k->c); free(k); } }
void knows_forget(knows_t *k) { k->n = 1; k->cells = 0; k->changed = true; }

void knows_begin(knows_t *k, const char *who)
{
    const int w = find_or_add(k, who);
    if (w < 0) return;
    is_peer(k, w);
    for (int i = 0; i < k->cells; i++) if (k->c[i].who == w) k->c[i].far = (knows_far_t){ 0 };
}
void knows_far(knows_t *k, const char *who, const char *of, knows_far_t far, bool sure)
{
    const int w = find_or_add(k, who), o = find_or_add(k, of);
    if (w < 0 || o < 0) return;
    is_peer(k, w);
    cell_t *c = cell(k, w, o);
    if (!c) {
        if (k->cells == k->room) {
            cell_t *n = realloc(k->c, (size_t)(k->room + 32) * sizeof *n);
            if (!n) return;
            k->c = n;
            k->room += 32;
        }
        c = &k->c[k->cells++];
        *c = (cell_t){ .who = (uint8_t)w, .of = (uint8_t)o };
    }
    if (same(c->far, far) || (!sure && !more(far, c->far))) return;
    c->far = far;
}
static knows_far_t far_of(const knows_t *k, int w, int o) { const cell_t *c = w < 0 || o < 0 ? NULL : cell(k, w, o); return c ? c->far : (knows_far_t){ 0 }; }
knows_far_t knows_how_far(const knows_t *k, const char *who, const char *of) { return far_of(k, find(k, who), find(k, of)); }
void knows_seen(knows_t *k, const char *who, int64_t near_ms, int64_t utc)
{
    const int w = find_or_add(k, who);
    if (w <= 0) return;
    is_peer(k, w);
    if (near_ms) k->d[w].near_ms = near_ms;
    if (utc <= k->d[w].utc) return;
    if (utc / 86400 != k->d[w].utc / 86400) k->changed = true;           /* once a day is enough for the card */
    k->d[w].utc = utc;
}

/* the i-th of the others, as a place in d */
static int other(const knows_t *k, int i) { for (int d = 1; d < k->n; d++) if (k->d[d].peer && i-- == 0) return d; return -1; }
int knows_count(const knows_t *k) { int n = 0; for (int d = 1; d < k->n; d++) n += k->d[d].peer; return n; }
const char *knows_name(const knows_t *k, int i) { const int d = other(k, i); return d < 0 ? "" : k->d[d].name; }
bool knows_near(const knows_t *k, int i, int64_t now) { const int d = other(k, i); return d > 0 && k->d[d].near_ms && now - k->d[d].near_ms < KNOWS_NEAR_MS; }
static bool lacks(const knows_t *k, int w)
{
    for (int i = 0; i < k->cells; i++) if (k->c[i].who == 0 && k->c[i].of != w && more(k->c[i].far, far_of(k, w, k->c[i].of))) return true;      /* it knows its own best */
    return false;
}
bool knows_lacks(const knows_t *k, const char *who) { return lacks(k, find(k, who)); }
bool knows_waited(const knows_t *k, int i, int64_t utc)
{
    const int d = other(k, i);
    return d > 0 && lacks(k, d) && !(utc && k->d[d].utc && utc - k->d[d].utc > KNOWS_GONE_S);
}
uint32_t knows_sum(const knows_t *k, const char *who)
{
    const int w = find(k, who);
    uint32_t all = 0;
    for (int i = 0; i < k->cells; i++) {                                 /* in any order */
        const cell_t *c = &k->c[i];
        if (c->who != w || (!c->far.edition && !c->far.size)) continue;
        uint32_t h = 2166136261u;
        for (const char *s = k->d[c->of].name; *s; s++) h = (h ^ (uint8_t)*s) * 16777619u;
        h = (h ^ c->far.edition) * 16777619u;
        h = (h ^ c->far.size) * 16777619u;
        all += h ^ h >> 15;
    }
    return all;
}

/* "<device>\t\t<seen>", and "<device>\t<whose files>\t<edition>\t<bytes>" */
bool knows_line(const knows_t *k, int i, char *out, size_t cap)
{
    for (int d = 1; d < k->n; d++) if (k->d[d].peer && i-- == 0) { snprintf(out, cap, "%s\t\t%lld", k->d[d].name, (long long)k->d[d].utc); return true; }
    for (int c = 0; c < k->cells; c++) if (k->c[c].who && i-- == 0) {
        const cell_t *e = &k->c[c];
        snprintf(out, cap, "%s\t%s\t%u\t%u", k->d[e->who].name, k->d[e->of].name, (unsigned)e->far.edition, (unsigned)e->far.size);
        return true;
    }
    return false;
}
void knows_hear(knows_t *k, const char *line, const char *from)
{
    char who[KNOWS_NAME], of[KNOWS_NAME];
    const char *a = strchr(line, '\t'), *b = a ? strchr(a + 1, '\t') : NULL;
    if (!b || a - line >= KNOWS_NAME || b - a > KNOWS_NAME) return;
    snprintf(who, sizeof who, "%.*s", (int)(a - line), line);
    snprintf(of, sizeof of, "%.*s", (int)(b - a - 1), a + 1);
    if (!strcmp(who, k->d[0].name) || !strcmp(who, from)) return;        /* of itself, everybody knows better */
    if (!of[0]) { knows_seen(k, who, 0, strtoll(b + 1, NULL, 10)); return; }
    char *e;
    const uint32_t ed = (uint32_t)strtoul(b + 1, &e, 10);
    if (*e == '\t') knows_far(k, who, of, (knows_far_t){ ed, (uint32_t)strtoul(e + 1, NULL, 10) }, false);
}
/* A list that says the same again is no change, though knows_begin() has taken all away in between */
bool knows_changed(knows_t *k)
{
    bool yes = k->changed;
    k->changed = false;
    for (int i = 0; i < k->cells; i++) {
        cell_t *c = &k->c[i];
        if (c->who && !same(c->far, c->saved)) yes = true;               /* its own is on the card anyway */
        c->saved = c->far;
    }
    return yes;
}
