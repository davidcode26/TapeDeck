#include "musicweb/stations.h"
#include "musicweb/air.h"
#include "webtext/webtext.h"
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

/* "WNYC 93.9 FM", "102,7 KIIS": the first number that can be one */
uint16_t station_fm(const char *s)
{
    for (const char *p = s; *p; p++) {
        if (!isdigit((unsigned char)*p) || (p > s && (isdigit((unsigned char)p[-1]) || p[-1] == '.'))) continue;
        char *e;
        const unsigned long v = strtoul(p, &e, 10);
        if ((*e == '.' || *e == ',') && isdigit((unsigned char)e[1]) && !isdigit((unsigned char)e[2]) && v >= 87 && v <= 108) {
            const unsigned f = (unsigned)v * 10 + (unsigned)(e[1] - '0');
            if (f >= 875 && f <= 1080) return (uint16_t)f;
        }
        p = e - 1;
    }
    return 0;
}

bool station_same(const station_t *a, const station_t *b) { return a->id[0] && b->id[0] ? !strcmp(a->id, b->id) : !strcmp(a->url, b->url); }

/* ---- the card ---- */
static bool whole_line(FILE *f, char *b, size_t cap)
{
    if (!fgets(b, (int)cap, f)) return false;
    size_t n = strlen(b);
    if (n && b[n - 1] != '\n') for (int c; (c = fgetc(f)) != EOF && c != '\n';) { }
    while (n && isspace((unsigned char)b[n - 1])) b[--n] = 0;
    return true;
}

static void note(station_t *s, char *l)     /* id=…;kbps=128;… */
{
    for (char *v = l, *next; v && *v; v = next) {
        next = strchr(v, ';');
        if (next) *next++ = 0;
        char *e = strchr(v, '=');
        if (!e) continue;
        *e++ = 0;
        if (!strcmp(v, "id")) snprintf(s->id, sizeof s->id, "%.*s", (int)sizeof s->id - 1, e);
        else if (!strcmp(v, "codec")) snprintf(s->codec, sizeof s->codec, "%.*s", (int)sizeof s->codec - 1, e);
        else if (!strcmp(v, "kbps")) s->kbps = (uint16_t)atoi(e);
        else if (!strcmp(v, "place")) web_utf8(s->place, sizeof s->place, e);
        else if (!strcmp(v, "tags")) web_utf8(s->tags, sizeof s->tags, e);
    }
}

int stations_load(const char *path, station_t *s, int max)
{
    char tmp[160], l[512];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(path, "r");
    if (!f && rename(tmp, path) == 0) f = fopen(path, "r");          /* the power went between the two */
    if (!f) return 0;
    int n = 0;
    station_t now = { 0 };
    while (n < max && whole_line(f, l, sizeof l)) {
        char *p = l + (strncmp(l, "\xEF\xBB\xBF", 3) ? 0 : 3);
        if (!strncmp(p, "#EXTINF:", 8)) {
            bool q = false;
            for (p += 8; *p && (q || *p != ','); p++) if (*p == '"') q = !q;
            if (*p) web_utf8(now.name, sizeof now.name, p + 1);
        } else if (!strncmp(p, "#TAPEDECK:", 10)) note(&now, p + 10);
        else if (*p && *p != '#') {
            bool tls;
            char host[128];
            uint16_t port;
            const char *path_at;
            if (strlen(p) < sizeof now.url && web_url_split(p, &tls, host, sizeof host, &port, &path_at)) {
                memcpy(now.url, p, strlen(p) + 1);
                if (!now.name[0]) snprintf(now.name, sizeof now.name, "%.79s", host);
                now.fm = station_fm(now.name);
                s[n++] = now;
            }
            memset(&now, 0, sizeof now);
        }
    }
    fclose(f);
    return n;
}

static void plain(char *out, size_t cap, const char *s) { snprintf(out, cap, "%.*s", (int)cap - 1, s); for (; *out; out++) if (strchr(";\r\n", *out)) *out = ' '; }

bool stations_save(const char *path, const station_t *s, int n)
{
    char tmp[160], place[40], tags[64], name[80], id[40], codec[8];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f) return false;
    bool ok = fputs("#EXTM3U\n", f) >= 0;
    for (int i = 0; i < n && ok; i++) {
        plain(place, sizeof place, s[i].place);
        plain(tags, sizeof tags, s[i].tags);
        plain(id, sizeof id, s[i].id);
        plain(codec, sizeof codec, s[i].codec);
        snprintf(name, sizeof name, "%s", s[i].name);
        name[strcspn(name, "\r\n")] = 0;
        ok = fprintf(f, "#EXTINF:-1,%s\n#TAPEDECK:id=%s;codec=%s;kbps=%u;place=%s;tags=%s\n%s\n", name, id, codec, s[i].kbps, place, tags, s[i].url) > 0;
    }
    ok = fflush(f) == 0 && fsync(fileno(f)) == 0 && ok;
    ok = fclose(f) == 0 && ok;
    if (!ok) { remove(tmp); return false; }
    remove(path);                           /* FAT doesn't rename over a file */
    return rename(tmp, path) == 0;
}

/* ---- asking the directory ---- */
static void add(char *out, size_t cap, size_t *n, const char *fmt, ...)
{
    if (*n >= cap) return;
    va_list v;
    va_start(v, fmt);
    const int k = vsnprintf(out + *n, cap - *n, fmt, v);
    va_end(v);
    *n = k < 0 ? cap : *n + (size_t)k;
}

static int done(size_t n, size_t cap) { return n < cap ? (int)n : 0; }

int st_url_search(char *out, size_t cap, const st_query_t *q, bool by_tag)
{
    size_t n = 0;
    add(out, cap, &n, ST_HOST "/json/stations/search?hidebroken=true&order=clickcount&reverse=true&limit=%d", ST_FOUND);
    if (q->code[0]) { add(out, cap, &n, "&countrycode="); web_url_add(out, cap, &n, q->code); }
    if (q->state[0]) { add(out, cap, &n, "&stateExact=true&state="); web_url_add(out, cap, &n, q->state); }
    if (q->text[0]) { add(out, cap, &n, by_tag ? "&tag=" : "&name="); web_url_add(out, cap, &n, q->text); }
    return done(n, cap);
}

int st_url_countries(char *out, size_t cap) { size_t n = 0; add(out, cap, &n, ST_HOST "/json/countries?hidebroken=true"); return done(n, cap); }

int st_url_states(char *out, size_t cap, const char *country)
{
    size_t n = 0;
    add(out, cap, &n, ST_HOST "/json/states/");
    web_url_add(out, cap, &n, country);
    add(out, cap, &n, "/?hidebroken=true");
    return done(n, cap);
}

int st_url_click(char *out, size_t cap, const char *id)
{
    size_t n = 0;
    add(out, cap, &n, ST_HOST "/json/url/");
    web_url_add(out, cap, &n, id);
    return done(n, cap);
}

/* ---- its answers ---- */
void st_found_pair(void *ctx, const char *key, const char *v)
{
    st_found_t *f = ctx;
    station_t *s = &f->now;
    if (key) {
        if (!strcmp(key, "stationuuid")) snprintf(s->id, sizeof s->id, "%.*s", (int)sizeof s->id - 1, v);
        else if (!strcmp(key, "name")) web_utf8(s->name, sizeof s->name, v);
        else if (!strcmp(key, "url_resolved") || (!strcmp(key, "url") && !s->url[0])) { if (*v && strcmp(v, "null") && strlen(v) < sizeof s->url) strcpy(s->url, v); }
        else if (!strcmp(key, "tags")) { web_utf8(s->tags, sizeof s->tags, v); if (strlen(s->tags) + 1 == sizeof s->tags && strrchr(s->tags, ',')) *strrchr(s->tags, ',') = 0; }
        else if (!strcmp(key, "state")) web_utf8(s->place, sizeof s->place, v);
        else if (!strcmp(key, "country") && !s->place[0]) web_utf8(s->place, sizeof s->place, !strcmp(v, "The United States Of America") ? "United States" : v);
        else if (!strcmp(key, "codec")) { f->ok = !strcmp(v, "MP3") || !strncmp(v, "AAC", 3); snprintf(s->codec, sizeof s->codec, "%.7s", v); }
        else if (!strcmp(key, "bitrate")) s->kbps = (uint16_t)(atoi(v) > 0 && atoi(v) < 2000 ? atoi(v) : 0);
        else if (!strcmp(key, "hls")) f->hls = strcmp(v, "0") != 0;
        return;
    }
    bool tls, take = f->ok && !f->hls && s->id[0] && s->name[0] && f->n < f->max;
    char host[128];
    uint16_t port;
    const char *path;
    take = take && web_url_split(s->url, &tls, host, sizeof host, &port, &path);
    for (int i = 0; i < f->n && take; i++) take = !station_same(&f->s[i], s) && strcmp(f->s[i].url, s->url);
    if (take) { s->fm = station_fm(s->name); f->s[f->n++] = *s; }
    memset(s, 0, sizeof *s);
    f->hls = f->ok = false;
}

void st_areas_pair(void *ctx, const char *key, const char *v)
{
    st_areas_t *a = ctx;
    if (key) {
        if (!strcmp(key, "name")) web_utf8(a->now.name, sizeof a->now.name, v);
        else if (!strcmp(key, "iso_3166_1") && strlen(v) == 2) memcpy(a->now.code, v, 3);
        else if (!strcmp(key, "stationcount")) a->now.n = (uint32_t)strtoul(v, NULL, 10);
        return;
    }
    if (a->now.name[0] && a->now.n && a->n < a->max) a->a[a->n++] = a->now;
    memset(&a->now, 0, sizeof a->now);
}

static const char *said(const char *n) { return strncasecmp(n, "The ", 4) ? n : n + 4; }
static int by_name(const void *a, const void *b) { return strcasecmp(said(((const area_t *)a)->name), said(((const area_t *)b)->name)); }
void st_areas_sort(st_areas_t *a) { qsort(a->a, (size_t)a->n, sizeof *a->a, by_name); }
