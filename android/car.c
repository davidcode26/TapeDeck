/* The library for Android Auto and for Google's assistant (java/tapedeck/Car.java): what there is to choose from, playing it by what was tapped or
 * said, and its covers. Only what can be played now is shown: on the road, the songs that only the Mac at home has are left out.
 * One question at a time: Car.java asks them one after another, on a thread of its own. */
#include "android.h"
#include "mac.h"
#include "app/app_events.h"
#include "app/app_state.h"
#include "lib/cover.h"
#include "lib/library.h"
#include "lib/search.h"
#include "radio/directory.h"
#include "server/decks.h"
#include "esp_log.h"
#include "esp_timer.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static const char TAG[] = "car";
#define MANY 300                                        /* more artists or albums than that: by their letter first. Android Auto has an A-Z button of its own */

static bool playable(uint32_t id) { return !library_served(id) || (library_lent(id) && decks_reach(id)); }

/* ---- a shelf with only the playable songs: some of its items may have none left ---- */
static bool shelf(lib_by_t by, lib_shelf_t *s)
{
    if (!library_shelf_shown(by, s)) return false;
    for (uint32_t i = 0; i < s->ng; i++) {
        uint32_t *ids = s->ids + s->g[i].first, n = 0;
        for (uint32_t k = 0; k < s->g[i].count; k++) if (playable(ids[k])) ids[n++] = ids[k];
        s->g[i].count = n;
    }
    return true;
}

/* ---- a list: a line for each thing, "b or p <tab> id <tab> title <tab> what is below it <tab> a song whose cover it has" ----
 * b: it opens, p: it plays. The ids: the tabs artists, albums, genres, radio; with /A what is under that letter; a:name an artist, l:path the
 * album of that song, g:name a genre, s:path a song, r:name a station; A:name all songs of that artist */
typedef struct { char *s; size_t n, cap; bool full; } list_t;
static void put(list_t *l, const char *s, char end)
{
    const size_t k = strlen(s);
    if (l->n + k + 2 > l->cap) {
        const size_t cap = (l->cap + k) * 2 + 4096;
        char *t = l->full ? NULL : realloc(l->s, cap);
        if (!t) { l->full = true; return; }
        l->s = t;
        l->cap = cap;
    }
    for (size_t i = 0; i < k; i++) l->s[l->n++] = s[i] == '\t' || s[i] == '\n' ? ' ' : s[i];
    l->s[l->n++] = end;
}
static void row(list_t *l, char how, const char *kind, const char *id, const char *title, const char *below, uint32_t cover)
{
    char a[LIB_PATH_MAX + 16];
    const char h[2] = { how, 0 };
    snprintf(a, sizeof a, "%s%s", kind, id);
    put(l, h, '\t');
    put(l, a, '\t');
    put(l, title, '\t');
    put(l, below, '\t');
    put(l, cover == LIB_NONE ? "" : library_path(cover, a), '\n');
}
static void item(list_t *l, const lib_shelf_t *s, uint32_t i, const char *name)
{
    uint32_t n;
    const uint32_t *ids = library_shelf_songs(s, i, &n);
    char path[LIB_PATH_MAX], below[LIB_TITLE_MAX + 32];
    if (s->by == LIB_BY_ALBUM) { snprintf(below, sizeof below, "%s", library_text(ids[0], LIB_ARTIST)); row(l, 'p', "l:", library_path(ids[0], path), name, below, ids[0]); return; }
    snprintf(below, sizeof below, n == 1 ? "1 song" : "%u songs", (unsigned)n);
    if (s->by == LIB_BY_ARTIST) row(l, 'b', "a:", name, name, below, ids[0]); else row(l, 'p', "g:", name, name, below, ids[0]);
}
static void items(list_t *l, lib_by_t by, const char *tab, const char *letter)      /* letter: NULL: all, or the letters themselves if there are many */
{
    lib_shelf_t s;
    char name[LIB_TITLE_MAX], id[32];
    if (!shelf(by, &s)) return;
    uint32_t all = 0;
    for (uint32_t i = 0; i < s.ng; i++) all += s.g[i].count != 0;
    const bool letters = !letter && all > MANY && by != LIB_BY_GENRE;
    for (int c = letters || letter ? '@' : 'Z'; c <= 'Z'; c++) {       /* @: what comes before A, such as 2Pac */
        if (letter && *letter != c) continue;
        const uint32_t from = !(letters || letter) || c == '@' ? 0 : library_shelf_letter(&s, (char)c), to = c == 'Z' ? s.ng : library_shelf_letter(&s, (char)(c + 1));
        uint32_t n = 0;
        for (uint32_t i = from; i < to; i++) {
            if (!s.g[i].count || !*library_shelf_name(&s, i, name)) continue;
            n++;
            if (!letters) item(l, &s, i, name);
        }
        if (!letters || !n) continue;
        char title[8], below[32];
        snprintf(id, sizeof id, "%s/%c", tab, c);
        snprintf(title, sizeof title, "%c", c == '@' ? '#' : c);
        snprintf(below, sizeof below, "%u %.*s", (unsigned)n, (int)strlen(tab) - (n == 1), tab);      /* no cover: the letter is what one looks for */
        row(l, 'b', "", id, title, below, LIB_NONE);
    }
    library_shelf_free(&s);
}
/* The songs of an artist or a genre of this name, or of the album that this song is on; malloc'd */
static uint32_t songs_of(lib_by_t by, const char *name, uint32_t song, uint32_t **out)
{
    lib_shelf_t s;
    char is[LIB_TITLE_MAX];
    uint32_t n = 0;
    *out = NULL;
    if (!shelf(by, &s)) return 0;
    for (uint32_t i = 0; i < s.ng && !n; i++) {
        uint32_t k;
        const uint32_t *ids = library_shelf_songs(&s, i, &k);
        bool it = false;
        if (name) it = k && !strcasecmp(library_shelf_name(&s, i, is), name); else for (uint32_t j = 0; j < k && !it; j++) it = ids[j] == song;
        if (it && (*out = malloc(k * sizeof *ids))) { memcpy(*out, ids, k * sizeof *ids); n = k; }
    }
    library_shelf_free(&s);
    return n;
}
static void stations(list_t *l)
{
    station_t *t = malloc(sizeof *t);
    for (int i = 0, n = saved_count(); t && i < n; i++) if (saved_get(i, t)) row(l, 'p', "r:", t->name, t->name, t->place, LIB_NONE);
    free(t);
}
static void artist(list_t *l, const char *name)
{
    uint32_t *ids, n = songs_of(LIB_BY_ARTIST, name, LIB_NONE, &ids);
    lib_shelf_t s;
    char is[LIB_TITLE_MAX], path[LIB_PATH_MAX];
    if (!n) return;
    snprintf(is, sizeof is, n == 1 ? "1 song" : "%u songs", (unsigned)n);
    row(l, 'p', "A:", name, "All songs", is, ids[0]);
    if (library_shelf(LIB_BY_ALBUM, ids, n, &s)) {
        for (uint32_t i = 0; i < s.ng; i++) {
            uint32_t k;
            const uint32_t *in = library_shelf_songs(&s, i, &k);
            if (!*library_shelf_name(&s, i, is)) continue;
            char below[32];
            snprintf(below, sizeof below, k == 1 ? "1 song" : "%u songs", (unsigned)k);
            row(l, 'p', "l:", library_path(in[0], path), is, below, in[0]);
        }
        library_shelf_free(&s);
    }
    free(ids);
}
static void list_of(list_t *l, const char *id)
{
    const char *letter = strchr(id, '/');
    if (!strncmp(id, "a:", 2)) artist(l, id + 2);
    else if (!strncmp(id, "artists", 7)) items(l, LIB_BY_ARTIST, "artists", letter ? letter + 1 : NULL);
    else if (!strncmp(id, "albums", 6)) items(l, LIB_BY_ALBUM, "albums", letter ? letter + 1 : NULL);
    else if (!strcmp(id, "genres")) items(l, LIB_BY_GENRE, "genres", NULL);
    else if (!strcmp(id, "radio")) stations(l);
}

/* ---- playing ---- */
#define GONE "Tape Deck can't play that right now."
static const char *play_ids(uint32_t *ids, uint32_t n)      /* takes them */
{
    td_list_req_t r = { .ids = ids, .n = n, .first = LIB_NONE, .shuffle = app_settings()->shuffle };
    if (!n || td_post(TD_EVT_UI_PLAY_LIST, &r, sizeof r) != ESP_OK) { free(ids); return GONE; }
    return NULL;
}
static const char *play_song(uint32_t id)
{
    return id == LIB_NONE || !playable(id) || td_post(TD_EVT_UI_PLAY_TRACK, &id, sizeof id) != ESP_OK ? GONE : NULL;
}
static const char *play_station(const char *name, bool part)
{
    station_t *t = malloc(sizeof *t);
    bool is = false;
    for (int i = 0, n = saved_count(); t && i < n && !is; i++) is = saved_get(i, t) && (part ? search_same(t->name, name) : !strcmp(t->name, name));
    if (is) is = td_post(TD_EVT_UI_TUNE, t, sizeof *t) == ESP_OK;
    free(t);
    return is ? NULL : GONE;
}
static const char *play(const char *id)
{
    uint32_t *ids, n;
    if (!*id || id[1] != ':') return GONE;
    switch (*id) {
    case 's': return play_song(library_find(id + 2));
    case 'r': return play_station(id + 2, false);
    case 'l': n = songs_of(LIB_BY_ALBUM, NULL, library_find(id + 2), &ids); return play_ids(ids, n);
    case 'g': n = songs_of(LIB_BY_GENRE, id + 2, LIB_NONE, &ids); return play_ids(ids, n);
    case 'a': case 'A': n = songs_of(LIB_BY_ARTIST, id + 2, LIB_NONE, &ids); return play_ids(ids, n);
    default: return GONE;
    }
}

/* What was said: a name that is just that comes before one that only has the words in it. by: only of this artist; "": anybody's. only: -1, or the kind */
#define HITS 200
static const char *play_named(const char *words, const char *by, int only)
{
    search_t s;
    search_hit_t *h = malloc(HITS * sizeof *h);
    char name[LIB_TITLE_MAX];
    if (!h || !search_open(&s)) { free(h); return GONE; }
    const uint32_t n = search_for(&s, words, h, HITS);
    uint32_t *best = NULL, many = 0;
    bool exact = false, song = false;
    for (uint32_t i = 0; i < n && !exact; i++) {
        uint32_t k, left = 0;
        const uint32_t *ids = library_shelf_songs(&s.shelf[h[i].kind], h[i].item, &k);
        const bool is = !strcasecmp(library_shelf_name(&s.shelf[h[i].kind], h[i].item, name), words);
        if (!k || (only >= 0 && (int)h[i].kind != only) || (best && !is) || (*by && !search_same(library_text(ids[0], LIB_ARTIST), by))) continue;
        uint32_t *t = malloc(k * sizeof *t);
        for (uint32_t j = 0; t && j < k; j++) if (playable(ids[j])) t[left++] = ids[j];
        if (!left) { free(t); continue; }
        free(best);
        best = t;
        many = left;
        exact = is;
        song = h[i].kind == SEARCH_SONG;
    }
    search_close(&s);
    free(h);
    if (!best) return GONE;
    if (!song) return play_ids(best, many);
    const uint32_t id = best[0];
    free(best);
    return play_song(id);
}
/* The assistant says what it has understood, title, album, artist, genre, and always the words */
static const char *play_said(const char *words, const char *title, const char *album, const char *artist_, const char *genre, char why[300])
{
    if (!*words && !*title && !*album && !*artist_ && !*genre) {      /* "play some music": on with what was heard last */
        if (app_state_get() != DECK_PLAYING) td_key(TD_KEY_PLAY, false);
        return NULL;
    }
    if (*title && !play_named(title, artist_, SEARCH_SONG)) return NULL;
    if (*album && !play_named(album, artist_, SEARCH_ALBUM)) return NULL;
    if (*artist_ && !*title && !*album && !play_named(artist_, "", SEARCH_ARTIST)) return NULL;
    if (*genre && !*title && !*album && !*artist_) {
        uint32_t *ids, n = songs_of(LIB_BY_GENRE, genre, LIB_NONE, &ids);
        if (!play_ids(ids, n)) return NULL;
    }
    if (*words) {
        if (!play_named(words, "", -1) || !play_station(words, true)) return NULL;
        const char *by = strcasestr(words, " by ");      /* "Blue by Joni Mitchell" */
        if (by && by > words) {
            char t[200];
            snprintf(t, sizeof t, "%.*s", (int)(by - words), words);
            if (!play_named(t, by + 4, -1)) return NULL;
        }
    }
    snprintf(why, 300, "Tape Deck can't find %.200s.", *words ? words : *title ? title : *album ? album : *artist_ ? artist_ : genre);
    return why;
}

/* ---- from Java ---- text goes as bytes: Java's own way to C knows no letters beyond 16 bits */
static char *text(JNIEnv *e, jbyteArray a)
{
    const jsize n = a ? (*e)->GetArrayLength(e, a) : 0;
    char *s = malloc((size_t)n + 1);
    if (!s) return NULL;
    if (n) (*e)->GetByteArrayRegion(e, a, 0, n, (jbyte *)s);
    s[n] = 0;
    return s;
}
static jbyteArray bytes(JNIEnv *e, const void *p, size_t n)
{
    jbyteArray a = p ? (*e)->NewByteArray(e, (jsize)n) : NULL;
    if (a) (*e)->SetByteArrayRegion(e, a, 0, (jsize)n, p);
    return a;
}
#define JAVA(ret, name) JNIEXPORT ret JNICALL Java_tapedeck_Car_##name
/* ---- songs or devices come or go ---- the car asks for its lists again then, and only then */
static jclass s_car;
static jmethodID s_news;
static void news(void *arg, esp_event_base_t b, int32_t id, void *data)
{
    (void)arg; (void)b; (void)data;
    JNIEnv *e = id == TD_EVT_GROUP || id == TD_EVT_LIBRARY_REBUILT || id == TD_EVT_LIBRARY_UPDATED ? and_java() : NULL;
    if (e) (*e)->CallStaticVoidMethod(e, s_car, s_news);
}
JAVA(void, watch)(JNIEnv *e, jclass c)                  /* once, when the deck is there */
{
    s_car = (*e)->NewGlobalRef(e, c);
    s_news = (*e)->GetStaticMethodID(e, c, "news", "()V");
    td_subscribe(ESP_EVENT_ANY_ID, news, NULL);
}
JAVA(jlong, mark)(JNIEnv *e, jclass c) { (void)e; (void)c; return (jlong)(library_mark() * 31 + decks_there() * 1009u + (unsigned)saved_count()); }     /* another number: other lists */
JAVA(jboolean, there)(JNIEnv *e, jclass c) { (void)e; (void)c; return mac_ready; }
JAVA(jbyteArray, list)(JNIEnv *e, jclass c, jbyteArray id)
{
    (void)c;
    char *s = text(e, id);
    list_t l = { 0 };
    const int64_t t0 = esp_timer_get_time();
    if (s && mac_ready) list_of(&l, s);
    ESP_LOGI(TAG, "a list: %u bytes after %u ms", (unsigned)l.n, (unsigned)((esp_timer_get_time() - t0) / 1000));
    jbyteArray a = bytes(e, l.s ? l.s : "", l.n);
    free(l.s);
    free(s);
    return a;
}
/* NULL: it is going to play; else why not */
JAVA(jbyteArray, play)(JNIEnv *e, jclass c, jbyteArray id)
{
    (void)c;
    char *s = text(e, id);
    const char *no = s && mac_ready ? play(s) : GONE;
    ESP_LOGI(TAG, "something was tapped: %s", no ? "it can't be played" : "plays");
    free(s);
    return bytes(e, no, no ? strlen(no) : 0);
}
JAVA(jbyteArray, said)(JNIEnv *e, jclass c, jobjectArray all)      /* words, title, album, artist, genre */
{
    (void)c;
    char *s[5], why[300];
    bool ok = mac_ready;
    for (int i = 0; i < 5; i++) { jbyteArray a = (*e)->GetObjectArrayElement(e, all, i); s[i] = text(e, a); ok &= s[i] != NULL; (*e)->DeleteLocalRef(e, a); }
    const int64_t t0 = esp_timer_get_time();
    const char *no = ok ? play_said(s[0], s[1], s[2], s[3], s[4], why) : GONE;
    ESP_LOGI(TAG, "something was said: %s, after %u ms", no ? "nothing found" : "plays", (unsigned)((esp_timer_get_time() - t0) / 1000));
    for (int i = 0; i < 5; i++) free(s[i]);
    return bytes(e, no, no ? strlen(no) : 0);
}
JAVA(jbyteArray, cover)(JNIEnv *e, jclass c, jbyteArray path)
{
    (void)c;
    char *s = text(e, path);
    const uint32_t id = s && mac_ready ? library_find(s) : LIB_NONE;
    lib_track_t *t = id == LIB_NONE ? NULL : malloc(sizeof *t);
    uint8_t *img = NULL;
    size_t n = 0;
    jbyteArray a = t && library_get(id, t) && cover_load(t, &img, &n) && img && n ? bytes(e, img, n) : NULL;
    free(img);
    free(t);
    free(s);
    return a;
}
