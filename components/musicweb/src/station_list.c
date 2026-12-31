#include "musicweb/station_list.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* A station is a line: name, address, the directory's number for it, country, state, kinds of music, codec, kbit/s, with tabs between */
enum { F_NAME, F_URL, F_ID, F_CODE, F_STATE, F_TAGS, F_CODEC, F_KBPS, FIELDS };
#define LINE  800                           /* more than all of them have */
#define SEEN  65536u
#define HEAD  "#stations 1 "
#define AREAS "#areas 1 "
#define TAIL  "#end"

bool sl_begin(sl_t *l)
{
    memset(l, 0, sizeof *l);
    l->at = malloc(SL_MOST * sizeof *l->at);
    l->seen = calloc(SEEN, sizeof *l->seen);
    if (l->at && l->seen) return true;
    sl_free(l);
    return false;
}
void sl_free(sl_t *l)
{
    for (int i = 0; i < l->pieces; i++) free(l->piece[i]);
    free(l->at);
    free(l->seen);
    memset(l, 0, sizeof *l);
}

static uint32_t hash(const char *s) { uint32_t h = 2166136261u; for (; *s; s++) h = (h ^ (uint8_t)*s) * 16777619u; return h ? h : 1; }
static bool is_new(sl_t *l, const char *url)                     /* two in four thousand million are taken for one */
{
    const uint32_t h = hash(url);
    for (uint32_t i = h % SEEN; ; i = (i + 1) % SEEN) {
        if (l->seen[i] == h) return false;
        if (!l->seen[i]) { l->seen[i] = h; return true; }
    }
}
static bool put(sl_t *l, const char *line, size_t len)          /* with its 0 */
{
    const uint32_t n = atomic_load(&l->n);
    if (n == SL_MOST) return false;
    if (!l->pieces || l->used + len > SL_PIECE) {
        char *p = l->pieces < SL_PIECES ? malloc(SL_PIECE) : NULL;
        if (!p) return false;
        l->piece[l->pieces++] = p;
        l->used = 0;
    }
    memcpy(l->piece[l->pieces - 1] + l->used, line, len);
    l->at[n] = (uint32_t)(l->pieces - 1) << 16 | (uint32_t)l->used;
    l->used += len;
    atomic_store(&l->n, n + 1);
    return true;
}
static const char *line_of(const sl_t *l, uint32_t i) { return l->piece[l->at[i] >> 16] + (l->at[i] & 0xFFFF); }
static const char *field(const char *line, int k, size_t *n)
{
    while (k--) { line = strchr(line, '\t'); if (!line) { *n = 0; return ""; } line++; }
    *n = strcspn(line, "\t");
    return line;
}
static void get(const char *line, int k, char *out, size_t cap)
{
    size_t n;
    const char *p = field(line, k, &n);
    if (n >= cap) n = cap - 1;
    memcpy(out, p, n);
    out[n] = 0;
}

static void clean(char *s) { for (; *s; s++) if ((uint8_t)*s < ' ') *s = ' '; }
bool sl_add(sl_t *l, const station_t *s, const char *code, const char *state)
{
    char b[LINE];
    station_t t = *s;
    char st[48];
    snprintf(st, sizeof st, "%s", state);
    clean(t.name); clean(t.url); clean(t.id); clean(t.tags); clean(t.codec); clean(st);
    const int n = snprintf(b, sizeof b, "%s\t%s\t%s\t%.2s\t%s\t%s\t%s\t%u", t.name, t.url, t.id, code, st, t.tags, t.codec, t.kbps);
    return n > 0 && n < (int)sizeof b && atomic_load(&l->n) < SL_MOST && is_new(l, t.url) && put(l, b, (size_t)n + 1);
}

bool sl_station(const sl_t *l, uint32_t i, station_t *s)
{
    memset(s, 0, sizeof *s);
    if (i >= atomic_load(&l->n)) return false;
    const char *p = line_of(l, i);
    char k[8];
    get(p, F_NAME, s->name, sizeof s->name);
    get(p, F_URL, s->url, sizeof s->url);
    get(p, F_ID, s->id, sizeof s->id);
    get(p, F_STATE, s->place, sizeof s->place);
    get(p, F_TAGS, s->tags, sizeof s->tags);
    get(p, F_CODEC, s->codec, sizeof s->codec);
    get(p, F_KBPS, k, sizeof k);
    s->kbps = (uint16_t)atoi(k);
    s->fm = station_fm(s->name);
    return true;
}
bool sl_code(const sl_t *l, uint32_t i, char out[3])
{
    out[0] = 0;
    if (i >= atomic_load(&l->n)) return false;
    get(line_of(l, i), F_CODE, out, 3);
    return out[0];
}

/* ---- which of them ---- */
static bool among(const char *p, size_t n, const char *one)      /* "jazz,smooth jazz" */
{
    const size_t k = strlen(one);
    for (const char *end = p + n; p < end;) {
        const char *c = memchr(p, ',', (size_t)(end - p));
        const size_t m = (size_t)((c ? c : end) - p);
        if (m == k && !strncasecmp(p, one, k)) return true;
        if (!c) break;
        p = c + 1;
    }
    return false;
}
static bool is_none(const char *w) { return !strcmp(w, SL_NONE); }
static bool fits(const char *line, const sl_where_t *w)
{
    size_t n;
    const char *p = field(line, F_CODE, &n);
    if (w->code[0] && (n != 2 || memcmp(p, w->code, 2))) return false;
    if (w->state[0]) { p = field(line, F_STATE, &n); if (is_none(w->state) ? n != 0 : n != strlen(w->state) || strncasecmp(p, w->state, n)) return false; }
    if (w->genre[0]) { p = field(line, F_TAGS, &n); return is_none(w->genre) ? !n : among(p, n, w->genre); }
    return true;
}
bool sl_fits(const sl_t *l, uint32_t i, const sl_where_t *w) { return i < atomic_load(&l->n) && fits(line_of(l, i), w); }
uint32_t sl_pick(const sl_t *l, const sl_where_t *w, uint32_t *out, uint32_t cap)
{
    const uint32_t all = atomic_load(&l->n);
    uint32_t n = 0;
    for (uint32_t i = 0; i < all && n < cap; i++) if (fits(line_of(l, i), w)) out[n++] = i;
    return n;
}

#define KINDS 8192u                         /* of music, in one country: Germany has 3,000 */
static int by_size(const void *a, const void *b)
{
    const area_t *x = a, *y = b;
    if (is_none(x->name) != is_none(y->name)) return is_none(x->name) - is_none(y->name);
    return x->n != y->n ? (x->n < y->n) - (x->n > y->n) : strcasecmp(x->name, y->name);
}
int sl_groups(const sl_t *l, const sl_where_t *w, sl_by_t by, area_t *out, int max)
{
    typedef struct { const char *p; uint32_t n; uint8_t len; } kind_t;
    kind_t *k = calloc(KINDS, sizeof *k);
    if (!k) return 0;
    const uint32_t all = atomic_load(&l->n);
    uint32_t kinds = 0;
    for (uint32_t i = 0; i < all; i++) {
        const char *line = line_of(l, i);
        if (!fits(line, w)) continue;
        size_t n;
        const char *p = field(line, by == SL_COUNTRY ? F_CODE : by == SL_STATE ? F_STATE : F_TAGS, &n), *end;
        if (!n && by != SL_COUNTRY) { p = SL_NONE; n = 1; }
        end = p + n;
        while (p < end) {
            const char *c = by == SL_GENRE ? memchr(p, ',', (size_t)(end - p)) : NULL;
            const size_t m = (size_t)((c ? c : end) - p);
            if (m && m < sizeof out->name) {
                uint32_t h = 5381;
                for (size_t j = 0; j < m; j++) h = h * 33 ^ ((uint8_t)p[j] | 32);
                for (h %= KINDS; k[h].p && (k[h].len != m || strncasecmp(k[h].p, p, m)); h = (h + 1) % KINDS) { }
                if (k[h].p) k[h].n++;
                else if (kinds < KINDS * 3 / 4) { k[h] = (kind_t){ p, 1, (uint8_t)m }; kinds++; }
            }
            if (!c) break;
            p = c + 1;
        }
    }
    /* the largest are kept: the smallest that is in goes when a larger one comes */
    int n = 0, least = 0;
    for (uint32_t i = 0; i < KINDS; i++) {
        if (!k[i].p) continue;
        int at = n;
        if (n == max) { if (k[i].n <= out[least].n) continue; at = least; } else n++;
        area_t *a = &out[at];
        memset(a, 0, sizeof *a);
        memcpy(a->name, k[i].p, k[i].len);
        if (by == SL_COUNTRY) memcpy(a->code, a->name, 2);
        a->n = k[i].n;
        if (n == max) for (int j = least = 0; j < n; j++) if (out[j].n < out[least].n) least = j;
    }
    free(k);
    qsort(out, (size_t)n, sizeof *out, by_size);
    return n;
}

/* ---- the directory ---- */
static int url(char *out, size_t cap, const char *what, const char *value)
{
    size_t n = (size_t)snprintf(out, cap, ST_HOST "%s", what);
    if (n < cap && value) web_url_add(out, cap, &n, value);
    return n < cap ? (int)n : 0;
}
#define ASK "/json/stations/search?hidebroken=true&order=clickcount&reverse=true"
int sl_url_country(char *out, size_t cap, const char *code)  { return url(out, cap, ASK "&limit=20000&countrycode=", code); }
int sl_url_genre(char *out, size_t cap, const char *genre)   { return url(out, cap, ASK "&limit=20000&tagExact=true&tag=", genre); }
int sl_url_name(char *out, size_t cap, const char *part)     { return url(out, cap, ASK "&limit=5000&name=", part); }
int sl_url_popular(char *out, size_t cap)                    { return url(out, cap, ASK "&limit=1000", NULL); }
int sl_url_countries(char *out, size_t cap)                  { return url(out, cap, "/json/countries?hidebroken=true&order=stationcount&reverse=true", NULL); }
int sl_url_genres(char *out, size_t cap)                     { return url(out, cap, "/json/tags?hidebroken=true&order=stationcount&reverse=true&limit=250", NULL); }

void sl_found_pair(void *ctx, const char *key, const char *v)
{
    sl_found_t *f = ctx;
    station_t *s = &f->now;
    if (key) {
        if (!strcmp(key, "stationuuid")) snprintf(s->id, sizeof s->id, "%.*s", (int)sizeof s->id - 1, v);
        else if (!strcmp(key, "name")) web_utf8(s->name, sizeof s->name, v);
        else if (!strcmp(key, "url_resolved") || (!strcmp(key, "url") && !s->url[0])) { if (*v && strcmp(v, "null") && strlen(v) < sizeof s->url) strcpy(s->url, v); }
        else if (!strcmp(key, "tags")) { web_utf8(s->tags, sizeof s->tags, v); if (strlen(s->tags) + 1 == sizeof s->tags && strrchr(s->tags, ',')) *strrchr(s->tags, ',') = 0; }
        else if (!strcmp(key, "state")) web_utf8(f->state, sizeof f->state, v);
        else if (!strcmp(key, "countrycode") && strlen(v) == 2) memcpy(f->code, v, 3);
        else if (!strcmp(key, "codec")) { f->ok = !strcmp(v, "MP3") || !strncmp(v, "AAC", 3); f->video = strstr(v, "H.26"); snprintf(s->codec, sizeof s->codec, "%.7s", v); }
        else if (!strcmp(key, "bitrate")) s->kbps = (uint16_t)(atoi(v) > 0 && atoi(v) < 2000 ? atoi(v) : 0);
        else if (!strcmp(key, "hls")) f->hls = strcmp(v, "0") != 0;
        return;
    }
    bool tls;
    char host[128];
    uint16_t port;
    const char *path;
    if (f->hls && !f->ok) snprintf(s->codec, sizeof s->codec, "HLS");       /* of those it often doesn't know what is in them */
    if ((f->ok || f->hls) && !f->video && s->id[0] && s->name[0] && web_url_split(s->url, &tls, host, sizeof host, &port, &path)) sl_add(f->l, s, f->code, f->state);
    sl_t *const l = f->l;
    memset(f, 0, sizeof *f);
    f->l = l;
}

/* ---- the card ---- */
static bool say(bf_t *f, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static bool say(bf_t *f, const char *fmt, ...)
{
    char b[LINE + 2];
    va_list v;
    va_start(v, fmt);
    const int n = vsnprintf(b, sizeof b, fmt, v);
    va_end(v);
    return n > 0 && n < (int)sizeof b && bf_write(f, b, (size_t)n) == (size_t)n;
}
static bool finish(bf_t *f, bool ok, const char *tmp, const char *path)
{
    ok = say(f, TAIL "\n") && ok;
    ok = bf_sync(f) == 0 && ok;
    ok = bf_close(f) == 0 && ok;
    if (ok) { remove(path); ok = rename(tmp, path) == 0; }
    if (!ok) remove(tmp);
    return ok;
}
static bf_t *begin(const char *path, char *tmp, size_t cap) { return snprintf(tmp, cap, "%s.part", path) < (int)cap ? bf_open(tmp, BF_CREATE) : NULL; }
bool sl_save(const char *path, const sl_t *l, int64_t when)
{
    char tmp[200];
    bf_t *f = begin(path, tmp, sizeof tmp);
    if (!f) return false;
    const uint32_t n = atomic_load(&l->n);
    bool ok = say(f, HEAD "%lld\n", (long long)when);
    for (uint32_t i = 0; i < n && ok; i++) { const char *p = line_of(l, i); const size_t k = strlen(p); ok = bf_write(f, p, k) == k && bf_write(f, "\n", 1) == 1; }
    return finish(f, ok, tmp, path);
}
bool sl_save_areas(const char *path, const area_t *a, int n, int64_t when)
{
    char tmp[200];
    bf_t *f = begin(path, tmp, sizeof tmp);
    if (!f) return false;
    bool ok = say(f, AREAS "%lld\n", (long long)when);
    for (int i = 0; i < n && ok; i++) ok = say(f, "%s\t%s\t%u\n", a[i].name, a[i].code, (unsigned)a[i].n);
    return finish(f, ok, tmp, path);
}

typedef struct { bf_t *f; char *b; size_t n, at; } reader_t;
#define READ 32768u
static char *next(reader_t *r)               /* a line of it, without its end. NULL: no more, or it isn't whole */
{
    for (;;) {
        char *e = r->at < r->n ? memchr(r->b + r->at, '\n', r->n - r->at) : NULL;
        if (e) { char *l = r->b + r->at; *e = 0; r->at = (size_t)(e + 1 - r->b); return l; }
        r->n -= r->at;
        memmove(r->b, r->b + r->at, r->n);
        r->at = 0;
        if (r->n == READ) return NULL;       /* no line is that long */
        const size_t k = bf_read(r->f, r->b + r->n, READ - r->n);
        if (!k) return NULL;
        r->n += k;
    }
}
static char *begin_read(reader_t *r, const char *path, const char *head, int64_t *when)
{
    *r = (reader_t){ .f = bf_open(path, BF_READ), .b = malloc(READ) };
    char *l = r->f && r->b ? next(r) : NULL;
    if (!l || strncmp(l, head, strlen(head))) return NULL;
    if (when) *when = strtoll(l + strlen(head), NULL, 10);
    return l;
}
static void end_read(reader_t *r) { if (r->f) bf_close(r->f); free(r->b); }

bool sl_load(const char *path, sl_t *l, int64_t *when)
{
    reader_t r;
    bool whole = false;
    char *p = begin_read(&r, path, HEAD, when);
    while (p && !whole && (p = next(&r))) {
        whole = !strcmp(p, TAIL);
        const size_t k = strlen(p) + 1;
        if (!whole && k <= LINE && !put(l, p, k)) break;
    }
    end_read(&r);
    return whole;
}
int sl_load_areas(const char *path, area_t *a, int max, int64_t *when)
{
    reader_t r;
    int n = 0;
    bool whole = false;
    char *p = begin_read(&r, path, AREAS, when);
    while (p && !whole && (p = next(&r))) {
        whole = !strcmp(p, TAIL);
        if (whole || n == max) continue;
        area_t *o = &a[n];
        char num[12];
        memset(o, 0, sizeof *o);
        get(p, 0, o->name, sizeof o->name);
        get(p, 1, o->code, sizeof o->code);
        get(p, 2, num, sizeof num);
        o->n = (uint32_t)strtoul(num, NULL, 10);
        if (o->name[0]) n++;
    }
    end_read(&r);
    return whole ? n : 0;
}
