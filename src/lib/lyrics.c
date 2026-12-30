#include "lyrics.h"
#include "lib/library.h"
#include "audiofiles/media_read.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define MAX_BYTES LYRICS_MOST

/* "[mm:ss.xx]" or "<mm:ss.xx>" at p: its end, or NULL */
static const char *stamp(const char *p, char open, char close, uint32_t *ms)
{
    if (*p != open || !isdigit((unsigned char)p[1])) return NULL;
    char *e;
    unsigned long m = strtoul(p + 1, &e, 10), s, frac = 0;
    if (*e != ':' || !isdigit((unsigned char)e[1]) || m > 6000) return NULL;
    s = strtoul(e + 1, &e, 10);
    if (s > 59) return NULL;
    if (*e == '.' || *e == ':') {
        unsigned long unit = 100;
        for (e++; isdigit((unsigned char)*e); e++) { frac += (unsigned long)(*e - '0') * unit; unit /= 10; }
    }
    if (*e != close) return NULL;
    *ms = (uint32_t)(m * 60000 + s * 1000 + frac);
    return e + 1;
}

typedef struct { lyric_t l; uint32_t at, first; } row_t;    /* at: keeps lines with the same time in their order; first: of its words */
typedef struct { lyric_word_t *w; uint32_t n, cap; } marks_t;
static int cmp(const void *a, const void *b)
{
    const row_t *x = a, *y = b;
    if (x->l.ms != y->l.ms) return x->l.ms < y->l.ms ? -1 : 1;
    return x->at < y->at ? -1 : x->at > y->at;
}

/* trims, and takes out <mm:ss.xx>: they go to m. Out of memory: that word goes with the one before it. */
static char *clean(char *s, marks_t *m)
{
    char *d = s;
    const uint32_t first = m->n;
    for (char *p = s; *p;) {
        uint32_t ms;
        const char *e = stamp(p, '<', '>', &ms);
        if (!e) { *d++ = *p++; continue; }
        p = (char *)e;
        if (m->n == m->cap) {
            const uint32_t cap = m->cap ? m->cap * 2 : 256;
            lyric_word_t *w = realloc(m->w, cap * sizeof *w);
            if (!w) continue;
            m->w = w;
            m->cap = cap;
        }
        m->w[m->n++] = (lyric_word_t){ ms, (uint32_t)(d - s) };
    }
    while (d > s && isspace((unsigned char)d[-1])) d--;
    *d = 0;
    uint32_t in = 0;
    while (*s == ' ' || *s == '\t') { s++; in++; }
    const uint32_t len = (uint32_t)(d - s);
    for (uint32_t i = first; i < m->n; i++) m->w[i].at = m->w[i].at > in ? m->w[i].at - in : 0;
    while (m->n > first && m->w[m->n - 1].at >= len) m->n--;                 /* one at the end says when the line is over */
    return s;
}

bool lyrics_stamped(const char *p)
{
    uint32_t ms;
    if (!strncmp(p, "\xEF\xBB\xBF", 3)) p += 3;
    for (; *p; p += strcspn(p, "\r\n"), p += *p != 0) if (stamp(p, '[', ']', &ms)) return true;
    return false;
}

bool lyrics_parse(char *text, lyrics_t *out)
{
    memset(out, 0, sizeof *out);
    row_t *r = NULL;
    marks_t m = { 0 };
    uint32_t n = 0, cap = 0;
    long offset = 0;
    for (int timed = 1; timed >= 0 && !n; timed--) {     /* no stamps in it: once more, as plain text */
        char *p = text;
        if (!strncmp(p, "\xEF\xBB\xBF", 3)) p += 3;
        if (!timed) offset = 0;
        for (char *next; *p; p = next) {
            size_t len = strcspn(p, "\r\n");
            next = p + len;
            if (*next) next++;
            char *q = p;
            uint32_t ms, first = n;
            const char *e;
            if (timed && !strncasecmp(p, "[offset:", 8)) { offset = strtol(p + 8, NULL, 10); continue; }
            do {
                e = timed ? stamp(q, '[', ']', &ms) : NULL;
                if (timed && !e) break;
                if (n == cap) {
                    cap = cap ? cap * 2 : 64;
                    row_t *nr = realloc(r, cap * sizeof *r);
                    if (!nr) { free(r); free(m.w); free(text); return false; }
                    r = nr;
                }
                if (e) q = (char *)e; else ms = 0;
                r[n] = (row_t){ .l = { .ms = ms }, .at = n };
                n++;
            } while (e);
            if (n == first) continue;
            /* ends the line where the break was; nothing before it is needed any more */
            char was = p[len];
            p[len] = 0;
            char *t = q;
            if (!timed && *t == '[') { n = first; p[len] = was; continue; }     /* [ar:…] and the like */
            const uint32_t from = m.n;
            if (timed || was) t = clean(q, &m);
            if (!timed || n - first > 1) m.n = from;         /* a line sung more than once: they are of the first time only */
            for (uint32_t i = first; i < n; i++) { r[i].l.text = t; r[i].first = from; r[i].l.words = m.n - from; }
            if (!timed) continue;
        }
        if (timed && !n) continue;
        out->timed = timed;
    }
    if (!n) { free(r); free(m.w); free(text); return false; }
    for (uint32_t i = 0; i < m.n; i++) m.w[i].ms = (long)m.w[i].ms > offset ? (uint32_t)((long)m.w[i].ms - offset) : 0;
    for (uint32_t i = 0; i < n; i++) {                   /* a positive offset: the words come sooner */
        long t = (long)r[i].l.ms - offset;
        r[i].l.ms = t < 0 ? 0 : (uint32_t)t;
    }
    qsort(r, n, sizeof *r, cmp);
    out->line = malloc(n * sizeof *out->line);
    if (!out->line) { free(r); free(m.w); free(text); return false; }
    for (uint32_t i = 0; i < n; i++) {
        out->line[i] = r[i].l;
        if (r[i].l.words) out->line[i].word = m.w + r[i].first;
    }
    out->word = m.w;
    out->n = n;
    out->mem = text;
    free(r);
    return true;
}

static bool lrc_path(char *p, size_t cap, const char *song)
{
    const char *dot = strrchr(song, '.'), *slash = strrchr(song, '/');
    return dot && !(slash && dot < slash) && snprintf(p, cap, "%.*s.lrc", (int)(dot - song), song) < (int)cap;
}

bool lyrics_beside(const char *song)
{
    char p[LIB_BESIDE];
    struct stat st;
    return lrc_path(p, sizeof p, song) && stat(p, &st) == 0;
}

static char *lrc_beside(const char *song)
{
    char p[LIB_BESIDE];
    if (!lrc_path(p, sizeof p, song)) return NULL;
    FILE *f = fopen(p, "rb");
    if (!f) return NULL;
    char *t = malloc(MAX_BYTES + 1);
    size_t n = t ? fread(t, 1, MAX_BYTES, f) : 0;
    fclose(f);
    if (!n) { free(t); return NULL; }
    t[n] = 0;
    char *fit = realloc(t, n + 1);
    return fit ? fit : t;
}

static char *(*s_elsewhere)(const char *song);
void lyrics_elsewhere(char *(*find)(const char *song)) { s_elsewhere = find; }

bool lyrics_load(const char *song, lyrics_t *out)
{
    memset(out, 0, sizeof *out);
    char *t = lrc_beside(song);                          /* the user's own wins */
    if (t && lyrics_parse(t, out)) return true;
    t = media_lyrics(song);
    const bool have = t && lyrics_parse(t, out);
    if (have && out->timed) return true;
    lyrics_t other = { 0 };
    t = s_elsewhere ? s_elsewhere(song) : NULL;
    if (!t || !lyrics_parse(t, &other)) return have;
    if (have && !other.timed) { lyrics_free(&other); return true; }
    if (have) lyrics_free(out);
    *out = other;
    return true;
}

char *lyrics_text(const char *song)
{
    char *t = lrc_beside(song);
    if (!t) t = media_lyrics(song);
    if (t && lyrics_stamped(t)) return t;
    char *other = s_elsewhere ? s_elsewhere(song) : NULL;
    if (!other || (t && !lyrics_stamped(other))) { free(other); return t; }
    free(t);
    return other;
}

void lyrics_free(lyrics_t *l)
{
    free(l->line);
    free(l->mem);
    free(l->word);
    memset(l, 0, sizeof *l);
}

int32_t lyrics_at(const lyrics_t *l, uint32_t ms)
{
    if (!l->timed) return -1;
    uint32_t lo = 0, hi = l->n;                          /* lines before lo have started, from hi on not */
    while (lo < hi) { uint32_t m = (lo + hi) / 2; if (l->line[m].ms <= ms) lo = m + 1; else hi = m; }
    return (int32_t)lo - 1;
}

uint32_t lyrics_sung(const lyric_t *l, uint32_t ms)
{
    for (uint32_t i = 0; i < l->words; i++) if (l->word[i].ms > ms) return l->word[i].at;
    return (uint32_t)strlen(l->text);
}
