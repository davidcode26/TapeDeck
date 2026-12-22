#include "lib/lyrics_find.h"
#include "lib/lyrics.h"
#include "radio/air.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define HOST    "https://lrclib.net"
#define OFF_MS  3000                        /* the same recording, from another disc or file */
#define CODED   220                         /* of a name, in an address: air.h has room for 600 */

/* ---- names ---- */
static bool has(const char *s, const char *w)
{
    for (const size_t n = strlen(w); *s; s++) if (!strncasecmp(s, w, n)) return true;
    return false;
}

/* without "(feat. …)", "[Remastered]" and " - 2011 Remaster"; the whole of it if nothing else would be left */
static void core(char *out, size_t cap, const char *in)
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

static bool same(const char *a, const char *b, bool whole)
{
    char ca[128], cb[128], x[260], y[260];
    if (whole) { plain(x, sizeof x, a); plain(y, sizeof y, b); }
    else { core(ca, sizeof ca, a); core(cb, sizeof cb, b); plain(x, sizeof x, ca); plain(y, sizeof y, cb); }
    return x[0] ? !strcmp(x, y) : !strcasecmp(a, b);                            /* "???" is a title too */
}

/* one may name more people than the other */
static bool same_artist(const char *a, const char *b)
{
    char x[260], y[260];
    plain(x, sizeof x, a);
    plain(y, sizeof y, b);
    if (!strcmp(x, y)) return x[0] || !strcasecmp(a, b);
    return strlen(x) > 2 && strlen(y) > 2 && (strstr(x, y) || strstr(y, x));
}

/* ---- asking ---- */
/* what: "&title=". cut: a long name may be shortened, by whole characters */
static bool add(char *out, size_t cap, size_t *n, const char *what, const char *name, bool cut)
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
        if (!s->artist[0] || !add(out, cap, &n, HOST "/api/get?track_name=", s->title, false) || !add(out, cap, &n, "&artist_name=", s->artist, false)) return 0;
        const uint32_t sec = (s->ms + 500) / 1000;
        char d[12];
        snprintf(d, sizeof d, "%u", (unsigned)sec);
        if (sec >= 1 && sec <= 3600 && !add(out, cap, &n, "&duration=", d, false)) return 0;
        return (int)n;
    }
    char t[128], a[128];
    core(t, sizeof t, s->title);
    core(a, sizeof a, s->artist);
    if (strchr(a, ';') && a[0] != ';') *strchr(a, ';') = 0;                      /* "One; Two" */
    if (!add(out, cap, &n, HOST "/api/search?track_name=", t, true)) return 0;
    if (a[0] && !add(out, cap, &n, "&artist_name=", a, true)) return 0;
    return (int)n;
}

/* ---- the answer ---- */
static void on_pair(void *ctx, const char *key, const char *v)
{
    lf_t *f = ctx;
    lf_song_t *s = &f->now;
    if (key) {
        if (!strcmp(key, "trackName")) air_utf8(s->title, sizeof s->title, v);
        else if (!strcmp(key, "artistName")) air_utf8(s->artist, sizeof s->artist, v);
        else if (!strcmp(key, "duration")) { const double d = strtod(v, NULL); s->ms = d > 0 && d < 86400 ? (uint32_t)(d * 1000) : 0; }
        else if (!strcmp(key, "syncedLyrics")) {
            const size_t n = strlen(v);
            f->timed = n + 8 < sizeof f->val && lyrics_stamped(v);                      /* as long as that: it has been cut */
            if (f->timed) memcpy(f->text, v, n + 1);
        }
        return;
    }
    const lf_song_t *w = &f->want;
    const bool whole = same(w->title, s->title, true);
    uint32_t off = w->ms && s->ms ? (w->ms > s->ms ? w->ms - s->ms : s->ms - w->ms) : OFF_MS;
    bool take = f->timed && off <= OFF_MS;
    /* the first question was for this very song, and the server knows more about spelling than we do */
    if (f->ask) take = take && (whole || same(w->title, s->title, false)) && (w->artist[0] ? same_artist(w->artist, s->artist) : w->ms && s->ms);
    if (!whole) off += OFF_MS / 2;
    if (take && off < f->best) { f->best = off; strcpy(f->found, f->text); }
    memset(s, 0, sizeof *s);
    f->timed = false;
}

void lf_begin(lf_t *f, const lf_song_t *s, int ask)
{
    f->want = *s;
    memset(&f->now, 0, sizeof f->now);
    f->ask = ask;
    f->timed = false;
    f->best = UINT32_MAX;
    st_json_begin(&f->j, on_pair, f);
    f->j.to = f->val;
    f->j.to_cap = sizeof f->val;
    f->j.level = ask ? 2 : 1;
}

bool lf_feed(lf_t *f, const char *p, size_t n) { return st_json_feed(&f->j, p, n); }
const char *lf_found(const lf_t *f) { return f->best == UINT32_MAX || f->j.bad ? NULL : f->found; }

bool lf_path(char *out, size_t cap, const char *song, const char *ext)
{
    const char *dot = strrchr(song, '.'), *slash = strrchr(song, '/');
    if (!dot || (slash && dot < slash)) return false;
    const int n = snprintf(out, cap, "%.*s%s", (int)(dot - song), song, ext);
    return n > 0 && (size_t)n < cap;
}
