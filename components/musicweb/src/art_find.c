#include "musicweb/art_find.h"
#include "webtext/webtext.h"
#include "musicweb/lyrics_find.h"
#include "musicweb/air.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>

/* what would mean something to the search goes: quotes, brackets, and AND as a word */
static void words(char *out, size_t cap, const char *in, bool loose)
{
    size_t n = 0;
    for (; *in && n + 1 < cap; in++) {
        const char c = *in;
        if (c == '"' || c == '\\' || (loose && (uint8_t)c < 128 && !isalnum((uint8_t)c))) { if (n && out[n - 1] != ' ') out[n++] = ' '; }
        else out[n++] = loose ? (char)((uint8_t)c < 128 ? tolower((uint8_t)c) : c) : c;
    }
    while (n && out[n - 1] == ' ') n--;
    out[n] = 0;
}

int af_url(char *out, size_t cap, const af_want_t *w, int ask)
{
    char album[128], t[128], a[128];
    size_t n = 0;
    lf_core(album, sizeof album, w->album);
    words(t, sizeof t, album, ask);
    words(a, sizeof a, w->artist, ask);
    if (!t[0]) return 0;
    if (!lf_add(out, cap, &n, ask ? "https://musicbrainz.org/ws/2/release-group/?fmt=json&limit=12&query=releasegroup:(" : "https://musicbrainz.org/ws/2/release-group/?fmt=json&limit=12&query=releasegroup:%22", t, true)) return 0;
    if (a[0] && !lf_add(out, cap, &n, ask ? ")%20AND%20artist:(" : "%22%20AND%20artist:%22", a, true)) return 0;
    return lf_add(out, cap, &n, ask ? ")" : "%22", "", true) ? (int)n : 0;
}

int af_cover_url(char *out, size_t cap, const af_hit_t *h)
{
    const int n = snprintf(out, cap, "https://coverartarchive.org/release-group/%s/front-500", h->id);
    return n > 0 && (size_t)n < cap ? n : 0;
}

static bool is_id(const char *s)            /* it becomes part of an address */
{
    for (int i = 0; i < 36; i++) if (i == 8 || i == 13 || i == 18 || i == 23 ? s[i] != '-' : !isxdigit((uint8_t)s[i])) return false;
    return !s[36];
}

static void on_artist(void *ctx, const char *key, const char *v)
{
    af_t *f = ctx;
    if (key && !strcmp(key, "name") && !f->artist[0]) web_utf8(f->artist, sizeof f->artist, v);      /* the first: what follows are tags */
}

static void on_album(void *ctx, const char *key, const char *v)
{
    af_t *f = ctx;
    af_hit_t *h = &f->now;
    if (key) {
        if (!strcmp(key, "id")) snprintf(h->id, sizeof h->id, "%s", strlen(v) == 36 ? v : "");
        else if (!strcmp(key, "title")) web_utf8(h->title, sizeof h->title, v);
        else if (!strcmp(key, "primary-type")) web_utf8(h->kind, sizeof h->kind, v);
        else if (!strcmp(key, "first-release-date") && isdigit((uint8_t)v[0]) && strlen(v) >= 4) snprintf(h->year, sizeof h->year, "%.4s", v);
        return;
    }
    char core[128];
    lf_core(core, sizeof core, f->want.album);
    h->level = lf_same(h->title, f->want.album, true) ? AF_SAME : lf_same(h->title, core, true) ? AF_SAME_CORE : lf_same(h->title, f->want.album, false) ? AF_NEARLY : AF_LIKE;
    if (f->n < AF_HITS && is_id(h->id) && h->title[0] && (!f->want.artist[0] || lf_same_artist(f->want.artist, f->artist))) f->hit[f->n++] = *h;
    memset(h, 0, sizeof *h);
    f->artist[0] = 0;
}

void af_begin(af_t *f, const af_want_t *w)
{
    memset(f, 0, sizeof *f);
    f->want = *w;
    web_json_begin(&f->j, on_album, f);
    web_json_begin(&f->who, on_artist, f);
    f->j.level = 3;
    f->who.level = 5;
}

bool af_feed(af_t *f, const char *p, size_t n)
{
    for (; n; n--, p++) if (!web_json_feed(&f->who, p, 1) || !web_json_feed(&f->j, p, 1)) return false;    /* side by side: an artist belongs to the album it is in */
    return true;
}

int af_done(af_t *f)
{
    if (f->j.bad || f->who.bad) return -1;
    for (int i = 1; i < f->n; i++)          /* few, and in the server's order otherwise */
        for (int k = i; k && f->hit[k].level < f->hit[k - 1].level; k--) { const af_hit_t t = f->hit[k]; f->hit[k] = f->hit[k - 1]; f->hit[k - 1] = t; }
    return f->n;
}
