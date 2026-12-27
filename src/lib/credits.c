#include "lib/credits.h"

#include "songid/song_id.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#define WORDS 24
static const char *const MIX[] = { "mix", "remix", "rmx", "dub", "rework", "bootleg", "remixed", "mixed", NULL };        /* who made it stands before */
static const char *const KIND[] = { "edit", "version", "refix", "reprise", "vip", NULL };                               /* or only what it is like */
static const char *const PLAIN[] = { "radio", "club", "extended", "original", "album", "single", "live", "instrumental", "acoustic", "demo", "remaster", "remastered", "main", "full",
    "vocal", "short", "long", "inch", "bonus", "track", "part", "pt", "intro", "outro", "the", "a", "an", "and", "of", "in", "at", "from", "for", "my", "cd", "lp", "ep", "12", "7", "12in",
    "7in", "dance", "video", "promo", "clean", "explicit", "dirty", "unplugged", "session", "take", "alternate", "alternative", "early", "late", "new", "old", "special", "classic", "mono",
    "stereo", "digital", "bonus", "hidden", "cut", "length", "hour", "dj", "house", "trance", "techno", "ambient", "piano", "deep", "hard", "night", "summer", "street", "final", "first",
    "second", "us", "uk", "continuous", "megamix", "underground", "party", "disco", "chill", "chillout", "drum", "bass", "breakbeat", "dubstep", "electro", "progressive", "mixes", NULL };

typedef struct { char w[WORDS][64]; int n; } words_t;
static bool in(const char *w, const char *const *l) { for (; *l; l++) if (!strcmp(w, *l)) return true; return false; }
static bool plain(const char *w)
{
    if (in(w, PLAIN) || in(w, MIX) || in(w, KIND)) return true;
    return strlen(w) == 4 && strspn(w, "0123456789") == 4 && (*w == '1' || *w == '2');       /* a year */
}
/* The words as they stand; low: what they are known by */
static void words(const char *t, size_t len, words_t *o)
{
    o->n = 0;
    for (size_t i = 0; i < len && o->n < WORDS;) {
        while (i < len && isspace((uint8_t)t[i])) i++;
        const size_t a = i;
        while (i < len && !isspace((uint8_t)t[i])) i++;
        if (i > a) snprintf(o->w[o->n++], sizeof *o->w, "%.*s", (int)(i - a), t + a);
    }
}
static void low(char out[64], const char *w) { text_plain(out, 64, w); }
static void join(const words_t *w, int n, char out[CREDIT]) { size_t at = 0; *out = 0; for (int i = 0; i < n && at < CREDIT; i++) at += (size_t)snprintf(out + at, CREDIT - at, "%s%s", i ? " " : "", w->w[i]); }
static bool nobody(const words_t *w, int n) { char l[64]; for (int i = 0; i < n; i++) { low(l, w->w[i]); if (*l && !plain(l)) return false; } return true; }

/* What stands in brackets, one after another. NULL: no more */
static const char *bracket(const char *p, size_t *len)
{
    while (*p && *p != '(' && *p != '[') p++;
    if (!*p) return NULL;
    const char open = *p, close = open == '(' ? ')' : ']', *from = ++p;
    int deep = 1;
    for (; *p; p++) { if (*p == open) deep++; else if (*p == close && !--deep) break; }
    *len = (size_t)(p - from);
    return from;
}
static bool says_mix(const char *t, size_t len, bool *made)  /* made: a word before which stands who made it */
{
    words_t w;
    char l[64];
    bool any = false;
    words(t, len, &w);
    *made = false;
    for (int i = 0; i < w.n; i++) { low(l, w.w[i]); if (in(l, MIX)) any = *made = true; else if (in(l, KIND)) any = true; }
    return any;
}

static int add(const joint_t *j, const char *name, char out[][CREDIT], int n, int most)
{
    char a[CREDIT], b[CREDIT];
    const uint32_t who = joint_find(j, name);
    if (who != UINT32_MAX) name = joint_name(j, who);
    text_plain(a, sizeof a, name);
    if (!*a || n >= most) return n;
    for (int i = 0; i < n; i++) { text_plain(b, sizeof b, out[i]); if (!strcmp(a, b)) return n; }
    snprintf(out[n], CREDIT, "%s", name);
    return n + 1;
}
/* "Lamp 69 Future Mix", "The Lark's Late Night Mix": who that is */
static bool maker(const joint_t *j, const char *piece, bool made, char out[CREDIT])
{
    words_t w;
    char l[64];
    words(piece, strlen(piece), &w);
    int end = 0;                                             /* up to the first word that says mix */
    while (end < w.n) { low(l, w.w[end]); if (in(l, MIX) || in(l, KIND)) break; end++; }
    for (int n = end; n > 0; n--) {                          /* somebody who is known here */
        join(&w, n, out);
        if (!nobody(&w, n) && joint_find(j, out) != UINT32_MAX) return true;
    }
    for (int i = 0; i < end && i < 5; i++) {                 /* whose it is */
        char *x = w.w[i];
        const size_t n = strlen(x);
        const size_t cut = n > 2 && !strcasecmp(x + n - 2, "'s") ? 2 : n > 4 && !strcasecmp(x + n - 4, "\xe2\x80\x99s") ? 4 : n > 2 && !strcasecmp(x + n - 2, "s'") ? 1 : 0;
        if (!cut) continue;
        x[n - cut] = 0;
        join(&w, i + 1, out);
        return !nobody(&w, i + 1);
    }
    if (!made) return false;
    while (end) { low(l, w.w[end - 1]); if (*l && !plain(l)) break; end--; }
    join(&w, end, out);
    return end > 0 && end <= 5;
}
/* A title that says whose song it is, "E _ Song", "E / Song", "Song - E (F Mix)": what stands before and after. sure: it can only be the first way round */
static bool sides(const char *title, char before[CREDIT], char after[CREDIT], bool *sure)
{
    static const char *const by[] = { " _ ", " / ", " - " };
    for (int i = 0; i < 3; i++) {
        const char *a = strstr(title, by[i]), *b = a;
        if (!a || a == title) continue;
        for (const char *q; (q = strstr(b + 1, by[i]));) b = q;
        snprintf(before, CREDIT, "%.*s", (int)(a - title), title);
        snprintf(after, CREDIT, "%s", b + 3);
        after[strcspn(after, "([")] = 0;
        *sure = !i;
        return true;
    }
    return false;
}
static bool somebody(const char *t)                          /* not a number or "Original Mix" */
{
    words_t w;
    words(t, strlen(t), &w);
    return t[strspn(t, "0123456789. ")] && !nobody(&w, w.n);
}
/* those in it; known: only who is known here */
static int whose(const joint_t *j, const char *t, bool known, char out[][CREDIT], int n, int most)
{
    char part[8][CREDIT];
    if (!somebody(t)) return n;
    if (joint_find(j, t) != UINT32_MAX) return add(j, t, out, n, most);
    const int m = joint_pieces(j, t, part, 8);
    for (int i = 0; i < m; i++) if (somebody(part[i]) && (!known || joint_find(j, part[i]) != UINT32_MAX)) n = add(j, part[i], out, n, most);
    return n;
}
int credits_of(const joint_t *j, const char *title, char out[][CREDIT], int most)
{
    enum { P = 8 };
    static const char *const BY[] = { "remixed by ", "remix by ", "mixed by ", "mix by ", "rmx by " };
    char part[P][CREDIT], t[CREDIT], name[CREDIT];
    int n = 0;
    size_t len;
    bool sure;
    if (sides(title, t, name, &sure) && !(n = whose(j, t, !sure, out, 0, most))) n = whose(j, name, true, out, 0, most);
    const int k = joint_feat(j, title, part, P);             /* the first one is the song */
    for (int i = 0; i < k; i++) n = add(j, part[i], out, n, most);
    for (const char *p = title; (p = bracket(p, &len)); p += len) {
        bool made;
        if (!says_mix(p, len, &made)) continue;
        snprintf(t, sizeof t, "%.*s", (int)len, p);
        const char *from = t;
        bool by = false;
        for (size_t i = 0; !by && i < sizeof BY / sizeof *BY; i++) for (const char *q = t; *q; q++) if (!strncasecmp(q, BY[i], strlen(BY[i]))) { from = q + strlen(BY[i]); by = true; break; }
        const int m = joint_pieces(j, from, part, P);
        for (int i = 0; i < m; i++) if (by || (i < m - 1 && made)) n = add(j, part[i], out, n, most); else if (maker(j, part[i], made, name)) n = add(j, name, out, n, most);
    }
    return n;
}

/* does it begin with this name? Both as text_plain has them, without The */
static void known_by(char out[CREDIT], const char *t) { text_plain(out, CREDIT, t); if (!strncmp(out, "the ", 4)) memmove(out, out + 4, strlen(out + 4) + 1); }
bool credits_begins(const char *l, const char *name, size_t n)
{
    if (strncmp(l, name, n)) return false;
    return !l[n] || l[n] == ' ' || (l[n] == 's' && (!l[n + 1] || l[n + 1] == ' '));
}
bool credits_known(const char *name, char v[CREDIT])
{
    words_t w;
    known_by(v, name);
    words(v, strlen(v), &w);
    return *v && !nobody(&w, w.n);
}
void credits_each(const char *title, void (*on)(void *arg, const char *known, int sure), void *arg)
{
    enum { P = 8 };
    char v[CREDIT], part[P][CREDIT], t[CREDIT];
    size_t len;
    bool is;
    if (sides(title, part[0], t, &is)) {
        char side[2][CREDIT];
        memcpy(side[0], part[0], CREDIT); memcpy(side[1], t, CREDIT);
        for (int s = 0; s < (is ? 1 : 2); s++) {
            if (!somebody(side[s])) continue;
            known_by(v, side[s]); on(arg, v, 2 | CREDIT_WHOLE);
            const int m = joint_pieces(NULL, side[s], part, P);
            for (int i = 0; m > 1 && i < m; i++) { known_by(v, part[i]); on(arg, v, 2 | CREDIT_WHOLE); }
        }
    }
    if (!strpbrk(title, "([") && !strcasestr(title, "f")) return;
    const int k = joint_feat(NULL, title, part, P);
    for (int i = 0; i < k; i++) { known_by(v, part[i]); on(arg, v, 2); }
    for (const char *p = title; (p = bracket(p, &len)); p += len) {
        bool made;
        const int sure = says_mix(p, len, &made) ? 2 : 1;
        snprintf(t, sizeof t, "%.*s", (int)len, p);
        const char *by = strcasestr(t, " by ");
        known_by(v, t);
        on(arg, v, sure);
        if (by) { known_by(v, by + 4); on(arg, v, sure); }
        const int m = joint_pieces(NULL, t, part, P);
        for (int i = 0; m > 1 && i < m; i++) { known_by(v, part[i]); on(arg, v, sure); }
    }
}
typedef struct { const char *v; size_t n; int is; } named_t;
static void on_named(void *arg, const char *known, int sure) { named_t *a = arg; if ((sure & 3) > a->is && credits_begins(known, a->v, a->n) && !(sure & CREDIT_WHOLE && known[a->n])) a->is = sure & 3; }
int credits_name(const char *title, const char *name)
{
    char v[CREDIT];
    if (!credits_known(name, v)) return 0;
    named_t a = { v, strlen(v), 0 };
    credits_each(title, on_named, &a);
    return a.is;
}
void credits_shorten(char name[CREDIT], const char *other)
{
    words_t a, b;
    char x[64], y[64];
    size_t len;
    words(name, strlen(name), &a);
    for (const char *p = other; (p = bracket(p, &len)); p += len) {
        words(p, len, &b);
        int n = 0;
        while (n < a.n && n < b.n) { low(x, a.w[n]); low(y, b.w[n]); if (strcmp(x, y)) break; n++; }
        if (n < 2 || n >= a.n || nobody(&a, n)) continue;
        join(&a, n, name);
        a.n = n;
    }
}
