#include "musicweb/lyrics_find.h"
#include "webtext/webtext.h"
#include "musicweb/air.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* Has a line of it a time, "[mm:ss.xx]"? Only those are lyrics that can be shown as the song goes */
static bool stamped(const char *p)
{
    if (!strncmp(p, "\xEF\xBB\xBF", 3)) p += 3;
    for (; *p; p += strcspn(p, "\r\n"), p += *p != 0) {
        if (*p != '[' || !isdigit((unsigned char)p[1])) continue;
        char *e;
        const unsigned long m = strtoul(p + 1, &e, 10);
        if (*e != ':' || !isdigit((unsigned char)e[1]) || m > 6000) continue;
        if (strtoul(e + 1, &e, 10) > 59) continue;
        if (*e == '.' || *e == ':') for (e++; isdigit((unsigned char)*e); e++) { }
        if (*e == ']') return true;
    }
    return false;
}

#define HOST    "https://lrclib.net"
#define OFF_MS  3000                        /* the same recording, from another disc or file */
#define LINE_MS 1000                        /* timed by the line only: as bad as this much off */
#define REST_MS 5000                        /* a pause this long gets a line of its own, for the count-in */
#define CODED   220                         /* of a name, in an address: air.h has room for 600 */

/* ---- names ---- */
static bool has(const char *s, const char *w)
{
    for (const size_t n = strlen(w); *s; s++) if (!strncasecmp(s, w, n)) return true;
    return false;
}

/* without "(feat. …)", "[Remastered]" and " - 2011 Remaster"; the whole of it if nothing else would be left */
void lf_core(char *out, size_t cap, const char *in)
{
    size_t n = 0;
    int in_br = 0;
    for (const char *p = in; *p && n + 1 < cap; p++) {
        if (*p == '(' || *p == '[') in_br++;
        else if ((*p == ')' || *p == ']') && in_br) in_br--;
        else if (!in_br) {
            if (!strncmp(p, " - ", 3) && (has(p, "remaster") || has(p, "version") || has(p, " edit") || has(p, " mix"))) break;
            if (*p == ' ' && (!strncasecmp(p, " feat. ", 7) || !strncasecmp(p, " ft. ", 5) || !strncasecmp(p, " featuring ", 11))) break;
            out[n++] = *p;
        }
    }
    while (n && out[n - 1] == ' ') n--;
    out[n] = 0;
    const char *s = out;
    while (*s == ' ') s++;
    if (*s) memmove(out, s, strlen(s) + 1); else snprintf(out, cap, "%s", in);
}

/* letters and digits only, small, Western accents off: "Beyoncé & Co." -> "beyonceandco" */
static void plain(char *out, size_t cap, const char *in)
{
    static const char to[] = "aaaaaaaceeeeiiiidnooooo*ouuuuypsaaaaaaaceeeeiiiidnooooo*ouuuuypy";     /* U+00C0 to U+00FF */
    size_t n = 0;
    for (const uint8_t *p = (const uint8_t *)in; *p && n + 4 < cap; p++) {
        if (*p == '&') { memcpy(out + n, "and", 3); n += 3; }
        else if (*p < 0x80) { if (isalnum(*p)) out[n++] = (char)tolower(*p); }
        else if (*p == 0xC3 && p[1] >= 0x80 && p[1] < 0xC0) { if (to[p[1] - 0x80] != '*') out[n++] = to[p[1] - 0x80]; p++; }
        else if (*p == 0xE2 && p[1] == 0x80 && p[2]) p += 2;                     /* quotes and dashes */
        else out[n++] = (char)*p;
    }
    out[n] = 0;
}

bool lf_same(const char *a, const char *b, bool whole)
{
    char ca[128], cb[128], x[260], y[260];
    if (whole) { plain(x, sizeof x, a); plain(y, sizeof y, b); }
    else { lf_core(ca, sizeof ca, a); lf_core(cb, sizeof cb, b); plain(x, sizeof x, ca); plain(y, sizeof y, cb); }
    return x[0] ? !strcmp(x, y) : !strcasecmp(a, b);                            /* "???" is a title too */
}

/* one may name more people than the other */
bool lf_same_artist(const char *a, const char *b)
{
    char x[260], y[260];
    plain(x, sizeof x, a);
    plain(y, sizeof y, b);
    if (!strcmp(x, y)) return x[0] || !strcasecmp(a, b);
    return strlen(x) > 2 && strlen(y) > 2 && (strstr(x, y) || strstr(y, x));
}

/* ---- asking ---- */
/* what: "&title=". cut: a long name may be shortened, by whole characters */
bool lf_add(char *out, size_t cap, size_t *n, const char *what, const char *name, bool cut)
{
    const size_t w = strlen(what);
    if (*n + w >= cap) return false;
    memcpy(out + *n, what, w + 1);
    *n += w;
    size_t used = 0;
    for (const uint8_t *p = (const uint8_t *)name; *p;) {
        size_t len = 1;
        while ((p[len] & 0xC0) == 0x80) len++;
        if (used + 3 * len > CODED) return cut;
        for (; len; len--, p++) {
            const bool as_is = *p < 128 && (isalnum(*p) || strchr("-_.~", *p));
            const int k = snprintf(out + *n, cap - *n, as_is ? "%c" : "%%%02X", *p);
            if (*n + (size_t)k >= cap) return false;
            *n += (size_t)k;
            used += (size_t)k;
        }
    }
    return true;
}

int lf_url(char *out, size_t cap, const lf_song_t *s, int ask)
{
    size_t n = 0;
    if (!s->title[0]) return 0;
    if (ask == 0) {
        if (!s->artist[0] || !lf_add(out, cap, &n, HOST "/api/get?track_name=", s->title, false) || !lf_add(out, cap, &n, "&artist_name=", s->artist, false)) return 0;
        const uint32_t sec = (s->ms + 500) / 1000;
        char d[12];
        snprintf(d, sizeof d, "%u", (unsigned)sec);
        if (sec >= 1 && sec <= 3600 && !lf_add(out, cap, &n, "&duration=", d, false)) return 0;
        return (int)n;
    }
    char t[128], a[128];
    lf_core(t, sizeof t, s->title);
    lf_core(a, sizeof a, s->artist);
    if (strchr(a, ';') && a[0] != ';') *strchr(a, ';') = 0;                      /* "One; Two" */
    if (!lf_add(out, cap, &n, HOST "/api/search?track_name=", t, true)) return 0;
    if (a[0] && !lf_add(out, cap, &n, "&artist_name=", a, true)) return 0;
    return (int)n;
}

/* ---- word by word ---- */
/* LRCLIB's "Lyricsfile", as much of YAML as programs write: lines: [{ text, start_ms, end_ms, words: [{ text, start_ms }] }] */
typedef struct { char *p; size_t n, cap; bool cut; } buf_t;

static void put(buf_t *b, const char *s, size_t n)
{
    if (b->cut || b->n + n >= b->cap) { b->cut = true; return; }
    memcpy(b->p + b->n, s, n);
    b->p[b->n += n] = 0;
}
static void put_c(buf_t *b, char c) { if ((uint8_t)c < 0x20) c = ' '; put(b, &c, 1); }
static void trim(buf_t *b) { while (b->n && b->p[b->n - 1] == ' ') b->p[--b->n] = 0; }
static void put_time(buf_t *b, char open, uint32_t ms, char close)
{
    char t[24];
    const int n = snprintf(t, sizeof t, "%c%02u:%02u.%02u%c", open, (unsigned)(ms / 60000), (unsigned)(ms / 1000 % 60), (unsigned)(ms / 10 % 100), close);
    put(b, t, (size_t)n);
}
static void put_utf8(buf_t *b, uint32_t c)
{
    if (c < 0x80) { put_c(b, (char)c); return; }
    if ((c >= 0xD800 && c < 0xE000) || c > 0x10FFFF) c = 0xFFFD;
    char u[4];
    const int more = c < 0x800 ? 1 : c < 0x10000 ? 2 : 3;
    u[0] = (char)(0xFF00 >> (more + 1) | c >> (6 * more));
    for (int i = 1; i <= more; i++) u[i] = (char)(0x80 | (c >> (6 * (more - i)) & 0x3F));
    put(b, u, (size_t)more + 1);
}

static const char *eol(const char *p) { return p + strcspn(p, "\n"); }
static const char *fold(const char *p, buf_t *b, bool space) { if (space) { trim(b); put_c(b, ' '); } return p + strspn(p, " \n"); }

/* the value at p, of a key in column col; to where its last line ends */
static const char *scalar(const char *p, int col, buf_t *b)
{
    b->n = 0;
    b->cut = false;
    b->p[0] = 0;
    const char q = *p;
    if (q == '\'' || q == '"') {
        for (p++; *p;) {
            if (*p == q) {
                if (q == '"' || p[1] != q) break;
                put_c(b, q);
                p += 2;
            } else if (*p == '\n') p = fold(p, b, true);
            else if (*p != '\\' || q != '"') put(b, p++, 1);
            else if (p[1] == '\n') p = fold(p + 1, b, false);
            else if (!p[1]) p++;
            else {
                const int len = p[1] == 'x' ? 2 : p[1] == 'u' ? 4 : p[1] == 'U' ? 8 : 0;
                char hex[9] = "";
                strncpy(hex, p + 2, (size_t)len);
                if (len) put_utf8(b, (uint32_t)strtoul(hex, NULL, 16));
                else if (strchr("ntrabefv0NLP_", p[1])) put_c(b, ' ');
                else put(b, p + 1, 1);
                p += 2 + strlen(hex);
            }
        }
        return eol(p);
    }
    const bool block = q == '|' || q == '>';
    for (const char *e = eol(p);; e = eol(p)) {
        if (!(block && *p == q && !b->n)) {
            for (; p < e; p++) { if (!block && *p == '#' && p[-1] == ' ') break; put_c(b, *p); }
            trim(b);
        }
        if (!*e) return e;
        const size_t in = strspn(e + 1, " ");                    /* deeper than its key: it goes on */
        if ((int)in <= col || !e[1 + in] || e[1 + in] == '\n') return e;
        p = e + 1 + in;
        if (b->n) put_c(b, ' ');
    }
}

typedef struct {
    buf_t    text, words, one;              /* the line; its words with their times; the word being read */
    uint32_t ms, end, one_ms, last;
    bool     has_ms, has_end, one_has_ms, in_word, bad;
    uint32_t n;                             /* words */
} yl_t;

static void end_word(yl_t *l)
{
    if (!l->in_word) return;
    l->in_word = false;
    if (!l->one_has_ms || l->one.cut || (l->n && l->one_ms < l->last)) { l->bad = true; return; }
    if (!l->one.n) return;
    put_time(&l->words, '<', l->last = l->one_ms, '>');
    put(&l->words, l->one.p, l->one.n);
    l->n++;
}

/* how far a line without its times is the same: only then the words are those of the line */
static bool same_words(const char *timed, const char *text)
{
    for (;; timed++, text++) {
        while (*timed == '<' && isdigit((uint8_t)timed[1])) timed += strcspn(timed, ">") + 1;
        while (*timed == ' ') { timed++; if (*timed == '<' && isdigit((uint8_t)timed[1])) timed += strcspn(timed, ">") + 1; }
        while (*text == ' ') text++;
        if (*timed != *text) return false;
        if (!*text) return true;
    }
}

bool lf_words(char *out, size_t cap, const char *p)
{
    char text[1024], words[4096], one[256];
    yl_t l = { .text = { text, 0, sizeof text, false }, .words = { words, 0, sizeof words, false }, .one = { one, 0, sizeof one, false } };
    buf_t o = { out, 0, cap, false };
    int dash = -1, col = 0, in_line = 0;    /* columns: the lines' dashes, the key being read, the lines' keys */
    bool lines = false, open = false, any = false, rest = false;
    uint32_t rest_ms = 0;
    out[0] = text[0] = words[0] = one[0] = 0;
    for (;; p += *p == '\n') {
        const size_t in = strspn(p, " ");
        const char *k = p + in;
        const bool over = !*k || (lines && !in && *k != '-' && *k != '\n' && *k != '#');
        const bool item = !over && lines && k[0] == '-' && k[1] == ' ';
        if (item && dash < 0) { dash = (int)in; }
        const bool next = item && (int)in == dash;
        if (open && (over || next)) {                           /* the line is complete */
            end_word(&l);
            if (!l.has_ms || l.ms >= 6000 * 60000u || l.text.cut) return false;
            if (rest && l.ms > rest_ms && l.ms - rest_ms >= REST_MS) { put_time(&o, '[', rest_ms, ']'); put_c(&o, ' '); o.p[o.n - 1] = '\n'; }
            const bool by_word = l.n && !l.bad && !l.words.cut && same_words(l.words.p, l.text.p);
            any |= by_word;
            put_time(&o, '[', l.ms, ']');
            put(&o, " ", 1);
            if (by_word) put(&o, l.words.p, l.words.n); else put(&o, l.text.p, l.text.n);
            if (by_word && l.has_end && l.end >= l.last) put_time(&o, '<', l.end, '>');
            put(&o, "\n", 1);
            rest = l.has_end;
            rest_ms = l.end;
            open = false;
        }
        if (over) break;
        if (item) {
            const size_t more = 1 + strspn(k + 1, " ");
            k += more;
            col = (int)(in + more);
            if (next) {
                in_line = col;
                open = true;
                l.has_ms = l.has_end = l.in_word = l.bad = false;
                l.n = l.last = 0;
                l.text.n = l.words.n = 0;
                l.text.cut = l.words.cut = false;
                text[0] = words[0] = 0;
            } else {
                end_word(&l);
                l.in_word = true;
                l.one_has_ms = false;
                l.one.n = 0;
                one[0] = 0;
            }
        } else {
            col = (int)in;
            if (lines && col <= in_line) end_word(&l);
        }
        const size_t key = strcspn(k, ":\n");
        if (k[key] == ':') {
            const char *v = k + key + 1;
            v += strspn(v, " ");
#define KEY(s) (key == sizeof s - 1 && !strncmp(k, s, key))
            if (!lines) {
                if (!in && KEY("lines")) lines = true;
                else if (in && KEY("offset_ms") && strtol(v, NULL, 10)) return false;        /* nobody says which way it goes */
            } else if (open && KEY("text")) { p = scalar(v, col, l.in_word ? &l.one : &l.text); continue; }
            else if (open && isdigit((uint8_t)*v) && (KEY("start_ms") || KEY("end_ms"))) {
                const uint32_t ms = (uint32_t)strtoul(v, NULL, 10);
                if (l.in_word) { if (KEY("start_ms")) { l.one_ms = ms; l.one_has_ms = true; } }
                else if (KEY("start_ms")) { l.ms = ms; l.has_ms = true; }
                else { l.end = ms; l.has_end = true; }
            }
#undef KEY
        }
        p = eol(p);
    }
    if (rest && any) { put_time(&o, '[', rest_ms, ']'); put(&o, "\n", 1); }           /* the last line goes off as well */
    return any && !o.cut;
}

/* ---- the answer ---- */
static void on_pair(void *ctx, const char *key, const char *v)
{
    lf_t *f = ctx;
    lf_song_t *s = &f->now;
    if (key) {
        if (!strcmp(key, "trackName")) web_utf8(s->title, sizeof s->title, v);
        else if (!strcmp(key, "artistName")) web_utf8(s->artist, sizeof s->artist, v);
        else if (!strcmp(key, "duration")) { const double d = strtod(v, NULL); s->ms = d > 0 && d < 86400 ? (uint32_t)(d * 1000) : 0; }
        else if (!strcmp(key, "syncedLyrics")) {
            const size_t n = strlen(v);
            f->timed = n + 8 < sizeof f->val && stamped(v);                      /* as long as that: it has been cut */
            if (f->timed) memcpy(f->text, v, n + 1);
        }
        else if (!strcmp(key, "lyricsfile")) f->by_word = strlen(v) + 8 < sizeof f->val && lf_words(f->words, sizeof f->words, v);
        return;
    }
    const lf_song_t *w = &f->want;
    const bool whole = lf_same(w->title, s->title, true);
    uint32_t off = w->ms && s->ms ? (w->ms > s->ms ? w->ms - s->ms : s->ms - w->ms) : OFF_MS;
    bool take = (f->timed || f->by_word) && off <= OFF_MS;
    /* the first question was for this very song, and the server knows more about spelling than we do */
    const bool named = !f->ask || ((whole || lf_same(w->title, s->title, false)) && (w->artist[0] ? lf_same_artist(w->artist, s->artist) : w->ms && s->ms));
    take = take && named;
    f->songs++;
    f->named += named;
    if (named && (f->timed || f->by_word) && off < f->near) f->near = off;
    if (!whole) off += OFF_MS / 2;
    if (!f->by_word) off += LINE_MS;
    if (take && off < f->best) { f->best = off; f->found_by_word = f->by_word; strcpy(f->found, f->by_word ? f->words : f->text); }
    memset(s, 0, sizeof *s);
    f->timed = f->by_word = false;
}

void lf_begin(lf_t *f, const lf_song_t *s, int ask)
{
    f->want = *s;
    memset(&f->now, 0, sizeof f->now);
    f->ask = ask;
    f->timed = f->by_word = f->found_by_word = false;
    f->best = f->near = UINT32_MAX;
    f->songs = f->named = 0;
    web_json_begin(&f->j, on_pair, f);
    f->j.to = f->val;
    f->j.to_cap = sizeof f->val;
    f->j.level = ask ? 2 : 1;
}

bool lf_feed(lf_t *f, const char *p, size_t n) { return web_json_feed(&f->j, p, n); }
const char *lf_found(const lf_t *f) { return f->best == UINT32_MAX || f->j.bad ? NULL : f->found; }
bool        lf_by_word(const lf_t *f) { return lf_found(f) && f->found_by_word; }

bool lf_path(char *out, size_t cap, const char *song, const char *ext)
{
    const char *dot = strrchr(song, '.'), *slash = strrchr(song, '/');
    if (!dot || (slash && dot < slash)) return false;
    const int n = snprintf(out, cap, "%.*s%s", (int)(dot - song), song, ext);
    return n > 0 && (size_t)n < cap;
}
