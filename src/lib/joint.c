#include "lib/joint.h"

#include "songid/song_id.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define PIECES 24                                            /* of one line, at most */
#define TEXT   200
#define NOBODY UINT32_MAX

/* ---- texts, in blocks: thousands of small pieces would fill a board's internal memory, where small ones go ---- */
#define BLOCK 8160
typedef struct block { struct block *next; size_t used; char b[]; } block_t;
static char *keep(block_t **l, const char *t)                /* NULL: no memory */
{
    const size_t n = strlen(t) + 1;
    if (!*l || (*l)->used + n > BLOCK) {
        block_t *b = malloc(sizeof *b + (n > BLOCK ? n : BLOCK));
        if (!b) return NULL;
        b->next = *l; b->used = 0;
        *l = b;
    }
    char *to = memcpy((*l)->b + (*l)->used, t, n);
    (*l)->used += n;
    return to;
}
static void blocks_drop(block_t *l) { while (l) { block_t *b = l; l = b->next; free(b); } }

/* ---- texts, each once, by number ---- */
typedef struct { char **text; block_t *in; uint32_t *slot, n, cap, slots; } names_t;
static uint32_t hash(const char *t) { uint32_t h = 2166136261u; for (; *t; t++) h = (h ^ (uint8_t)*t) * 16777619u; return h; }
static uint32_t look(const names_t *a, const char *t, uint32_t *at)
{
    if (!a->slots) return NOBODY;
    for (uint32_t i = hash(t) & (a->slots - 1);; i = (i + 1) & (a->slots - 1)) {
        *at = i;
        if (a->slot[i] == NOBODY || !strcmp(a->text[a->slot[i]], t)) return a->slot[i];
    }
}
static uint32_t name_add(names_t *a, const char *t)          /* NOBODY: no memory */
{
    uint32_t at = 0, i = look(a, t, &at);
    if (i != NOBODY) return i;
    if (a->n * 2 >= a->slots) {
        const uint32_t slots = a->slots ? a->slots * 2 : 512;
        uint32_t *s = malloc(slots * sizeof *s);
        if (!s) return NOBODY;
        memset(s, 0xff, slots * sizeof *s);
        for (uint32_t k = 0; k < a->n; k++) { uint32_t p = hash(a->text[k]) & (slots - 1); while (s[p] != NOBODY) p = (p + 1) & (slots - 1); s[p] = k; }
        free(a->slot);
        a->slot = s; a->slots = slots;
        look(a, t, &at);
    }
    if (a->n == a->cap) {
        char **x = realloc(a->text, (a->cap = a->cap ? a->cap * 2 : 256) * sizeof *x);
        if (!x) { a->cap = a->n; return NOBODY; }
        a->text = x;
    }
    if (!(a->text[a->n] = keep(&a->in, t))) return NOBODY;
    return a->slot[at] = a->n++;
}
static void names_drop(names_t *a) { blocks_drop(a->in); free(a->text); free(a->slot); *a = (names_t){ 0 }; }

struct joint {
    names_t   who;                                           /* what an artist is known by: small letters, no The */
    char    **name;
    block_t  *names;                                         /* what they point into */
    uint32_t *first, *of, *lfirst, *lines, n;
};

/* ---- a line in pieces ---- */
typedef struct { char t[PIECES][TEXT]; int n; } cut_t;
static bool word_at(const char *p, const char *w) { const size_t n = strlen(w); return !strncasecmp(p, w, n) && !isalnum((uint8_t)p[n]) && p[n] != '_' && !((uint8_t)p[n] & 0x80); }
static size_t spaces(const char *p) { size_t n = 0; while (isspace((uint8_t)p[n])) n++; return n; }
/* How long what parts two artists is, if it begins here. 0: it doesn't */
static size_t sure(const char *p)
{
    static const char *const FEAT[] = { "feat", "ft", "featuring" }, *const VS[] = { "vs", "versus" };
    size_t n = 0, blank = spaces(p);
    while (isspace((uint8_t)p[n]) || p[n] == '(' || p[n] == '[') n++;
    size_t w = 0;
    for (int i = 0; n && i < 3; i++) if (word_at(p + n, FEAT[i])) w = n + strlen(FEAT[i]);
    for (int i = 0; blank && i < 2; i++) if (word_at(p + blank, VS[i])) w = blank + strlen(VS[i]);
    if (!w) return 0;
    if (p[w] == '.') w++;
    return w + spaces(p + w);
}
static size_t feat_only(const char *p)
{
    const size_t b = spaces(p);
    return b && (word_at(p + b, "vs") || word_at(p + b, "versus")) ? 0 : sure(p);
}
static size_t maybe(const char *p)
{
    const size_t b = spaces(p);
    size_t n = 0, s;
    const char *q = p + b;
    if (*q == ',' && (s = spaces(q + 1))) {
        if (!strcasecmp(q + 1 + s, "the")) return 0;        /* Cure, The */
        n = 1 + s;
        const size_t w = q[n] == '&' ? 1 : !strncasecmp(q + n, "and", 3) ? 3 : 0;
        if (w && (s = spaces(q + n + w))) n += w + s;
    } else if (*q == ';' || *q == '/') n = 1;
    else if (b && (*q == '&' || *q == '+') && spaces(q + 1)) n = 1;
    else if (b && !strncasecmp(q, "and", 3) && spaces(q + 3)) n = 3;
    else if (b && !strncasecmp(q, "with", 4) && spaces(q + 4)) n = 4;
    return n ? b + n + spaces(q + n) : 0;
}
static size_t dash(const char *p) { return strncmp(p, " - ", 3) ? 0 : 3; }

static void bare(char out[TEXT], const char *t)
{
    char x[TEXT];
    const size_t n = strlen(t);
    if (n > 5 && !strcasecmp(t + n - 5, ", the")) { snprintf(x, sizeof x, "%.*s", (int)(n - 5), t); t = x; }      /* Cure, The */
    text_plain(out, TEXT, t);
    if (!strncmp(out, "the ", 4)) memmove(out, out + 4, strlen(out + 4) + 1);
}
static void tidy(char *t)
{
    #define EDGE(c) ((c) == ' ' || (c) == '-')
    size_t a = 0, n = strlen(t);
    while (EDGE(t[a])) a++;
    while (n > a && EDGE(t[n - 1])) n--;
    memmove(t, t + a, n - a);
    t[n -= a] = 0;
    int open = 0;
    for (const char *p = t; *p; p++) open += *p == '(' || *p == '[' ? 1 : *p == ')' || *p == ']' ? -1 : 0;
    if (open < 0 && (t[n - 1] == ')' || t[n - 1] == ']')) t[--n] = 0;
    if (open > 0 && (*t == '(' || *t == '[')) memmove(t, t + 1, n);
}
static void cut(const char *t, size_t (*parts)(const char *), bool inside, cut_t *o)     /* inside: brackets too */
{
    const char *from = t;
    int open = 0;
    o->n = 0;
    #define PIECE(to) do { if (o->n < PIECES) { snprintf(o->t[o->n], TEXT, "%.*s", (int)((to) - from), from); tidy(o->t[o->n]); if (*o->t[o->n]) o->n++; } } while (0)
    for (const char *p = t; *p;) {
        const size_t n = (!open || inside) && p > t ? parts(p) : 0;
        if (n) { PIECE(p); from = p += n; continue; }
        if (*p == '(') open++; else if (*p == ')' && open) open--;
        p++;
    }
    PIECE(from + strlen(from));
}

/* ---- */
typedef struct { uint32_t own, met; bool more; } known_t;   /* songs alone; with whom it was met, and with others too */
typedef struct { joint_t *j; known_t *k; uint32_t cap; names_t said; uint32_t *times, *whose, saids; bool ok; } work_t;
static uint32_t who(work_t *w, const char *name)
{
    char b[TEXT];
    bare(b, name);
    if (!*b) snprintf(b, sizeof b, "\1%s", name);            /* "!!!": nothing but signs */
    const uint32_t i = name_add(&w->j->who, b);
    if (i == NOBODY) { w->ok = false; return i; }
    if (i >= w->cap) {
        const uint32_t cap = w->cap ? w->cap * 2 : 256;
        known_t *k = realloc(w->k, cap * sizeof *k);
        if (!k) { w->ok = false; return NOBODY; }
        for (uint32_t x = w->cap; x < cap; x++) k[x] = (known_t){ 0, NOBODY, false };
        w->k = k; w->cap = cap;
    }
    return i;
}
static void says(work_t *w, uint32_t i, const char *name, uint32_t times)
{
    const uint32_t s = w->ok ? name_add(&w->said, name) : NOBODY;
    if (s == NOBODY) { w->ok = false; return; }
    if (s >= w->saids) {
        const uint32_t cap = w->saids ? w->saids * 2 : 256;
        uint32_t *t = realloc(w->times, cap * sizeof *t);
        if (t) w->times = t;
        uint32_t *o = t ? realloc(w->whose, cap * sizeof *o) : NULL;
        if (!o) { w->ok = false; return; }
        w->whose = o;
        memset(w->times + w->saids, 0, (cap - w->saids) * sizeof *t);
        w->saids = cap;
    }
    w->times[s] += times;
    w->whose[s] = i;
}
static bool one_of(const char *t, const char *const *l) { for (; *l; l++) if (!strcmp(t, *l)) return true; return false; }
static bool known(const work_t *w, uint32_t i, const char *name) { return w->k[i].own || (w->k[i].more && !word_at(name, "the")); }

/* The pieces of p that are artists of their own. false: it is one */
static bool each(work_t *w, const char *p, uint32_t songs, cut_t *q)
{
    static const char *const NOT[] = { "et al", "various", "others", "friends", NULL }, *const PART[] = { "the", "various", "jr", "inc", "", NULL };
    static const char *const HIS[] = { "the", "his", "her", "their" };
    cut(p, maybe, false, q);
    if (q->n < 2) return false;
    char b[TEXT];
    bare(b, p);
    if (!strcmp(b, "above beyond")) return false;
    bool all = true, any = false, single = true, whole = true;
    uint32_t most = 0;
    int n = 0;
    for (int i = 0; i < q->n; i++) {
        bare(b, q->t[i]);
        if (one_of(b, NOT)) continue;
        whole &= b[0] && b[1] && !one_of(b, PART);
        const uint32_t x = who(w, q->t[i]);
        if (!w->ok) return false;
        const bool k = known(w, x, q->t[i]);
        all &= k; any |= k;
        single &= !strchr(b, ' ');
        if (w->k[x].own > most) most = w->k[x].own;
        if (n != i) memmove(q->t[n], q->t[i], TEXT);
        n++;
    }
    q->n = n;
    if (n == 1) return true;
    if (!n || !whole) return false;
    bool band = false;                                       /* Derek & The Dominos */
    for (int i = 0; n == 2 && i < 4; i++) band |= word_at(q->t[1], HIS[i]);
    band = band && w->k[who(w, q->t[0])].own < 3;
    const uint32_t many = songs * 5 > 10 ? songs * 5 : 10;
    return band || (n == 2 && single && most < many) ? all : any;
}

joint_t *joint_split(const char *(*line)(void *, uint32_t), const uint32_t *songs, void *ctx, uint32_t n)
{
    joint_t *j = calloc(1, sizeof *j);
    cut_t *a = malloc(3 * sizeof *a), *q = a + 1, *o = a + 2;
    work_t w = { .j = j, .ok = j && a };
    uint32_t cap = n + 16, m = 0;
    char t[TEXT];
    if (w.ok) { j->n = n; j->first = malloc((n + 1) * sizeof *j->first); j->of = malloc(cap * sizeof *j->of); w.ok = j->first && j->of; }
    for (int pass = 0; w.ok && pass < 2; pass++) for (uint32_t i = 0; w.ok && i < n; i++) {       /* who plays alone; then who plays now with one, now with another */
        snprintf(t, sizeof t, "%s", line(ctx, i));
        cut(t, sure, false, a);
        for (int k = 0; w.ok && k < a->n; k++) {
            cut(a->t[k], maybe, false, q);
            if (!pass) {
                if (q->n > 1) continue;
                const uint32_t x = who(&w, a->t[k]);
                if (w.ok) { w.k[x].own += songs[i]; says(&w, x, a->t[k], songs[i]); }
                continue;
            }
            uint32_t x[PIECES];
            for (int y = 0; q->n > 1 && w.ok && y < q->n; y++) x[y] = who(&w, q->t[y]);
            for (int y = 0; q->n > 1 && w.ok && y < q->n; y++) {
                if (!strchr(j->who.text[x[y]], ' ')) continue;
                for (int z = 0; z < q->n; z++) if (x[z] != x[y]) { if (w.k[x[y]].met == NOBODY) w.k[x[y]].met = x[z]; else w.k[x[y]].more |= w.k[x[y]].met != x[z]; }
                says(&w, x[y], q->t[y], 1);
            }
        }
    }
    for (uint32_t i = 0; w.ok && i < n; i++) {
        snprintf(t, sizeof t, "%s", line(ctx, i));
        cut(t, sure, false, a);
        o->n = 0;
        for (int k = 0; w.ok && k < a->n; k++) {
            const bool apart = each(&w, a->t[k], songs[i], q);
            if (!apart) { if (o->n < PIECES) memcpy(o->t[o->n++], a->t[k], TEXT); }
            else for (int y = 0; y < q->n && o->n < PIECES; y++) memcpy(o->t[o->n++], q->t[y], TEXT);
        }
        if (w.ok && o->n == 1 && strstr(t, " - ")) {         /* only for those who are well known here */
            cut(t, dash, true, q);
            bool all = q->n > 1;
            for (int y = 0; all && y < q->n; y++) { const uint32_t x = who(&w, q->t[y]); all = w.ok && w.k[x].own > 2; }
            if (all) memcpy(o, q, sizeof *o);
        }
        if (!o->n) { memcpy(o->t[0], t, TEXT); o->n = 1; }
        j->first[i] = m;
        for (int y = 0; w.ok && y < o->n; y++) {
            const uint32_t x = who(&w, o->t[y]);
            bool had = !w.ok;
            for (uint32_t z = j->first[i]; z < m; z++) had |= j->of[z] == x;
            if (had) continue;
            if (m == cap) { uint32_t *more = realloc(j->of, (cap *= 2) * sizeof *more); if (!more) { w.ok = false; break; } j->of = more; }
            j->of[m++] = x;
            says(&w, x, o->t[y], 0);
        }
    }
    /* only those who are in some line, by new numbers */
    uint32_t *to = w.ok ? malloc((j->who.n + 1) * sizeof *to) : NULL, *best = w.ok ? malloc((j->who.n + 1) * sizeof *best) : NULL, e = 0;
    if ((w.ok = to && best)) {
        j->first[n] = m;
        memset(to, 0xff, (j->who.n + 1) * sizeof *to);
        memset(best, 0xff, (j->who.n + 1) * sizeof *best);
        for (uint32_t i = 0; i < w.said.n; i++) { uint32_t *b = &best[w.whose[i]]; if (*b == NOBODY || w.times[i] > w.times[*b]) *b = i; }
        names_t was = j->who;
        j->who = (names_t){ 0 };
        j->name = calloc(was.n + 1, sizeof *j->name);
        w.ok = j->name != NULL;
        for (uint32_t i = 0; w.ok && i < m; i++) {
            uint32_t *x = &to[j->of[i]];
            if (*x == NOBODY) {
                *x = name_add(&j->who, was.text[j->of[i]]);
                w.ok = *x != NOBODY && (j->name[*x] = keep(&j->names, w.said.text[best[j->of[i]]])) != NULL;
                e = j->who.n;
            }
            j->of[i] = *x;
        }
        names_drop(&was);
    }
    free(to); free(best);
    if (w.ok) {
        j->lfirst = calloc(e + 2, sizeof *j->lfirst);
        j->lines = malloc((m + 1) * sizeof *j->lines);
        w.ok = j->lfirst && j->lines;
    }
    if (w.ok) {
        for (uint32_t i = 0; i < m; i++) j->lfirst[j->of[i] + 2]++;
        for (uint32_t i = 2; i < e + 2; i++) j->lfirst[i] += j->lfirst[i - 1];
        for (uint32_t i = 0; i < n; i++) for (uint32_t z = j->first[i]; z < j->first[i + 1]; z++) j->lines[j->lfirst[j->of[z] + 1]++] = i;
    }
    names_drop(&w.said);
    free(w.k); free(w.times); free(w.whose); free(a);
    if (w.ok) return j;
    joint_free(j);
    return NULL;
}
static int pieces(const joint_t *j, const char *t, bool feat, char out[][TEXT], int most)
{
    cut_t *a = malloc(2 * sizeof *a), *q = a + 1;
    int n = 0;
    if (!a) return 0;
    cut(t, feat ? feat_only : sure, false, a);
    for (int i = feat; i < a->n; i++) {
        if (feat) for (char *c = a->t[i]; *c; c++) if (*c == '(' || *c == '[' || *c == ')' || *c == ']') { *c = 0; tidy(a->t[i]); break; }       /* "feat. A) [Live]" */
        cut(a->t[i], maybe, false, q);
        bool some = !j;
        for (int k = 0; k < q->n; k++) some |= joint_find(j, q->t[k]) != NOBODY;
        if (!some || !q->n) { q->n = 1; memcpy(q->t[0], a->t[i], TEXT); }
        for (int k = 0; k < q->n && n < most; k++) if (*q->t[k]) memcpy(out[n++], q->t[k], TEXT);
    }
    free(a);
    return n;
}
int joint_pieces(const joint_t *j, const char *t, char out[][TEXT], int most) { return pieces(j, t, false, out, most); }
int joint_feat(const joint_t *j, const char *t, char out[][TEXT], int most)   { return pieces(j, t, true, out, most); }
void joint_free(joint_t *j)
{
    if (!j) return;
    blocks_drop(j->names);
    names_drop(&j->who);
    free(j->name); free(j->first); free(j->of); free(j->lfirst); free(j->lines);
    free(j);
}
uint32_t    joint_artists(const joint_t *j) { return j->who.n; }
const char *joint_name(const joint_t *j, uint32_t a) { return j->name[a]; }
uint32_t    joint_find(const joint_t *j, const char *name)
{
    char b[TEXT];
    uint32_t at;
    if (!j) return NOBODY;
    bare(b, name);
    if (!*b) snprintf(b, sizeof b, "\1%s", name);
    return look(&j->who, b, &at);
}
const uint32_t *joint_of(const joint_t *j, uint32_t line, uint32_t *n) { *n = j->first[line + 1] - j->first[line]; return j->of + j->first[line]; }
const uint32_t *joint_lines(const joint_t *j, uint32_t a, uint32_t *n) { *n = j->lfirst[a + 1] - j->lfirst[a]; return j->lines + j->lfirst[a]; }
