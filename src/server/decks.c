#include "server/decks.h"
#include "app/psram.h"
#include "board/board.h"
#include "audiofiles/media_read.h"
#include "radio/fetch.h"
#include "rec/recorder.h"
#include "server/own.h"
#include "server/subsonic.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lib/device.h"
#include "lib/prints.h"
#include "net/near.h"
#include "songid/song_id.h"
#include <dirent.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

static const char *TAG = "decks";
#define DIR_LENT TD_ROOT "/.lent"
#define KEEP     3                           /* files: this song, the next, the one before */
#define PAGE     200
#define SERVE    50
#define STACK    (10 * 1024)
#define TRIES    4                           /* goes on where it broke off */
#define WAKE_MS  45000                       /* until a board that was woken has joined the Wi-Fi and been found */
#ifndef FRESH_MS
#define FRESH_MS 12000                       /* to look who is there now, if those known don't answer */
#endif
#ifndef PRINTS_US
#define PRINTS_US (20 * 1000000ll)           /* for them at each look */
#endif
#define PATH     200
#define ROOM_MIN (64ull * 1024 * 1024)

typedef struct { char track[SONG_ID_TEXT], path[DECKS_PATH]; decks_song_t state; uint32_t used; } have_t;
static _Atomic(SemaphoreHandle_t) s_lock;             /* everything down to s_looks */
static group_peer_t  s_peer[GROUP_MOST] IN_PSRAM;
static _Atomic int   s_n;
static char          s_pass[OWN_PASS];
static have_t        s_have[KEEP] IN_PSRAM;
static char          s_want[2][SONG_ID_TEXT];
static uint32_t      s_used;
static _Atomic int64_t s_looked;             /* when it did last */
static _Atomic uint32_t s_looks;             /* how often the group has looked who is there */
static _Atomic(TaskHandle_t) s_task;

static void lock(void)   { xSemaphoreTake(s_lock, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_lock); }

static bool request(char *url, size_t cap, const group_peer_t *p, const char *pass, const char *method, const char *k1, const char *v1, const char *k2, const char *v2, const char *k3, const char *v3)
{
    sub_server_t s = { .user = OWN_USER };
    char salt[17];
    snprintf(s.url, sizeof s.url, "http://%u.%u.%u.%u:%u", p->ip[0], p->ip[1], p->ip[2], p->ip[3], p->music);
    snprintf(s.pass, sizeof s.pass, "%s", pass);
    snprintf(salt, sizeof salt, "%08lx%08lx", (unsigned long)esp_random(), (unsigned long)esp_random());
    return sub_request(url, cap, &s, salt, method, k1, v1, k1 ? k2 : NULL, v2, k1 && k2 ? k3 : NULL, v3, NULL) > 0;
}

/* ---- what they have ---- */
typedef struct {
    air_t        air;
    sub_xml_t    xml;
    sub_answer_t ans;
    char         url[AIR_URL], stamp[12];
    unsigned     count, prints, age;
    bool         lists;                      /* age was said: it can say which prints it has */
    bool         writes;                     /* its songs are in its own file, which comes with the history */
    sub_song_t   songs[PAGE];
    lib_track_t  put[SERVE];
    uint64_t     file[SERVE];
} talk_t;
static void on_answer(void *ctx, const uint8_t *d, size_t n) { sub_xml_feed(&((talk_t *)ctx)->xml, (const char *)d, n); }
static void on_status(void *ctx, const char *name, const char *key, const char *value)
{
    talk_t *t = ctx;
    if (!key || strcmp(name, "scanStatus")) return;
    if (!strcmp(key, "stamp")) snprintf(t->stamp, sizeof t->stamp, "%s", value);
    if (!strcmp(key, "prints")) t->prints = (unsigned)strtoul(value, NULL, 10);
    if (!strcmp(key, "age")) { t->age = (unsigned)strtoul(value, NULL, 10); t->lists = true; }
    if (!strcmp(key, "written")) t->writes = !strcmp(value, "1");
    if (!strcmp(key, "count")) t->count = (unsigned)strtoul(value, NULL, 10);
}
static bool (*s_go_on)(void);                /* the asking task's */
static bool go_on(void *arg) { (void)arg; return s_go_on(); }

static bool status(talk_t *t, const group_peer_t *p, const char *pass)
{
    const air_to_t to = { .ctx = t, .body = on_answer };
    t->stamp[0] = 0;
    t->prints = 0;
    t->lists = false;
    t->writes = false;
    sub_xml_begin(&t->xml, on_status, t);
    return p->music && request(t->url, sizeof t->url, p, pass, "getScanStatus", NULL, NULL, NULL, NULL, NULL, NULL) && fetch(&t->air, t->url, &to, true, go_on, NULL) == FETCH_OK && t->stamp[0];
}

static const struct { const char *s; uint8_t f; } k_end[] = { { "mp3", MF_MP3 }, { "m4a", MF_M4A }, { "opus", MF_OPUS }, { "ogg", MF_VORBIS }, { "flac", MF_FLAC }, { "wav", MF_WAV }, { "aiff", MF_AIFF }, { "scape", MF_SCAPE }, { "m4a", MF_ALAC }, { "wma", MF_WMA } };
static uint8_t format_of(const char *suffix)
{
    for (size_t i = 0; i < sizeof k_end / sizeof *k_end; i++) if (!strcasecmp(suffix, k_end[i].s)) return k_end[i].f;
    return MF_UNKNOWN;
}

static const char *end_of(uint8_t format)
{
    for (size_t i = 0; i < sizeof k_end / sizeof *k_end; i++) if (k_end[i].f == format) return k_end[i].s;
    return "";
}

/* ---- their lists ----
 * Each deck writes its songs to Sync/<deck>/have.tsv, a line each, and only adds to it: a song that has changed gets another line, one that
 * is gone "-" and its track ID. The last line about a song counts. It comes with the history (net/share), also by way of a third deck.
 * The year a song came out, if its file says one, is a line of its own right after the song's: "#y" and the year. A version that knows nothing of
 * it skips that line, as any that begins with #.
 * One of an older version is asked for its list: Tables/lent-<deck>.tsv, a first line with the stamp it had there, then a song a line, then "#end" */
#define LISTS   TD_ROOT "/Tables"
#define HEAD    "#Tape Deck, songs of another one"
#define LINE    900
#define SYNC    TD_ROOT "/Sync"
static char s_dev[LIB_DECKS][40] IN_PSRAM;            /* the asking task's: whose lists there are. Song's mtime: the place here, from 1 */
static _Atomic uint32_t s_there;             /* a bit for each: it is here now */
static _Atomic uint32_t s_left;              /* and of these, who has said goodbye since it was last asked who is there */
static _Atomic uint32_t s_said;              /* who has said that it is here, or was just found. It counts as here until the asking task has looked, which may be busy for half a minute */
static uint32_t s_said_then;                 /* the asking task's: as of when it began to look */
static atomic_bool s_doubt, s_news;          /* missed once; somebody left: what is lent by whom is to be made anew */
static atomic_bool s_loaded, s_expect, s_told;

void decks_none(void)          { s_told = true; }
void decks_expect(void)        { s_expect = s_told = true; }
bool decks_ready(void)         { return s_told && (!s_expect || s_loaded); }
/* This one may itself have its Wi-Fi off to save its battery: then nobody has been looked for */
bool decks_reach(uint32_t id)
{
    const uint32_t by = library_served_by(id);
    return by && by <= LIB_DECKS && ((s_there | s_said) >> (by - 1) & 1 || group_naps() || near_there(s_dev[by - 1]));
}

bool decks_reach_name(const char *name)
{
    char is[LIB_DECK_NAME];
    for (uint32_t i = 0; i <= LIB_DECKS; i++) if (library_deck(i, is) && !strcmp(is, name)) return !i || (s_there | s_said) >> (i - 1) & 1 || group_naps() || near_there(is);
    return false;
}

static bool good_name(const char *s) { return s[0] && s[strspn(s, "abcdefghijklmnopqrstuvwxyz0123456789-")] == 0; }        /* it comes from the network, and becomes a file's */
static void list_path(char p[PATH], const char *dev, const char *end) { snprintf(p, PATH, LISTS "/lent-%s.%s", dev, end); }
static void have_path(char p[PATH], const char *dev) { snprintf(p, PATH, SYNC "/%s/have.tsv", dev); }
/* changes when that file does; 0: there is none */
static uint64_t have_seen(const char *dev)
{
    char p[PATH];
    struct stat st;
    have_path(p, dev);
    return stat(p, &st) == 0 && st.st_size > 0 ? (uint64_t)st.st_size << 32 | ((uint32_t)st.st_mtime ^ (uint32_t)st.st_ino) : 0;
}
static const char *own_name(void)            /* this deck's, "" if the card can't be written to */
{
    static char name[40];
    char dir[240];
    if (!name[0] && device_dir(TD_ROOT, dir, sizeof dir)) snprintf(name, sizeof name, "%s", device_name(dir));
    return name;
}
static int place_of(const char *dev, bool make)
{
    int at = -1;
    for (int i = 0; i < LIB_DECKS; i++) {
        if (!strcmp(s_dev[i], dev)) return i;
        if (at < 0 && !s_dev[i][0]) at = i;
    }
    if (!make || !good_name(dev)) return -1;
    if (at >= 0) snprintf(s_dev[at], sizeof s_dev[at], "%s", dev);
    return at;
}
static void look_for_lists(void)
{
    DIR *d = opendir(LISTS);
    for (struct dirent *e; d && (e = readdir(d));) {
        char name[40];
        const size_t n = strlen(e->d_name);
        if (n < 10 || n - 9 >= sizeof name || strncmp(e->d_name, "lent-", 5) || strcmp(e->d_name + n - 4, ".tsv")) continue;
        snprintf(name, sizeof name, "%.*s", (int)(n - 9), e->d_name + 5);
        place_of(name, true);
    }
    if (d) closedir(d);
    d = opendir(SYNC);
    for (struct dirent *e; d && (e = readdir(d));) if (good_name(e->d_name) && strlen(e->d_name) < sizeof s_dev[0] && strcmp(e->d_name, own_name()) && have_seen(e->d_name)) place_of(e->d_name, true);
    if (d) closedir(d);
}
static void stamp_of(const char *dev, char out[12])
{
    char p[PATH], l[120] = "";
    list_path(p, dev, "tsv");
    out[0] = 0;
    FILE *f = fopen(p, "rb");
    if (!f) return;
    if (fgets(l, sizeof l, f) && !strncmp(l, HEAD "\t", sizeof HEAD)) snprintf(out, 12, "%.*s", (int)strcspn(l + sizeof HEAD, "\n"), l + sizeof HEAD);
    fclose(f);
}
static void put(FILE *f, const char *s) { for (; *s; s++) fputc((uint8_t)*s < ' ' ? ' ' : *s, f); }

/* all that it has. False: it broke off, and the list from before stays */
static bool fetch_list(talk_t *t, const group_peer_t *p, const char *pass, const char *stamp, unsigned count)
{
    char tmp[PATH], path[PATH];
    unsigned got = 0;
    list_path(tmp, p->name, "tmp");
    list_path(path, p->name, "tsv");
    mkdir(LISTS, 0775);
    FILE *f = fopen(tmp, "wb");
    if (!f) return false;
    fprintf(f, HEAD "\t%s\n", stamp);
    bool ok = true;
    while (ok && got < count) {
        char from[12];
        snprintf(from, sizeof from, "%u", got);
        const air_to_t to = { .ctx = t, .body = on_answer };
        memset(&t->ans, 0, sizeof t->ans);
        t->ans.songs = t->songs;
        t->ans.max_songs = PAGE;
        sub_xml_begin(&t->xml, sub_tag, &t->ans);
        ok = request(t->url, sizeof t->url, p, pass, "search3", "songOffset", from, "songCount", "200", "albumCount", "0") && fetch(&t->air, t->url, &to, true, go_on, NULL) == FETCH_OK && t->ans.ok && t->ans.n_songs;
        for (int i = 0; ok && i < t->ans.n_songs; i++) {
            const sub_song_t *s = &t->songs[i];
            const uint16_t no = s->disc && s->disc < 100 && s->track < 100 ? (uint16_t)(s->disc * 100 + s->track) : s->track;
            fprintf(f, "%s\t%016llx\t%u\t%llu\t%s\t%u\t", s->id, (unsigned long long)s->file, (unsigned)(s->ms ? s->ms : s->seconds < 86400 * 7 ? s->seconds * 1000 : 0), (unsigned long long)s->size, s->suffix, no);
            put(f, s->title[0] ? s->title : "Untitled"); fputc('\t', f);
            put(f, s->artist[0] ? s->artist : "Unknown Artist"); fputc('\t', f);
            put(f, s->album); fputc('\t', f);
            put(f, s->genre); fputc('\n', f);
        }
        got += (unsigned)t->ans.n_songs;
    }
    ok = ok && got == count && fprintf(f, "#end\n") > 0;     /* an answer that broke off looks like a short one */
    ok = fclose(f) == 0 && ok;
    if (ok) { remove(path); ok = rename(tmp, path) == 0; } else remove(tmp);
    return ok;
}

/* ---- which line of a list counts ---- */
typedef struct { song_id_t id; uint32_t at; uint16_t year; uint64_t sum; } row_t;       /* at: where the line begins; year: 0: it says none; sum: of what both say, 0: the song is gone */
#define YEAR "#y\t"
static uint16_t year_of(const char *line) { const int y = !strncmp(line, YEAR, sizeof YEAR - 1) ? atoi(line + sizeof YEAR - 1) : 0; return y >= 1000 && y <= 9999 ? (uint16_t)y : 0; }
static uint64_t with_year(uint64_t sum, uint16_t year) { const uint64_t h = year ? sum ^ year * 0x9e3779b97f4a7c15ull : sum; return h ? h : 1; }
static int by_id(const void *a, const void *b) { return memcmp(a, b, sizeof(song_id_t)); }
static int by_row(const void *pa, const void *pb)
{
    const row_t *a = pa, *b = pb;
    const int c = by_id(a, b);
    return c ? c : a->at < b->at ? -1 : a->at > b->at;
}
static uint64_t sum_of(const char *s) { uint64_t h = 14695981039346656037ull; while (*s) h = (h ^ (uint8_t)*s++) * 1099511628211ull; return h ? h : 1; }
/* The last line about each song, in the order of the IDs. malloc'd; NULL: no memory. whole: it ends with a whole line */
static row_t *rows_of(FILE *f, char *line, uint32_t *n, bool *whole)
{
    uint32_t cap = 1024, k = 0;
    row_t *r = heap_caps_malloc(cap * sizeof *r, MALLOC_CAP_SPIRAM);
    *whole = true;
    bool song = false;                       /* the line before was a song's: its year may follow */
    for (uint32_t at = 0, next; r && fgets(line, LINE, f); at = next) {
        const size_t len = strlen(line);
        next = (uint32_t)ftell(f);           /* a damaged list may have zeros in it */
        *whole = len && line[len - 1] == '\n';
        if (!*whole) continue;               /* the rest of it is still to come */
        line[len - 1] = 0;
        if (song && year_of(line)) { r[k - 1].year = year_of(line); r[k - 1].sum = with_year(r[k - 1].sum, r[k - 1].year); }
        song = false;
        const bool gone = !strncmp(line, "-\t", 2);
        char id[SONG_ID_TEXT];
        const char *from = line + (gone ? 2 : 0);
        const size_t l = strcspn(from, "\t");
        row_t x = { .at = at, .sum = gone ? 0 : sum_of(line) };
        if (l >= sizeof id) continue;
        memcpy(id, from, l);
        id[l] = 0;
        if (!song_id_read(&x.id, id)) continue;
        if (k == cap) {
            row_t *more = heap_caps_realloc(r, (cap *= 2) * sizeof *r, MALLOC_CAP_SPIRAM);
            if (!more) { heap_caps_free(r); return NULL; }
            r = more;
        }
        r[k++] = x;
        song = !gone;
    }
    if (!r) return NULL;
    qsort(r, k, sizeof *r, by_row);
    *n = 0;
    for (uint32_t i = 0; i < k; i++) if (i + 1 == k || by_id(&r[i], &r[i + 1])) r[(*n)++] = r[i];
    return r;
}

/* ---- this deck's own ---- */
static _Atomic uint32_t s_wrote;             /* so often something was added */
static atomic_bool s_written;                /* all its songs are in the file */
uint32_t decks_own(void)     { return s_wrote; }
bool     decks_written(void) { return s_written; }

static size_t clean(char *o, size_t cap, const char *s) { size_t n = 0; for (; *s && n + 1 < cap; s++) o[n++] = (uint8_t)*s < ' ' ? ' ' : *s; o[n] = 0; return n; }
static bool song_text(uint32_t id, lib_track_t *t, char *line, song_id_t *is)
{
    char track[SONG_ID_TEXT];
    uint64_t file = 0;
    uint32_t ms;
    if (!library_track(id, track) || !song_id_read(is, track) || !library_get(id, t) || library_next_file(id, &file, &ms) != id) return false;
    size_t n = (size_t)snprintf(line, LINE, "%s\t%016llx\t%u\t%llu\t%s\t%u", track, (unsigned long long)file, (unsigned)t->duration_ms, (unsigned long long)t->size, end_of(t->format), (unsigned)t->track_no);
    const char *const text[] = { t->title[0] ? t->title : "Untitled", t->artist[0] ? t->artist : "Unknown Artist", t->album, t->genre };
    for (int i = 0; i < 4; i++) { line[n++] = '\t'; n += clean(line + n, LINE - 2 - n, text[i]); }
    return true;
}
/* What has changed since the last time is added. False: later again */
static bool write_own(void)
{
    lib_status_t st;
    char p[PATH];
    library_status(&st);
    if (st.scanning || !own_name()[0]) return false;                         /* not all of them are known yet */
    char *line = malloc(LINE);
    lib_track_t *t = malloc(sizeof *t);
    uint32_t *ids = NULL, n_was = 0, n = 0, added = 0;
    row_t *was = NULL;
    bool whole = true;
    have_path(p, own_name());
    FILE *f = line && t ? fopen(p, "a+b") : NULL;
    bool ok = f != NULL;
    if (ok) {
        rewind(f);
        ok = (was = rows_of(f, line, &n_was, &whole)) != NULL && fseek(f, 0, SEEK_END) == 0;
        n = library_card_songs(&ids);
        ok = ok && ids;
    }
    uint8_t *here = ok ? calloc(1, n_was + 1) : NULL;
    ok = here != NULL;
    if (ok && !whole) ok = fputc('\n', f) != EOF;       /* torn off by a power cut */
    library_reading(true);
    for (uint32_t i = 0; ok && i < n; i++) {
        song_id_t id;
        if (!song_text(ids[i], t, line, &id)) continue;
        const row_t *r = bsearch(&id, was, n_was, sizeof *was, by_id);
        if (r) here[r - was] = 1;
        const uint16_t says = library_year(ids[i]), year = says >= 1000 && says <= 9999 ? says : 0;
        if (r && r->sum == with_year(sum_of(line), year)) continue;
        ok = fputs(line, f) >= 0 && fputc('\n', f) != EOF && (!year || fprintf(f, YEAR "%u\n", (unsigned)year) > 0);
        added++;
    }
    library_reading(false);
    /* only a complete look at the card can tell what is gone; and nothing may have changed meanwhile */
    library_status(&st);
    if (st.scanning) ok = false;
    for (uint32_t i = 0; ok && st.whole && i < n_was; i++) if (was[i].sum && !here[i]) {
        char track[SONG_ID_TEXT];
        song_id_text(&was[i].id, track);
        ok = fprintf(f, "-\t%s\n", track) > 0;
        added++;
    }
    if (f && fclose(f)) ok = false;
    if (added) { s_wrote++; ESP_LOGI(TAG, "%u changes written down for the others", (unsigned)added); }
    if (ok) s_written = true;
    free(here);
    free(ids);
    heap_caps_free(was);
    free(t);
    free(line);
    return ok;
}

/* ---- all lists into the library, but for the songs that are here ---- */
typedef struct { song_id_t track; uint32_t id; } own_t;      /* the track first: by_id */
static own_t *own_songs(uint32_t *n)
{
    uint32_t *ids, k = 0;
    *n = library_card_songs(&ids);
    own_t *own = ids ? heap_caps_malloc((*n + 1) * sizeof *own, MALLOC_CAP_SPIRAM) : NULL;
    for (uint32_t i = 0; own && i < *n; i++) { char track[SONG_ID_TEXT]; if (library_track(ids[i], track) && song_id_read(&own[k].track, track)) own[k++].id = ids[i]; }
    free(ids);
    *n = k;
    if (own) qsort(own, k, sizeof *own, by_id);
    return own;
}
static bool lend_all(talk_t *t)
{
    uint32_t n_own, lent = 0;
    own_t *own = own_songs(&n_own);
    char *line = malloc(LINE);
    bool room = own && line;
    if (room) library_lend_begin();
    library_lend_name(0, own_name());
    for (uint32_t i = 0; i < LIB_DECKS; i++) library_lend_name(i + 1, s_dev[i]);
    for (int round = 0; round < 2; round++) for (int i = 0; room && i < LIB_DECKS; i++) {        /* who is here comes first */
        if (!s_dev[i][0] || (s_there >> i & 1) != (round == 0)) continue;
        char p[PATH];
        if (have_seen(s_dev[i])) have_path(p, s_dev[i]); else list_path(p, s_dev[i], "tsv");
        FILE *f = fopen(p, "rb");
        if (!f) continue;
        setvbuf(f, NULL, _IOFBF, 16384);
        uint32_t k = 0, n_rows = 0;
        bool whole;
        row_t *rows = rows_of(f, line, &n_rows, &whole);
        room = rows != NULL;
        rewind(f);
        for (bool more = true; more && room;) {
            const uint32_t at = (uint32_t)ftell(f);
            more = fgets(line, LINE, f) != NULL;
            char *c[10] = { line };
            int n = 1;
            song_id_t id;
            if (more && line[0] != '#' && line[0] != '-') {
                line[strcspn(line, "\n")] = 0;
                for (char *s = line; n < 10 && (s = strchr(s, '\t')); ) { *s++ = 0; c[n++] = s; }
                lib_track_t *l = &t->put[k];
                memset(l, 0, sizeof *l);
                const row_t *r = n == 10 && song_id_read(&id, c[0]) ? bsearch(&id, rows, n_rows, sizeof *rows, by_id) : NULL;
                const own_t *here = r && r->at == at ? bsearch(&id, own, n_own, sizeof *own, by_id) : NULL;
                if (here) library_lend_on(here->id, i + 1);
                else if (r && r->at == at && (l->format = format_of(c[4])) != MF_UNKNOWN) {
                    char track[SONG_ID_TEXT];
                    song_id_text(&id, track);              /* a name of a file is made of it */
                    snprintf(l->path, sizeof l->path, LIB_LENT "%s", track);
                    const uint32_t other = library_serve_has(l->path);
                    if (other != LIB_NONE) library_lend_on(other, i + 1);
                    else {
                        t->file[k] = strtoull(c[1], NULL, 16);
                        l->duration_ms = (uint32_t)strtoul(c[2], NULL, 10);
                        l->size = strtoull(c[3], NULL, 10);
                        l->track_no = (uint16_t)strtoul(c[5], NULL, 10);
                        snprintf(l->title, sizeof l->title, "%s", c[6]);
                        snprintf(l->artist, sizeof l->artist, "%s", c[7]);
                        snprintf(l->album, sizeof l->album, "%s", c[8]);
                        snprintf(l->genre, sizeof l->genre, "%s", c[9]);
                        l->year = r->year;
                        l->mtime = i + 1;
                        k++;
                    }
                }
            }
            if (k < SERVE && (more || !k)) continue;
            room = library_serve(t->put, k) == k;
            for (uint32_t s = 0; s < k; s++) library_lend_file(library_serve_has(t->put[s].path), t->file[s]);
            lent += k;
            k = 0;
        }
        heap_caps_free(rows);
        fclose(f);
    }
    if (own && line) library_lend_end();
    if (!room) ESP_LOGW(TAG, "no room for all of their songs");
    heap_caps_free(own);
    free(line);
    (void)lent;
    ESP_LOGI(TAG, "%u songs are on other Tape Decks", (unsigned)lent);
    return own && line;
}

/* ---- their prints ---- */
typedef struct { uint8_t *b; size_t n; uint64_t file[OWN_PRINTS], mine[OWN_PRINTS]; uint32_t ms[OWN_PRINTS]; int asked, kept; bool bad; } take_t;      /* mine, ms: as the song is known here */
static void on_prints(void *ctx, const uint8_t *d, size_t n)
{
    take_t *k = ctx;
    const size_t magic = sizeof OWN_MAGIC - 1;
    while (n && !k->bad) {
        own_print_t h = { 0 };
        size_t need = magic;
        if (k->n >= magic) {
            need = magic + sizeof h;
            if (k->n >= need) { memcpy(&h, k->b + magic, sizeof h); need += h.steps * PRINT_STEP; }
        }
        const size_t take = need - k->n < n ? need - k->n : n;
        memcpy(k->b + k->n, d, take);
        k->n += take; d += take; n -= take;
        if (k->n < need) break;
        if (k->n == magic) { k->bad = memcmp(k->b, OWN_MAGIC, magic) != 0; continue; }
        if (k->n == magic + sizeof h && !h.steps) {
            memcpy(&h, k->b + magic, sizeof h);
            k->bad = !h.steps || h.steps > PRINTS_LONG;
            continue;
        }
        int i = 0;
        while (i < k->asked && k->file[i] != h.file) i++;
        if (i == k->asked || !prints_add(k->mine[i], k->ms[i], 0, k->b + magic + sizeof h, h.steps)) k->bad = true; else k->kept++;
        k->n = magic;
    }
}
static bool ask_prints(talk_t *t, const group_peer_t *p, const char *pass, take_t *k)
{
    if (!request(t->url, sizeof t->url, p, pass, "tapeDeckPrints", NULL, NULL, NULL, NULL, NULL, NULL)) return false;
    size_t n = strlen(t->url);
    for (int i = 0; i < k->asked; i++) n += (size_t)snprintf(t->url + n, sizeof t->url - n, "&f=%016llx", (unsigned long long)k->file[i]);      /* 19 each: there is room, AIR_URL */
    k->n = 0;
    k->kept = 0;
    const air_to_t to = { .ctx = k, .body = on_prints, .file = true };
    const bool ok = fetch(&t->air, t->url, &to, true, go_on, NULL) == FETCH_OK && !k->bad;
    k->asked = 0;
    vTaskDelay(pdMS_TO_TICKS(20));
    return ok;
}
static uint8_t *print_room(void) { return heap_caps_malloc(sizeof OWN_MAGIC + sizeof(own_print_t) + PRINTS_LONG * PRINT_STEP, MALLOC_CAP_SPIRAM); }

/* All prints another one has, of whoever's songs: what it has made of a board's songs, or of its own copy of one of them (work/borrowed.h).
 * at: how far its prints have been looked through. Copies are known by their track ID, and nearly as long */
#define COPY_MS 3000
#define ROWS_ROOM (sizeof OWN_LIST - 1 + sizeof(own_list_t) + OWN_ROWS * sizeof(own_row_t))
typedef struct { uint32_t age, at; } far_t;
typedef struct { uint8_t *b; size_t n; bool bad; } rows_t;
static void on_rows(void *ctx, const uint8_t *d, size_t n)
{
    rows_t *r = ctx;
    if (r->bad || n > ROWS_ROOM - r->n) { r->bad = true; return; }
    memcpy(r->b + r->n, d, n);
    r->n += n;
}
/* A song on this deck's own card: its print is made here, except on the boards, which take that from the others, too */
static bool own_song(uint32_t id, uint64_t *file, uint32_t *ms)
{
#ifdef TD_NO_PRINTS
    return library_next_file(id, file, ms) == id;
#else
    (void)id; (void)file; (void)ms;
    return false;
#endif
}
static bool fetch_new(talk_t *t, const group_peer_t *p, const char *pass, far_t *far, uint32_t age, uint32_t count)
{
    const size_t magic = sizeof OWN_LIST - 1;
    take_t k = { .b = print_room() };
    rows_t r = { .b = heap_caps_malloc(ROWS_ROOM, MALLOC_CAP_SPIRAM) };
    const int64_t until = esp_timer_get_time() + PRINTS_US;
    int all = 0;
    bool ok = k.b && r.b;
    if (far->age != age || far->at > count) *far = (far_t){ .age = age };
    while (ok && far->at < count && s_go_on()) {
        char from[12];
        own_list_t h;
        snprintf(from, sizeof from, "%u", (unsigned)far->at);
        const air_to_t to = { .ctx = &r, .body = on_rows, .file = true };
        r.n = 0;
        ok = request(t->url, sizeof t->url, p, pass, "tapeDeckPrinted", "from", from, NULL, NULL, NULL, NULL) && fetch(&t->air, t->url, &to, true, go_on, NULL) == FETCH_OK
             && !r.bad && r.n >= magic + sizeof h && !memcmp(r.b, OWN_LIST, magic);
        if (!ok) break;
        memcpy(&h, r.b + magic, sizeof h);
        ok = h.age == age && h.rows <= OWN_ROWS && r.n == magic + sizeof h + h.rows * sizeof(own_row_t) && (!h.next || h.next > far->at);
        for (uint32_t i = 0; ok && i < h.rows; i++) {
            own_row_t x;
            uint64_t file;
            uint32_t ms;
            memcpy(&x, r.b + magic + sizeof h + i * sizeof x, sizeof x);
            const uint32_t id = library_of_song(x.song);
            if (id == LIB_NONE || (library_lent_next(id, &file, &ms) != id && !own_song(id, &file, &ms)) || !file || (x.ms > ms ? x.ms - ms : ms - x.ms) > COPY_MS || prints_find(file, ms) != PRINTS_NONE) continue;
            bool twice = false;                              /* two of its files are that song */
            for (int c = 0; c < k.asked; c++) twice |= k.mine[c] == file;
            if (twice) continue;
            k.file[k.asked] = x.file;
            k.mine[k.asked] = file;
            k.ms[k.asked++] = ms;
            if (k.asked < OWN_PRINTS) continue;
            ok = ask_prints(t, p, pass, &k) && esp_timer_get_time() < until;
            all += k.kept;
        }
        if (ok && k.asked) { ok = ask_prints(t, p, pass, &k); all += k.kept; }
        if (ok) far->at = h.next ? h.next : count;           /* else these are gone through again, for those that are missing */
        if (esp_timer_get_time() > until) break;
    }
    if (all) { prints_keep(); ESP_LOGI(TAG, "%d prints from %s", all, p->name); }
    heap_caps_free(k.b);
    heap_caps_free(r.b);
    return ok && far->at >= count;
}

/* One of an older version has only those of its own songs. As many as there is time for; the others at the next look. False: not all */
static bool fetch_prints(talk_t *t, const group_peer_t *p, const char *pass, int dev)
{
    take_t k = { .b = print_room() };
    const int64_t until = esp_timer_get_time() + PRINTS_US;
    uint32_t id = 0;
    int all = 0;
    bool ok = k.b != NULL, more = true;
    while (ok && more && s_go_on()) {
        if (esp_timer_get_time() > until) { ok = false; break; }
        uint64_t file;
        uint32_t ms;
        k.asked = 0;
        while (k.asked < OWN_PRINTS && (more = (id = library_lent_next(id, &file, &ms)) != LIB_NONE)) {
            if (library_served_by(id) == (uint32_t)dev + 1 && file && prints_find(file, ms) == PRINTS_NONE) { k.file[k.asked] = k.mine[k.asked] = file; k.ms[k.asked++] = ms; }
            id++;
        }
        if (!k.asked) break;
        ok = ask_prints(t, p, pass, &k);
        all += k.kept;
    }
    if (all) { prints_keep(); ESP_LOGI(TAG, "%d prints from %s", all, p->name); }
    heap_caps_free(k.b);
    return ok && s_go_on();
}

static uint32_t s_own;                       /* own_stamp, as of the last decks_write */
void decks_write(void)
{
    static uint32_t done;
    s_own = own_stamp(NULL);
    if ((s_own != done || !s_written) && write_own()) done = s_own;
}

bool decks_look(const group_peer_t *peer, int n, const char *pass, bool sure, bool (*still)(void))
{
    static uint32_t had_own;                 /* own_stamp, as the library was made */
    static uint32_t prints_of[LIB_DECKS];    /* how many it had when it was asked for all; its number and 1 */
    static uint64_t seen[LIB_DECKS];         /* their files, as the library was made */
    if (!s_lock) { SemaphoreHandle_t l = xSemaphoreCreateMutex(); if (!l) return false; s_lock = l; }
    lock();
    s_n = n;
    if (n) memcpy(s_peer, peer, (size_t)n * sizeof *peer);
    snprintf(s_pass, sizeof s_pass, "%s", pass);
    unlock();
    s_looked = esp_timer_get_time();
    s_looks++;
    if (s_task) xTaskNotifyGive(s_task);
    talk_t *t = heap_caps_calloc(1, sizeof *t, MALLOC_CAP_SPIRAM);
    if (!t) return false;
    s_go_on = still;
    bool changed = !s_loaded;
    if (atomic_exchange(&s_news, false)) changed = true;
    look_for_lists();
    uint32_t there = 0, own = s_own ? s_own : (s_own = own_stamp(NULL));
    unsigned has[LIB_DECKS] = { 0 };
    static far_t far[LIB_DECKS] IN_PSRAM;
    unsigned age[LIB_DECKS];
    bool lists[LIB_DECKS] = { 0 };
    for (int i = 0; i < n; i++) {
        const int dev = peer[i].music ? place_of(peer[i].name, true) : -1;      /* 0: an older version */
        char stamp[12];
        if (dev < 0) continue;
        there |= 1u << dev;
        if (!still() || !status(t, &peer[i], pass)) continue;
        has[dev] = t->prints + 1;
        age[dev] = t->age;
        lists[dev] = t->lists;
        stamp_of(s_dev[dev], stamp);
        if (!t->writes && !have_seen(s_dev[dev]) && strcmp(stamp, t->stamp) && fetch_list(t, &peer[i], pass, t->stamp, t->count)) { changed = true; prints_of[dev] = 0; }
    }
    there &= ~s_left;
    if (s_there & ~there && !sure && !s_doubt) { s_doubt = true; there |= s_there; }
    else s_doubt = false;
    uint64_t now[LIB_DECKS];
    for (int i = 0; i < LIB_DECKS; i++) if ((now[i] = s_dev[i][0] ? have_seen(s_dev[i]) : 0) != seen[i]) {
        changed = true;
        if (!now[i] || seen[i]) continue;    /* the first time: the list that was asked for isn't needed any more */
        char p[PATH];
        list_path(p, s_dev[i], "tsv");
        remove(p);
    }
    if (there != s_there || own != had_own) changed = true;
    s_there = there;
    s_there &= ~s_left;                      /* just now */
    s_said &= sure ? 0 : ~s_said_then;       /* now it has been looked */
    s_said_then = 0;
    if (changed && lend_all(t)) { had_own = own; memcpy(seen, now, sizeof seen); s_loaded = true; }
    /* a board makes none and needs none, but keeps them all the same: whoever is only ever on together with it gets them from it */
    if (changed) memset(far, 0, sizeof far); /* there are other songs that a print may be of */
    for (int i = 0; i < n && still(); i++) {
        const int dev = peer[i].music ? place_of(peer[i].name, false) : -1;
        if (dev < 0 || has[dev] < 2) continue;
        if (lists[dev]) fetch_new(t, &peer[i], pass, &far[dev], age[dev], has[dev] - 1);
        else if ((has[dev] != prints_of[dev] || changed) && fetch_prints(t, &peer[i], pass, dev)) prints_of[dev] = has[dev];
    }
    heap_caps_free(t);
    return changed;
}

bool decks_forget(void)
{
    bool any = false;
    look_for_lists();
    for (int i = 0; i < LIB_DECKS; i++) {
        char p[PATH];
        if (!s_dev[i][0]) continue;
        list_path(p, s_dev[i], "tsv");
        remove(p);
        have_path(p, s_dev[i]);
        remove(p);
        s_dev[i][0] = 0;
        any = true;
    }
    s_there = s_left = s_said = 0;
    s_doubt = false;
    s_expect = false;
    s_loaded = false;                        /* perhaps it joins another one */
    if (s_lock) { lock(); s_n = 0; unlock(); }
    for (uint32_t i = 0; i <= LIB_DECKS; i++) library_lend_name(i, "");
    if (any) { library_lend_begin(); library_lend_end(); }
    return any;
}

/* ---- a song's file ---- */
typedef struct { air_t air; FILE *f; char url[AIR_URL], track[SONG_ID_TEXT]; uint64_t got; uint8_t first[64]; size_t n_first; bool bad, begun;
                 char part[DECKS_PATH]; bool (*on)(void *arg); void *arg; } get_t;       /* on: not the player's; who asks for it says how long */

static bool wanted(void *arg)
{
    const get_t *g = arg;
    if (g->on) return !g->bad && g->on(g->arg);
    lock();
    bool is = !strcmp(s_want[0], g->track);
    if (!is && !strcmp(s_want[1], g->track)) {               /* the next one, unless the first one still has to come */
        is = !s_want[0][0];
        for (int i = 0; i < KEEP; i++) is |= !strcmp(s_have[i].track, s_want[0]) && s_have[i].state != DECKS_COMING;
    }
    unlock();
    return is && !g->bad;
}
static void on_file(void *ctx, const uint8_t *d, size_t n)
{
    get_t *g = ctx;
    if (!g->begun) {                         /* from the beginning after all? */
        g->begun = true;
        if (g->got && !g->air.partial) { g->got = 0; g->n_first = 0; fclose(g->f); if (!(g->f = fopen(g->part, "wb"))) g->bad = true; }
    }
    for (size_t i = 0; i < n && g->n_first < sizeof g->first; i++) g->first[g->n_first++] = d[i];
    if (!g->bad && g->f && fwrite(d, 1, n, g->f) != n) g->bad = true;
    g->got += n;
}

/* false: this deck hasn't got it, or it broke off for good */
static bool get_from(get_t *g, const group_peer_t *p, const char *pass)
{
    g->got = 0;
    g->n_first = 0;
    g->bad = false;
    if (!p->music || !(g->f = fopen(g->part, "wb"))) return false;
    setvbuf(g->f, NULL, _IOFBF, 32768);
    bool ok = false;
    for (int i = 0; i < TRIES && !ok && wanted(g); i++) {
        const uint64_t before = g->got;
        const air_to_t to = { .ctx = g, .body = on_file, .file = true, .from = g->got };
        g->begun = false;
        if (!request(g->url, sizeof g->url, p, pass, "stream", "id", g->track, "format", "raw", NULL, NULL)) break;
        const fetch_t r = fetch(&g->air, g->url, &to, true, wanted, g);
        ok = r == FETCH_OK && !g->bad && g->got;
        if (r == FETCH_REFUSED || r == FETCH_STOPPED || r == FETCH_NO_MEMORY || (r == FETCH_NO_ANSWER && g->got == before)) break;
    }
    if (!g->f || fclose(g->f)) ok = false;
    return ok && memcmp(g->first, "<?xml", 5);           /* that would be why not */
}

static void slot(const char *track, decks_song_t state, const char *path)        /* under the lock */
{
    have_t *h = NULL;
    for (int i = 0; i < KEEP; i++) if (!strcmp(s_have[i].track, track)) h = &s_have[i];
    for (int i = 0; !h && i < KEEP; i++) if (!s_have[i].track[0]) h = &s_have[i];
    if (!h) {
        for (int i = 0; i < KEEP; i++) if (strcmp(s_have[i].track, s_want[0]) && strcmp(s_have[i].track, s_want[1]) && (!h || s_have[i].used < h->used)) h = &s_have[i];
        if (h && h->path[0]) remove(h->path);
    }
    if (!h) return;                          /* can't be: two are wanted, three are there */
    if (strcmp(h->track, track)) memset(h, 0, sizeof *h);
    snprintf(h->track, sizeof h->track, "%s", track);
    snprintf(h->path, sizeof h->path, "%s", path);
    h->state = state;
    h->used = ++s_used;
}

/* It has come: from .part to its name, with the ending that fits what is in it */
static bool put_there(get_t *g, uint8_t format, const char *to, char path[DECKS_PATH])
{
    const char *end = sub_file_ext(sub_file_kind(g->first, g->n_first));
    if (*end == '.') end++;
    if (!*end) end = format == MF_SCAPE ? "scape" : format == MF_VORBIS ? "ogg" : format == MF_WMA ? "wma" : format == MF_MP3 ? "mp3" : "";
    if (!*end || snprintf(path, DECKS_PATH, "%s.%s", to, end) >= DECKS_PATH) return false;
    remove(path);
    return rename(g->part, path) == 0;
}

static bool fetch_song(const char *track)
{
    get_t *g = heap_caps_calloc(1, sizeof *g, MALLOC_CAP_SPIRAM);
    lib_track_t *t = malloc(sizeof *t);
    const uint32_t id = library_find_track(track);
    uint64_t all, left;
    bool ok = false;
    const bool napped = group_naps();        /* this one's own Wi-Fi is off */
    group_awake(600);
    if (g && t && id != LIB_NONE && library_get(id, t)) {
        snprintf(g->track, sizeof g->track, "%s", track);
        snprintf(g->part, sizeof g->part, DIR_LENT "/.part");
        if (board_sd_space(&all, &left) && left < t->size + ROOM_MIN) ESP_LOGW(TAG, "the card is full");
        else for (int round = 0; round < 2 && !ok && wanted(g); round++) {
            const uint32_t looks = s_looks;
            for (int i = 0;; i++) {
                lock();
                const bool more = i < s_n;
                const group_peer_t p = more ? s_peer[i] : (group_peer_t){ 0 };
                char pass[OWN_PASS];
                memcpy(pass, s_pass, sizeof pass);
                unlock();
                if (!more || (ok = get_from(g, &p, pass)) || !wanted(g)) break;
            }
            const uint32_t from = library_served_by(id);
            const char *name = from && from <= LIB_DECKS && !(s_there >> (from - 1) & 1) ? s_dev[from - 1] : NULL;
            const bool woken = !ok && !round && wanted(g) && library_elsewhere(id) == LIB_NONE && (napped || (name && s_said >> (from - 1) & 1) || (name && near_there(name) && near_wake(name, WAKE_USUAL, 10, wanted, g)));
            if (ok || round || !wanted(g) || (!woken && !s_n && esp_timer_get_time() - s_looked < FRESH_MS * 1000ll)) break;      /* nobody is there: that was looked up just now */
            const uint32_t by = from;
            if (woken) {                     /* it has to join the Wi-Fi first, and be found there. Or it has just come */
                ESP_LOGI(TAG, "waiting for %s", by && by <= LIB_DECKS ? s_dev[by - 1] : "?");
                const int64_t until = esp_timer_get_time() + WAKE_MS * 1000ll;
                for (int i = 0; !(by && by <= LIB_DECKS && s_there >> (by - 1) & 1) && wanted(g) && esp_timer_get_time() < until; i++) {
                    if (i % 40 == 0) group_now();
                    vTaskDelay(pdMS_TO_TICKS(100));
                }
                continue;
            }
            group_now();                     /* a phone that slept has another port now */
            const int64_t until = esp_timer_get_time() + FRESH_MS * 1000ll;
            while (s_looks == looks && wanted(g) && esp_timer_get_time() < until) vTaskDelay(pdMS_TO_TICKS(100));
            if (s_looks == looks) break;
        }
    }
    const bool still = g && wanted(g);
    char path[DECKS_PATH] = "", to[DECKS_PATH];
    snprintf(to, sizeof to, DIR_LENT "/%s", track);
    ok = ok && put_there(g, t->format, to, path);
    if (!ok) remove(DIR_LENT "/.part");
    lock();
    if (ok || still) slot(track, ok ? DECKS_HERE : DECKS_GONE, ok ? path : "");
    unlock();
    ESP_LOGI(TAG, "%s: %s", track, ok ? "here" : still ? "nobody has it now" : "not wanted any more");
    free(t);
    heap_caps_free(g);
    return ok;
}

bool decks_heard(const char *name, bool here)
{
    for (int i = 0; name[0] && i < LIB_DECKS; i++) {
        const uint32_t bit = 1u << i;
        if (strcmp(s_dev[i], name)) continue;
        if (here) return !(atomic_fetch_or(&s_said, bit) & bit) && !(s_there & bit);
        s_left |= bit;
        const uint32_t was = atomic_fetch_and(&s_there, ~bit) | atomic_fetch_and(&s_said, ~bit);
        if (!(was & bit)) return false;
        s_news = true;
        return true;
    }
    return false;
}
void decks_asking(void) { s_left = 0; s_said_then = s_said; }
bool decks_doubt(void)  { return s_doubt; }
uint32_t decks_there(void) { return s_there; }
bool     decks_here(uint32_t id)
{
    const uint32_t by = library_served_by(id);
    return by && by <= LIB_DECKS && s_there >> (by - 1) & 1;
}
bool decks_borrow(uint32_t id, const char *to, char path[DECKS_PATH], bool (*on)(void *arg), void *arg)
{
    if (!s_lock || !decks_here(id)) return false;
    get_t *g = heap_caps_calloc(1, sizeof *g, MALLOC_CAP_SPIRAM);
    lib_track_t *t = malloc(sizeof *t);
    const char *name = s_dev[library_served_by(id) - 1];
    uint64_t all, left;
    bool ok = false;
    if (g && t && library_get(id, t) && library_track(id, g->track) && snprintf(g->part, sizeof g->part, "%s.part", to) < (int)sizeof g->part
        && !(board_sd_space(&all, &left) && left < t->size + ROOM_MIN)) {
        group_peer_t p = { 0 };
        char pass[OWN_PASS];
        lock();
        for (int i = 0; i < s_n; i++) if (!strcmp(s_peer[i].name, name)) p = s_peer[i];
        memcpy(pass, s_pass, sizeof pass);
        unlock();
        g->on = on;
        g->arg = arg;
        ok = p.music && get_from(g, &p, pass) && put_there(g, t->format, to, path);
        if (!ok) remove(g->part);
    }
    free(t);
    heap_caps_free(g);
    return ok;
}

static void task(void *arg)
{
    (void)arg;
    mkdir(DIR_LENT, 0775);
    for (bool any = true; any;) {            /* of the last time. One at a time: a folder that changes while it is read may leave some out */
        DIR *d = opendir(DIR_LENT);
        if (!d) break;
        char p[DECKS_PATH + 256] = "";
        for (struct dirent *e; !p[0] && (e = readdir(d));) if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) snprintf(p, sizeof p, DIR_LENT "/%s", e->d_name);
        closedir(d);
        any = p[0] && remove(p) == 0;
    }
    for (;;) {
        char track[SONG_ID_TEXT] = "";
        lock();
        for (int w = 0; w < 2 && !track[0]; w++) {
            bool done = !s_want[w][0];
            for (int i = 0; i < KEEP; i++) done |= !strcmp(s_have[i].track, s_want[w]) && s_have[i].state != DECKS_COMING;
            if (!done) snprintf(track, sizeof track, "%s", s_want[w]);
        }
        unlock();
        if (track[0]) fetch_song(track); else ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    }
}

void decks_want(uint32_t now, uint32_t next)
{
    if (!s_lock) return;                     /* no group so far: nothing is lent */
    char t[2][SONG_ID_TEXT] = { "", "" };
    if (now != LIB_NONE && library_lent(now)) library_track(now, t[0]);
    if (next != LIB_NONE && library_lent(next)) library_track(next, t[1]);
    lock();
    memcpy(s_want, t, sizeof s_want);
    for (int w = 0; w < 2; w++) for (int i = 0; t[w][0] && i < KEEP; i++) if (!strcmp(s_have[i].track, t[w])) {
        if (s_have[i].state == DECKS_GONE) s_have[i].state = DECKS_COMING;
        s_have[i].used = ++s_used;
    }
    unlock();
    if (!t[0][0] && !t[1][0]) return;
    if (!s_task) {
        TaskHandle_t h = NULL;
        if (xTaskCreatePinnedToCoreWithCaps(task, "decks", STACK, NULL, 3, &h, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS) s_task = h;
    }
    if (s_task) xTaskNotifyGive(s_task);
}

decks_song_t decks_song(uint32_t id, char path[DECKS_PATH])
{
    char track[SONG_ID_TEXT];
    decks_song_t is = DECKS_COMING;
    if (!s_lock || !s_task || !library_track(id, track)) return DECKS_GONE;
    lock();
    for (int i = 0; i < KEEP; i++) if (!strcmp(s_have[i].track, track)) { is = s_have[i].state; if (is == DECKS_HERE) snprintf(path, DECKS_PATH, "%s", s_have[i].path); }
    unlock();
    return is;
}
