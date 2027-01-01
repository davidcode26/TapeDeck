#include "lib/finder.h"
#include "lib/names.h"
#include "audiofiles/media_read.h"
#include "lib/fits.h"
#include "lib/credits.h"
#include "lib/joint.h"
#include "lib/kept.h"
#include "lib/library.h"
#include "lib/search.h"
#include "lib/sounds.h"
#include "soundcategories/tags.h"
#include "soundcategories/clusters.h"
#include "soundcategories/says.h"
#include "songid/song_id.h"
#include "songparts/record.h"

#include <ctype.h>
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* On a board every list here goes to PSRAM, and to the chip's own memory only if PSRAM has no room. Most are one entry per song and a few
 * KB long; plain malloc would take those under 4 KB from the chip's own memory, which is the scarce one. free() takes either */
#if defined(ESP_PLATFORM) && !defined(TD_APP)
#include "esp_heap_caps.h"
#define malloc(n)     heap_caps_malloc_prefer((n), 2, MALLOC_CAP_SPIRAM, MALLOC_CAP_DEFAULT)
#define calloc(n, k)  heap_caps_calloc_prefer((n), (k), 2, MALLOC_CAP_SPIRAM, MALLOC_CAP_DEFAULT)
#define realloc(p, n) heap_caps_realloc_prefer((p), (n), 2, MALLOC_CAP_SPIRAM, MALLOC_CAP_DEFAULT)
#endif

#define COLS   10                                            /* terms that are kept, so that the next heading doesn't ask for them again */
#define SMALL  SOUND_SMALL                                            /* small clusters of an artist's sounds, at most */
#define VALUES 64                                            /* of one term */

static const struct { const char *name; bool heard; } KIND[FK_KINDS] = {
    [FK_ALBUM] = { "Album", 0 }, [FK_ARTIST] = { "Artist", 0 }, [FK_COPY] = { "Copy", 0 }, [FK_DECADE] = { "Decade", 1 }, [FK_FORMAT] = { "Format", 0 },
    [FK_GENRE] = { "Genre", 0 }, [FK_GROUP] = { "Group", 1 }, [FK_INSTRUMENT] = { "Instrument", 1 }, [FK_MOOD] = { "Mood", 1 }, [FK_ADDED] = { "Newest first", 0 }, [FK_PLAYS] = { "Order by plays", 0 }, [FK_PATH] = { "Path", 0 },
    [FK_SOUND] = { "Sound", 1 }, [FK_STYLE] = { "Style", 1 }, [FK_DECK] = { "Sync group", 0 }, [FK_TEMPO] = { "Tempo", 1 }, [FK_TITLE] = { "Track", 0 }, [FK_VOICE] = { "Voice", 1 }, [FK_YEAR] = { "Year", 0 },
    [FK_LIKE] = { "Like", 0 }, [FK_PART] = { "Part", 0 }, [FK_NEAR_ARTIST] = { "NearArtist", 0 }, [FK_NEAR_ALBUM] = { "NearAlbum", 0 },
};
static bool heard(int k)   { return KIND[k].heard; }
bool finder_by_sound(find_kind_t k) { return k < FK_KINDS && heard(k); }
static bool similar(int k) { return k >= FK_LIKE && k <= FK_NEAR_ALBUM; }

/* ---- terms ---- */
const char *finder_path(const char *path, const char *root) { return search_path_own(path, root); }
const char *finder_kind(find_kind_t k) { return k == FK_GROUP ? "Sound group" : k == FK_COPY ? "Duplicate" : k == FK_YEAR ? "Release year" : k >= FK_LIKE && k < FK_KINDS ? "Like" : k < FK_KINDS ? KIND[k].name : ""; }
bool finder_copy(find_term_t *to, const find_term_t *t)
{
    *to = *t;
    return !t->text || (to->text = strdup(t->text)) != NULL;
}
void finder_drop(find_term_t *t, int n) { for (int i = 0; i < n; i++) { free(t[i].text); t[i].text = NULL; } }
bool finder_same(const find_term_t *a, const find_term_t *b)
{
    return a->kind == b->kind && a->other == b->other && !a->text == !b->text && (!a->text || !strcmp(a->text, b->text));
}

/* the values of a term one after another: false: that was the last one */
static bool value(const char **p, char *out, size_t cap)
{
    if (!*p) return false;
    const char *end = strchr(*p, FIND_OR);
    const size_t n = end ? (size_t)(end - *p) : strlen(*p);
    snprintf(out, cap, "%.*s", (int)n, *p);
    *p = end ? end + 1 : NULL;
    return true;
}
/* "Sad/Lonely": Lonely | Sad */
static void value_name(int kind, const char *v, char *out, size_t cap)
{
    const char *s = strchr(v, '/');
    if (similar(kind) && kind <= FK_PART) {                  /* key, title, part */
        const char *t = strchr(v, FIND_BY), *e = t ? strchr(t + 1, FIND_BY) : NULL;
        snprintf(out, cap, "%.*s", t ? e ? (int)(e - t - 1) : (int)strlen(t + 1) : 0, t ? t + 1 : "");
    } else if (heard(kind) && kind != FK_GROUP && s) snprintf(out, cap, "%s | %.*s", s + 1, (int)(s - v), v);
    else if (kind == FK_DECK) names_of(v, out, cap);
    else if (FIND_TYPED(kind) || ((kind == FK_ARTIST || kind == FK_ALBUM) && FIND_IS_WORDS(v))) snprintf(out, cap, "\"%s\"", v + FIND_IS_WORDS(v));
    else snprintf(out, cap, "%.*s", (int)strcspn(v, (char[]){ FIND_BY, 0 }), v);
    if (!*out && cap > 8) strcpy(out, kind == FK_ALBUM ? "No album" : "No name");
}
/* a folder's value is its path behind a FIND_BY; with a / at the end: what is in no folder of that one */
static bool loose(const char *v) { const size_t n = strlen(v); return n && v[n - 1] == '/'; }
static bool in_folder(const char *own, const char *v)        /* own: folder_of. v: behind the FIND_BY */
{
    const size_t n = strlen(v);
    if (loose(v)) return strlen(own) == n - 1 && !strncmp(own, v, n - 1);
    return !n || (!strncmp(own, v, n) && (!own[n] || own[n] == '/'));
}
void finder_name(const find_term_t *t, char *out, size_t cap)
{
    if (FIND_IS_FOLDER(t)) {
        const char *z = strrchr(t->text, '/');
        snprintf(out, cap, "%s", loose(t->text + 1) ? "Not in a folder" : z ? z + 1 : t->text + 1);
        return;
    }
    if (!t->text) {
        if (FIND_ORDERS(t->kind)) { snprintf(out, cap, "%s", KIND[t->kind].name); return; }
        snprintf(out, cap, "By %s", finder_kind(t->kind));
        if (cap > 4) out[3] = (char)(out[3] | 0x20);
        return;
    }
    if (t->other) { snprintf(out, cap, "Other"); return; }
    char v[300], w[320];
    size_t at = (size_t)snprintf(out, cap, "%s", similar(t->kind) ? t->kind == FK_PART ? "Like part of " : "Like " : "");
    const char *p = t->text;
    for (int i = 0; at < cap && value(&p, v, sizeof v); i++) {
        value_name(t->kind, v, w, sizeof w);
        at += (size_t)snprintf(out + at, cap - at, "%s%s", i ? " or " : "", w);
    }
}

static const char *const FORMATS[] = { [MF_M4A] = "M4A", [MF_OPUS] = "Opus", [MF_MP3] = "MP3", [MF_WAV] = "WAV", [MF_FLAC] = "FLAC", [MF_SCAPE] = "Soundscape",
                                       [MF_ALAC] = "Apple Lossless", [MF_VORBIS] = "Ogg Vorbis", [MF_AIFF] = "AIFF", [MF_WMA] = "WMA" };
#define FORMAT_N ((int)(sizeof FORMATS / sizeof *FORMATS))

const char *finder_format(uint8_t format) { return format < FORMAT_N && FORMATS[format] ? FORMATS[format] : "Other"; }
static int tag_of(int kind, const char *v)
{
    char p[200];
    snprintf(p, sizeof p, "%s/%s", KIND[kind].name, v);
    return tags_find(p);
}
/* The device of this name as library_on has it, or 0 */
static uint32_t deck_of(const char *v)
{
    char name[LIB_DECK_NAME];
    for (uint32_t i = 0; i <= LIB_DECKS; i++) if (library_deck(i, name) && !strcmp(name, v)) return 1u << i;
    return 0;
}
/* the album of the songs that have none */
static bool no_album(const char *v) { return !*v || *v == FIND_BY; }
void finder_says(const find_term_t *t, char *out, size_t cap)
{
    *out = 0;
    if (t->kind == FK_ADDED) { snprintf(out, cap, "The songs that came last come first"); return; }
    if (t->kind == FK_PLAYS) { snprintf(out, cap, "The songs you play most come first"); return; }
    if (!t->text) {                                          /* what such a heading is */
        static const char *const IS[FK_CHOICES] = {
            [FK_ALBUM] = "Songs that came out together, in their order", [FK_ARTIST] = "Whoever made the music: a singer, a band, a DJ",
            [FK_COPY] = "Songs you have more than once, with their files", [FK_DECADE] = "The time a song sounds like, whatever year it is from",
            [FK_FORMAT] = "The kind of file a song is in", [FK_GENRE] = "The kind of music, as the song's file is labeled",
            [FK_GROUP] = "Songs that sound alike", [FK_INSTRUMENT] = "What you can hear being played", [FK_MOOD] = "The feeling that the music has", [FK_PATH] = "The folders that the files are in, as they are on the card",
            [FK_SOUND] = "What the music sounds like: warm, bright, noisy", [FK_STYLE] = "The kind of music, by how it sounds", [FK_DECK] = "The devices of your sync group, each with the songs it has",
            [FK_TEMPO] = "How fast the beat is", [FK_VOICE] = "Who sings, or that nobody does", [FK_YEAR] = "The year it came out, as the song's file is labeled" };
        snprintf(out, cap, "%s", t->kind < FK_CHOICES && IS[t->kind] ? IS[t->kind] : "");
        return;
    }
    char v[300], w[320], p[340];
    const char *s = t->text;
    if (t->kind == FK_ALBUM && no_album(s) && !t->other) { snprintf(out, cap, "Songs whose files don't say what album they are from"); return; }
    if (t->kind == FK_YEAR && t->other && strlen(t->text) > 100) { snprintf(out, cap, "%s", "Songs whose files don't say the year, or another one"); return; }
    if (t->other) {
        size_t at = (size_t)snprintf(out, cap, "%s", *t->text ? "Everything that is none of these: " : "Everything without one");
        for (int i = 0; *t->text && at < cap && value(&s, v, sizeof v); i++) {
            if (i == 9) { snprintf(out + at, cap - at, " and more"); break; }
            value_name(t->kind, v, w, sizeof w);
            at += (size_t)snprintf(out + at, cap - at, "%s%s", i ? ", " : "", w);
        }
        return;
    }
    const bool several = strchr(t->text, FIND_OR) != NULL;
    if (FIND_IS_FOLDER(t)) {                                 /* the folder it is in: its own name is there already */
        const char *z = strrchr(t->text, '/');
        if (!loose(t->text + 1) && z) snprintf(out, cap, "In %.*s", (int)(z - t->text - 1), t->text + 1);
        return;
    }
    switch (t->kind) {
    case FK_DECADE:      snprintf(out, cap, "Sounds like what was in the charts then, whatever year it is from"); return;
    case FK_GROUP:       snprintf(out, cap, "Songs that sound alike"); return;
    case FK_GENRE:       snprintf(out, cap, "Songs whose files are labeled so"); return;
    case FK_YEAR:        snprintf(out, cap, "Songs whose files say they came out then. On a collection that can be its own year"); return;
    case FK_DECK:        snprintf(out, cap, "%s", several ? "Songs that one of these devices has" : deck_of(t->text) == 1 ? "Songs that are on this device" : "Songs that are on that device"); return;
    case FK_TITLE:       snprintf(out, cap, "Tracks with this in their name"); return;
    case FK_PATH:        snprintf(out, cap, "Files with this in the name of a folder or their own"); return;
    case FK_FORMAT:
        if (several) return;
        snprintf(out, cap, "%s", !strcmp(t->text, "FLAC") || !strcmp(t->text, "Apple Lossless") ? "Compressed files that sound exactly like the original"
                               : !strcmp(t->text, "WAV") || !strcmp(t->text, "AIFF") ? "Uncompressed files, exactly like the original"
                               : !strcmp(t->text, "Soundscape") ? "Settings for the soundscapes, which are made while they play" : "Compressed files that leave out what is hard to hear");
        return;
    case FK_LIKE:        snprintf(out, cap, "Songs that sound like this one"); return;
    case FK_PART:        snprintf(out, cap, "Songs with a part that sounds like this one"); return;
    case FK_NEAR_ARTIST: case FK_NEAR_ALBUM: snprintf(out, cap, "Each of its styles finds its own matches"); return;
    default: break;
    }
    if (!heard(t->kind)) return;
    size_t at = 0;
    for (int i = 0; at < cap && value(&s, v, sizeof v); i++) {
        snprintf(p, sizeof p, "%s/%s", KIND[t->kind].name, v);
        value_name(t->kind, v, w, sizeof w);
        at += (size_t)(several ? snprintf(out + at, cap - at, "%s%s: %s", i ? "\n" : "", w, tags_says(p)) : snprintf(out + at, cap - at, "%s", tags_says(p)));
    }
}

/* ---- as text: Mood=Dreamy|Calm;Style=!Rock;Artist ---- */
static bool plain_byte(uint8_t c) { return c >= ' ' && c != '%' && c != ';' && c != '|' && c != '=' && c != 0x7f; }
bool finder_write(const find_term_t *t, int n, char *out, size_t cap)
{
    size_t at = 0;
    for (int i = 0; i < n; i++) {
        at += (size_t)snprintf(out + at, cap - at, "%s%s%s%s", i ? ";" : "", KIND[t[i].kind].name, t[i].text ? "=" : "", t[i].other ? "!" : "");
        if (at + 4 >= cap) return false;
        for (const char *p = t[i].text; p && *p; p++) {
            if (*p == FIND_OR) out[at++] = '|';
            else if (plain_byte((uint8_t)*p) && !(*p == '!' && p == t[i].text)) out[at++] = *p;
            else at += (size_t)snprintf(out + at, cap - at, "%%%02X", (uint8_t)*p);
            if (at + 4 >= cap) return false;
        }
        out[at] = 0;
    }
    return n > 0;
}
static int hex(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
int finder_read(const char *text, find_term_t out[FIND_TERMS])
{
    int n = 0;
    while (*text && n < FIND_TERMS) {
        const size_t len = strcspn(text, ";"), k = strcspn(text, "=;");
        find_term_t t = { .kind = FK_KINDS };
        for (int i = 0; i < FK_KINDS; i++) if (strlen(KIND[i].name) == k && !strncmp(KIND[i].name, text, k)) t.kind = (uint8_t)i;
        if (t.kind == FK_KINDS) break;                       /* a later version's: not to be shown as something else */
        if (k < len) {
            const char *p = text + k + 1, *end = text + len;
            if (p < end && *p == '!') { t.other = true; p++; }
            char *w = t.text = malloc((size_t)(end - p) + 1);
            if (!w) break;
            for (; p < end; p++) {
                if (*p == '%' && end - p > 2 && hex(p[1]) >= 0 && hex(p[2]) >= 0 && (hex(p[1]) || hex(p[2]))) { *w++ = (char)(hex(p[1]) << 4 | hex(p[2])); p += 2; }
                else *w++ = *p == '|' ? FIND_OR : *p;
            }
            *w = 0;
        } else if (t.kind >= FK_CHOICES) break;
        out[n++] = t;
        text += len;
        if (*text) text++;
    }
    if (!*text) return n;
    finder_drop(out, n);
    return 0;
}

/* ---- the library, as it is while the finder is open. A song goes by its place in the order of the artists ---- */
typedef struct {
    char     *key;                                           /* the term, as text */
    uint32_t  used;
    uint8_t  *in;
    uint16_t *like;                                          /* NULL: it says nothing about how well */
    /* of what sounds like something: the sounds it was compared with, and how near a part has to be; the order of the artists or albums */
    int8_t   *ask;
    int       asks;
    float     near;
    uint32_t *rank;
    int       rank_of;
} col_t;

typedef struct { const char *name; uint32_t hash, songs; } genre_t;
/* The lists have a number for each song, and there can be many songs: 3 bytes each, which is enough for 16 million */
typedef struct { uint8_t b[3]; } u24_t;
#define NONE24 0xffffffu                                     /* LIB_NONE there: all bytes 0xff */
static inline uint32_t get(const u24_t *a, uint32_t i) { const uint8_t *b = a[i].b; const uint32_t v = b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16; return v == NONE24 ? LIB_NONE : v; }
static inline void     set(u24_t *a, uint32_t i, uint32_t v) { uint8_t *b = a[i].b; b[0] = (uint8_t)v; b[1] = (uint8_t)(v >> 8); b[2] = (uint8_t)(v >> 16); }
static u24_t *list24(uint32_t n) { u24_t *a = malloc(((size_t)n + 1) * sizeof *a); if (a) memset(a, 0xff, ((size_t)n + 1) * sizeof *a); return a; }

typedef struct { union { const char *text; size_t at; }; uint32_t p; uint8_t sure; } credit_t;      /* whoever the title of the song at p may name (lib/credits) */
struct finder {
    char      root[200];
    uint32_t  n;                                             /* songs */
    u24_t    *id, *at;                                       /* place → id, id → place: those of the card and of other decks, up to `card`, then those of servers, from `served` */
    uint32_t  card, served, ats;
    u24_t    *by_song;                                       /* places in the order of their songs' keys: place_song */
    uint32_t *keys;                                          /* and the upper half of these: asking the library for them takes its lock each time */
    lib_group_t *artist; uint32_t artists; u24_t *artist_of;     /* runs of places; one for each artist line, "A feat. B" too */
    joint_t  *joint;                                         /* the artists who are in those lines */
    lib_group_t *album;  uint32_t albums; u24_t *album_of, *on_album;    /* runs of on_album: places */
    fits_look_t *fits;   u24_t *row; uint32_t rows, heard;     /* place → row */
    sounds_t *sounds;
    uint16_t *genre_of;  genre_t *genre; uint32_t genres;
    uint32_t *plays, *added;                                 /* added: as library_came has it; 0: nobody knows */
    uint8_t  *copies;
    char     *names; credit_t *named; uint32_t nnamed;        /* by name */
    uint32_t *same, *next, sames;                            /* albums of one name: the first by what is made of it, then the next one */
    col_t     col[COLS];
    uint32_t  clock;
    uint64_t  mark;                                          /* library_mark, when it was opened */
    uint64_t  stamp;                                         /* of best_get; 0: not worked out yet */
    uint32_t  made;                                          /* and which table of what fits this is */
    bool      old;
    bool    (*on)(void *ctx);
    void     *ctx;
};
uint32_t finder_songs_all(const finder_t *f) { return f->n; }
uint32_t finder_heard(const finder_t *f)     { return f->heard; }
bool     finder_old(const finder_t *f)       { return f->old; }
void     finder_on(finder_t *f, bool (*on)(void *), void *ctx) { f->on = on; f->ctx = ctx; }
static bool on(finder_t *f) { return !f->on || f->on(f->ctx); }

static void col_drop(col_t *c) { free(c->key); free(c->in); free(c->like); free(c->ask); free(c->rank); memset(c, 0, sizeof *c); }
void finder_close(finder_t *f)
{
    if (!f) return;
    for (int i = 0; i < COLS; i++) col_drop(&f->col[i]);
    fits_look_done(f->fits);
    sounds_look_done(f->sounds);
    joint_free(f->joint);
    free(f->id); free(f->at); free(f->by_song); free(f->keys); free(f->artist); free(f->artist_of); free(f->album); free(f->album_of); free(f->on_album); free(f->row);
    free(f->genre_of); free(f->genre); free(f->plays); free(f->added); free(f->copies); free(f->names); free(f->named); free(f->same); free(f->next);
    free(f);
}
bool finder_again(finder_t *f)
{
    if (!f || f->old || (!f->heard && fits_count()) || library_mark() != f->mark) return false;
    for (int i = 0; i < COLS; i++) col_drop(&f->col[i]);
    sounds_look_done(f->sounds);                             /* others' may have come */
    f->sounds = NULL;
    free(f->plays); free(f->added);
    f->plays = f->added = NULL;
    return true;
}
static uint32_t slot(const finder_t *f, uint32_t id)         /* in at. ats: none */
{
    if (id < f->card) return id;
    return id >= f->served && id - f->served < f->ats - f->card ? id - f->served + f->card : f->ats;
}
static uint32_t place(const finder_t *f, uint32_t id) { const uint32_t i = slot(f, id); return i < f->ats ? get(f->at, i) : LIB_NONE; }

typedef struct { uint32_t key, p; } keyed_t;
static int by_key(const void *pa, const void *pb) { const keyed_t *a = pa, *b = pb; return a->key != b->key ? (a->key < b->key ? -1 : 1) : a->p < b->p ? -1 : a->p > b->p; }
/* Where the song with this key stands. The library would look on the card for each; it is asked only if there are several files of it here */
static uint32_t place_song(finder_t *f, uint64_t song)
{
    if (!f->by_song) {
        keyed_t *k = malloc((f->n + 1) * sizeof *k);
        u24_t *l = k ? list24(f->n) : NULL;
        for (uint32_t i = 0; l && i < f->n; i++) k[i] = (keyed_t){ (uint32_t)(library_song_key(get(f->id, i)) >> 32), i };
        if (l) qsort(k, f->n, sizeof *k, by_key);
        for (uint32_t i = 0; l && i < f->n; i++) set(l, i, k[i].p);
        uint32_t *h = (uint32_t *)k;                         /* only they stay, in the first half of the same memory */
        for (uint32_t i = 0; l && i < f->n; i++) h[i] = k[i].key;
        if (l) { uint32_t *x = realloc(h, (f->n + 1) * sizeof *h); f->keys = x ? x : h; }
        else free(k);
        f->by_song = l;
    }
    uint32_t lo = 0, hi = f->by_song ? f->n : 0, one = LIB_NONE;
    #define KEY_AT(i) library_song_key(get(f->id, get(f->by_song, i)))
    while (lo < hi) { const uint32_t mid = (lo + hi) / 2; if (f->keys[mid] < song >> 32) lo = mid + 1; else hi = mid; }
    for (; f->by_song && lo < f->n; lo++) {
        if (f->keys[lo] != song >> 32) break;
        const uint64_t k = KEY_AT(lo);
        if (k != song) continue;
        if (one == LIB_NONE) { one = get(f->by_song, lo); continue; }
        const uint32_t id = library_of_song(song);           /* the best of them */
        return id == LIB_NONE ? LIB_NONE : place(f, id);
    }
    if (f->by_song) return one;
    const uint32_t id = library_of_song(song);               /* no memory for the list */
    return id == LIB_NONE ? LIB_NONE : place(f, id);
}

static u24_t *thin(uint32_t *ids, uint32_t n) { u24_t *l = list24(n); for (uint32_t i = 0; l && i < n; i++) set(l, i, ids[i]); free(ids); return l; }
finder_t *finder_open(const char *root)
{
    finder_t *f = calloc(1, sizeof *f);
    if (!f) return NULL;
    snprintf(f->root, sizeof f->root, "%s", root);
    f->mark = library_mark();                                /* first: what changes from here on makes another one */
    uint32_t *ids = (f->fits = fits_look()) ? fits_look_rows(f->fits, &f->rows) : NULL;      /* first: it takes the most for a moment */
    f->made = f->fits ? fits_look_made(f->fits) : 0;
    lib_shelf_t s = { 0 };
    bool ok = library_shelf_shown(LIB_BY_ARTIST, &s);
    if (ok) {
        f->n = s.n; f->artist = s.g; f->artists = s.ng;
        f->id = thin(s.ids, s.n);
        s = (lib_shelf_t){ 0 };
        ok = f->id && library_shelf_shown(LIB_BY_ALBUM, &s);
    }
    uint32_t last = 0;
    f->served = LIB_NONE;
    for (uint32_t i = 0; ok && i < f->n; i++) {
        const uint32_t id = get(f->id, i);
        if (id < LIB_SERVER_IDS) { if (id >= f->card) f->card = id + 1; continue; }
        if (id < f->served) f->served = id;
        if (id > last) last = id;
    }
    f->ats = f->card + (f->served == LIB_NONE ? 0 : last - f->served + 1);
    ok = ok && (f->at = list24(f->ats));
    for (uint32_t i = 0; ok && i < f->n; i++) set(f->at, slot(f, get(f->id, i)), i);
    if (ok) {                                                /* a song may have come or gone between the two shelves */
        f->album = s.g; f->albums = s.ng;
        s.g = NULL;
        uint32_t to = 0;
        for (uint32_t g = 0; g < f->albums; g++) {
            const lib_group_t was = f->album[g];
            f->album[g] = (lib_group_t){ to, 0 };
            for (uint32_t i = 0; i < was.count; i++) {
                const uint32_t p = place(f, s.ids[was.first + i]);
                if (p == LIB_NONE) continue;
                s.ids[to++] = p;
                f->album[g].count++;
            }
        }
        f->on_album = thin(s.ids, to);
        s.ids = NULL;
    }
    library_shelf_free(&s);
    ok = ok && f->on_album && (f->artist_of = list24(f->n)) && (f->album_of = list24(f->n)) && (f->row = list24(f->n)) && (ids || !f->rows);
    for (uint32_t g = 0; ok && g < f->artists; g++) for (uint32_t i = 0; i < f->artist[g].count; i++) set(f->artist_of, f->artist[g].first + i, g);
    for (uint32_t g = 0; ok && g < f->albums; g++) for (uint32_t i = 0; i < f->album[g].count; i++) set(f->album_of, get(f->on_album, f->album[g].first + i), g);
    for (uint32_t i = 0; ok && i < f->rows; i++) {           /* first the very files, then other files of the same song */
        const uint32_t p = ids[i] == LIB_NONE ? LIB_NONE : place(f, ids[i]);
        if (p != LIB_NONE) { set(f->row, p, i); ids[i] = LIB_NONE; }
    }
    for (uint32_t i = 0; ok && i < f->rows; i++) {
        const uint32_t p = ids[i] == LIB_NONE ? LIB_NONE : place_song(f, library_song_key(ids[i]));
        if (p != LIB_NONE && get(f->row, p) == LIB_NONE) set(f->row, p, i);
    }
    free(ids);
    for (uint32_t i = 0; ok && i < f->n; i++) f->heard += get(f->row, i) != LIB_NONE;
    if (ok) return f;
    finder_close(f);
    return NULL;
}

/* ---- names ---- */
static const char *artist_name(const finder_t *f, uint32_t g) { return library_text(get(f->id, f->artist[g].first), LIB_ARTIST); }
static const char *album_name(const finder_t *f, uint32_t g)  { return library_text(get(f->id, get(f->on_album, f->album[g].first)), LIB_ALBUM); }
/* whose an album is: who has most of its songs, "" if nobody has more than half */
static const char *album_by(const finder_t *f, uint32_t g)
{
    const lib_group_t *a = &f->album[g];
    uint32_t who = LIB_NONE, lead = 0, n = 0;
    for (uint32_t i = 0; i < a->count; i++) {                /* if anybody has the half, this one does */
        const uint32_t w = get(f->artist_of, get(f->on_album, a->first + i));
        if (!lead) who = w;
        lead += w == who ? 1 : -1;
    }
    for (uint32_t i = 0; i < a->count; i++) n += get(f->artist_of, get(f->on_album, a->first + i)) == who;
    return who != LIB_NONE && n * 2 > a->count ? artist_name(f, who) : "";
}
static const char *artist_line(void *f, uint32_t g) { return artist_name(f, g); }
static bool joints(finder_t *f)
{
    if (f->joint) return true;
    uint32_t *songs = malloc((f->artists + 1) * sizeof *songs);
    for (uint32_t g = 0; songs && g < f->artists; g++) songs[g] = f->artist[g].count;
    if (songs) f->joint = joint_split(artist_line, songs, f, f->artists);
    free(songs);
    return f->joint != NULL;
}
/* v: the line as it is, one of the artists in it, or some words of it. who: artist_who(f, v) */
static uint32_t artist_who(finder_t *f, const char *v) { return !FIND_IS_WORDS(v) && joints(f) ? joint_find(f->joint, v) : UINT32_MAX; }
static bool artist_is(const finder_t *f, uint32_t g, const char *v, uint32_t who)
{
    if (FIND_IS_WORDS(v)) return search_same(artist_name(f, g), v + 1);
    uint32_t n = 0;
    const uint32_t *a = who == UINT32_MAX ? NULL : joint_of(f->joint, g, &n);
    for (uint32_t i = 0; i < n; i++) if (a[i] == who) return true;
    return library_same_name(artist_name(f, g), v);
}
static bool album_is(const finder_t *f, uint32_t g, const char *v)
{
    if (!f->album[g].count) return false;
    const char *name = album_name(f, g), *by = strchr(v, FIND_BY);
    if (FIND_IS_WORDS(v)) return search_same(name, v + 1);
    const size_t n = by ? (size_t)(by - v) : strlen(v);
    return strlen(name) == n && !strncasecmp(name, v, n) && (!by || !n || library_same_name(album_by(f, g), by + 1));
}

/* The albums that a value may be, one after another: album_is says which are. Without going through all of them */
static uint32_t name_hash(const char *t, size_t n) { uint32_t h = 2166136261u; for (size_t i = 0; i < n; i++) h = (h ^ (uint8_t)tolower((uint8_t)t[i])) * 16777619u; return h; }
static bool album_names(finder_t *f)
{
    if (f->same) return true;
    uint32_t n = 256;
    while (n < f->albums) n *= 2;
    uint32_t *a = malloc(n * sizeof *a), *b = malloc((f->albums + 1) * sizeof *b);
    if (!a || !b) { free(a); free(b); return false; }
    memset(a, 0xff, n * sizeof *a);
    for (uint32_t g = f->albums; g--;) {
        if (!f->album[g].count) continue;
        const char *t = album_name(f, g);
        uint32_t *at = &a[name_hash(t, strlen(t)) & (n - 1)];
        b[g] = *at;
        *at = g;
    }
    f->same = a; f->next = b; f->sames = n;
    return true;
}
static uint32_t album_first(finder_t *f, const char *v)
{
    uint32_t g;
    if (FIND_IS_WORDS(v) || !album_names(f)) for (g = 0; g < f->albums && !album_is(f, g, v); g++) { }
    else for (g = f->same[name_hash(v, strcspn(v, (char[]){ FIND_BY, 0 })) & (f->sames - 1)]; g != LIB_NONE && !album_is(f, g, v); g = f->next[g]) { }
    return g >= f->albums ? LIB_NONE : g;
}
static uint32_t album_next(finder_t *f, uint32_t g, const char *v)
{
    if (FIND_IS_WORDS(v) || !f->same) for (g++; g < f->albums && !album_is(f, g, v); g++) { }
    else for (g = f->next[g]; g != LIB_NONE && !album_is(f, g, v); g = f->next[g]) { }
    return g >= f->albums ? LIB_NONE : g;
}

/* the genres, spelled this way or that: numbered by what is left of them without capitals and signs */
static bool genres(finder_t *f)
{
    if (f->genre_of) return true;
    uint16_t *of = calloc(f->n + 1, sizeof *of), *slot = calloc(65536, sizeof *slot);
    uint32_t cap = 0;
    bool ok = of && slot;
    const char *last = NULL;
    uint16_t was = 0;
    for (uint32_t i = 0; ok && i < f->n; i++) {              /* 0: it says none, or nothing by it */
        const char *g = library_text(get(f->id, i), LIB_GENRE);
        if (g == last) { of[i] = was; if (was) f->genre[was - 1].songs++; continue; }
        char t[100];
        text_plain(t, sizeof t, g);
        last = g; was = 0;
        if (!*t || !strcmp(t, "other") || !strcmp(t, "unknown") || !strcmp(t, "misc") || !strcmp(t, "genre")) continue;
        uint32_t h = 2166136261u;
        for (const char *c = t; *c; c++) h = (h ^ (uint8_t)*c) * 16777619u;
        uint32_t k = h & 65535;
        while (slot[k] && f->genre[slot[k] - 1].hash != h) k = (k + 1) & 65535;
        if (!slot[k]) {
            if (f->genres == 60000) continue;
            if (f->genres == cap) {
                genre_t *more = realloc(f->genre, (cap = cap ? cap * 2 : 64) * sizeof *more);
                if (!more) { ok = false; break; }
                f->genre = more;
            }
            f->genre[f->genres] = (genre_t){ g, h, 0 };
            slot[k] = (uint16_t)++f->genres;
        }
        was = of[i] = slot[k];
        f->genre[was - 1].songs++;
    }
    free(slot);
    if (ok) f->genre_of = of; else { free(of); free(f->genre); f->genre = NULL; f->genres = 0; }
    return ok;
}
static uint16_t genre_named(const finder_t *f, const char *v)
{
    char t[100];
    text_plain(t, sizeof t, v);
    uint32_t h = 2166136261u;
    for (const char *c = t; *c; c++) h = (h ^ (uint8_t)*c) * 16777619u;
    for (uint32_t i = 0; i < f->genres; i++) if (f->genre[i].hash == h) return (uint16_t)(i + 1);
    return 0;
}
static void plays(finder_t *f)
{
    lib_shelf_t s;
    if (f->plays || !(f->plays = calloc(f->n + 1, sizeof *f->plays)) || !library_shelf_shown(LIB_BY_PLAYS, &s)) return;
    lib_track_t *t = malloc(sizeof *t);
    for (uint32_t i = 0; t && i < s.n; i++) {
        const uint32_t p = place(f, s.ids[i]);
        if (p != LIB_NONE && library_get(s.ids[i], t)) f->plays[p] = t->plays;
    }
    free(t);
    library_shelf_free(&s);
}
static void added(finder_t *f)
{
    if (f->added || !(f->added = calloc(f->n + 1, sizeof *f->added))) return;
    uint64_t *file;
    uint32_t *at, m = library_came(&file, &at), *id = malloc((m + 1) * sizeof *id);
    if (id && m) library_of_files(file, m, id);
    for (uint32_t i = 0; id && i < m; i++) { const uint32_t p = id[i] == LIB_NONE ? LIB_NONE : place(f, id[i]); if (p != LIB_NONE) f->added[p] = at[i]; }
    free(id); free(file); free(at);
}
static void copies(finder_t *f)
{
    if (f->copies || !(f->copies = calloc(f->n + 1, 1))) return;
    library_reading(true);
    for (uint32_t i = 0; i < f->n; i++) {
        uint32_t *ids, n = library_files(get(f->id, i), &ids);
        free(ids);
        f->copies[i] = (uint8_t)(n > 255 ? 255 : n);
    }
    library_reading(false);
}

/* ---- one term: which songs, and how well ---- */
typedef struct { finder_t *f; col_t *c; bool best; } into_t;
static void take_tag(void *ctx, int k, const uint8_t *col)
{
    const into_t *t = ctx;
    (void)k;
    for (uint32_t i = 0; i < t->f->n; i++) {
        const uint32_t r = get(t->f->row, i);
        if (r == LIB_NONE) continue;
        const uint16_t like = (uint16_t)((col[r] & 0x7f) << 8);
        t->c->in[i] |= col[r] >> 7;
        if (like > t->c->like[i]) t->c->like[i] = like;      /* as good as what it fits best */
    }
}

/* ---- what sounds like something ---- */

typedef struct {
    finder_t *f;
    const sound_list_t *q;
    songparts_ask_t *ask;                                    /* q's sounds, ready to be compared */
    const int *of;                                           /* which large cluster each sound of q is in */
    int       k, looked;
    bool      whole;                                         /* the other way round too: what of q is in the song */
    float    *his;                                           /* a number a song and cluster: how near it is to that. -9: not known */
    const u24_t *group_of; uint32_t groups;
    float    *mine;                                          /* a number a group and sound of q: the nearest its songs have to it */
    float    *ghis, *glen;                                   /* and of the group, as his */
    struct one *one; uint32_t ones, room;                    /* without groups, in place of `his`: every song there is a sound of, also those not in the library */
    uint64_t  self;                                          /* without groups: the song it is about */
} scan_t;
/* p: its place in the library, LIB_NONE: it isn't there now */
typedef struct one { uint64_t song; float v; uint32_t p; } one_t;
static bool scan(void *ctx, uint64_t song, const uint8_t *rec)
{
    scan_t *s = ctx;
    if (++s->looked % 64 == 0 && !on(s->f)) return false;
    const uint32_t p = place_song(s->f, song);
    if (p == LIB_NONE && s->group_of) return true;
    const int parts = songparts_record_parts(rec), n = songparts_record_sounds(rec);
    if (!parts || !n) return true;
    float near[SMALL], back[SMALL], sum[SMALL] = { 0 }, all = 0;
    for (int i = 0; i < s->q->n; i++) back[i] = -9;
    const uint32_t g = s->group_of ? get(s->group_of, p) : LIB_NONE;
    for (int j = 0; j < n; j++) {
        const float len = songparts_record_secs(rec, j);
        for (int c = 0; c < s->k; c++) near[c] = -9;
        const int8_t *v = songparts_record_sound(rec, j);
        const int32_t own = songparts_sum(v);
        for (int i = 0; i < s->q->n; i++) {
            const float x = songparts_alike_ask(&s->ask[i], v, own);
            if (x > near[s->of[i]]) near[s->of[i]] = x;      /* fmaxf is a call into the C library: millions of them */
            if (x > back[i]) back[i] = x;
        }
        for (int c = 0; c < s->k; c++) sum[c] = s->whole ? sum[c] + near[c] * len : fmaxf(j ? sum[c] : -9, near[c]);
        all += len;
    }
    if (all <= 0) return true;
    float alone[SMALL], *his = s->group_of ? s->his + (size_t)p * (size_t)s->k : alone;
    for (int c = 0; c < s->k; c++) his[c] = s->whole ? sum[c] / all : sum[c];
    if (g != LIB_NONE) {
        for (int c = 0; c < s->k; c++) s->ghis[(size_t)g * (size_t)s->k + (size_t)c] += sum[c];
        s->glen[g] += all;
        for (int i = 0; i < s->q->n; i++) { float *m = &s->mine[(size_t)g * (size_t)s->q->n + (size_t)i]; if (back[i] > *m) *m = back[i]; }
    } else if (s->whole) {                                   /* one song and another: both ways count */
        float x = 0, len = 0;
        for (int i = 0; i < s->q->n; i++) { x += back[i] * s->q->s[i].len; len += s->q->s[i].len; }
        his[0] = (his[0] + x / len) / 2;
    }
    if (s->group_of) return true;
    if (s->ones == s->room) {
        one_t *o = realloc(s->one, (s->room = s->room * 2 + 1024) * sizeof *o);
        if (!o) return false;
        s->one = o;
    }
    s->one[s->ones++] = (one_t){ song, his[0], p };
    return true;
}

typedef struct { float v; uint32_t i; } rank_t;
static int larger_first(const void *a, const void *b) { const rank_t *x = a, *y = b; return x->v != y->v ? (x->v > y->v ? -1 : 1) : x->i < y->i ? -1 : x->i > y->i; }
static int smaller_first(const void *a, const void *b) { return larger_first(b, a) ? (((const rank_t *)a)->v != ((const rank_t *)b)->v ? (((const rank_t *)a)->v < ((const rank_t *)b)->v ? -1 : 1) : ((const rank_t *)a)->i < ((const rank_t *)b)->i ? -1 : 1) : 0; }

/* Every cluster has a list of its own, and these are mixed by their sizes: out is the best place among them. v: n times k numbers, -9: none */
static bool mix(const float *v, uint32_t n, int k, const float *size, float *out)
{
    rank_t *r = malloc((n + 1) * sizeof *r);
    if (!r) return false;
    for (uint32_t i = 0; i < n; i++) out[i] = INFINITY;
    for (int c = 0; c < k; c++) {
        uint32_t m = 0;
        for (uint32_t i = 0; i < n; i++) if (v[(size_t)i * (size_t)k + (size_t)c] > -8) r[m++] = (rank_t){ v[(size_t)i * (size_t)k + (size_t)c], i };
        qsort(r, m, sizeof *r, larger_first);
        for (uint32_t j = 0; j < m; j++) out[r[j].i] = fminf(out[r[j].i], ((float)j + .5f) / sqrtf(size[c]));
    }
    free(r);
    return true;
}

/* how many of n are enough like it to be shown */
static uint32_t enough_like(uint32_t n) { return n <= 400 ? n : n / 20 > 300 ? n / 20 : 300; }
/* from the places in the list to a column: r is in order, the best first */
static void in_order(finder_t *f, col_t *c, const rank_t *r, uint32_t m)
{
    const uint32_t few = enough_like(m);
    (void)f;
    for (uint32_t j = 0; j < few; j++) { c->in[r[j].i] = 1; c->like[r[j].i] = (uint16_t)(32512 - 26000ull * j / (few + 1)); }
}

/* A song's are kept in order, the nearest first, twice as many as are shown: then songs that come later only have to be put in between */
static int nearest_first(const void *a, const void *b) { const one_t *x = a, *y = b; return x->v != y->v ? (x->v > y->v ? -1 : 1) : x->p != y->p ? (x->p < y->p ? -1 : 1) : x->song < y->song ? -1 : x->song > y->song; }
static void to_column(col_t *c, const one_t *o, uint32_t n, uint32_t among, uint32_t self)
{
    const uint32_t few = enough_like(among);
    uint32_t j = 0;
    c->near = 9;
    for (uint32_t i = 0; i < n && j < few; i++) {
        if (o[i].p == LIB_NONE || o[i].p == self || c->in[o[i].p]) continue;
        c->in[o[i].p] = 1;
        c->like[o[i].p] = (uint16_t)(32512 - 26000ull * j++ / (few + 1));
        c->near = o[i].v;
    }
}

/* ---- and what was found, on the card: for the next time the finder is opened ---- */
/* Behind it: how far the sounds' files went, the sounds it was compared with, the songs, and the artists or albums by one song of each, both in order */
typedef struct { uint32_t form, model, songs, among, all, ends, asks, ones, groups; float near; } found_t;      /* among: of the library's; all: with those that aren't in it */
typedef struct { uint32_t song[2]; float v; } found_one_t;
#define FORM 1                                               /* another one for everything that changes what is found */
#define NEWS (4u << 20)                                      /* bytes of sounds that are looked through for a song's; if more came, it is done anew */
static void split(uint64_t k, uint32_t o[2]) { o[0] = (uint32_t)k; o[1] = (uint32_t)(k >> 32); }
static uint64_t joined(const uint32_t o[2]) { return o[0] | (uint64_t)o[1] << 32; }
static void found_name(char *out, size_t cap, int kind, const char *v)
{
    /* a song's title is in the term too, and may change */
    const char *t = strchr(v, FIND_BY), *no = t && kind == FK_PART ? strchr(t + 1, FIND_BY) : NULL;
    if (kind == FK_LIKE || kind == FK_PART) snprintf(out, cap, "%d %016" PRIx64 " %s", kind, library_song_now(strtoull(v, NULL, 16)), no ? no + 1 : "");
    else snprintf(out, cap, "%d %s", kind, v);
}
static bool found_path(const finder_t *f, char *p, size_t cap) { return snprintf(p, cap, "%s/Tables/alike.tbl", f->root) < (int)cap; }
/* o: the songs in order; g: the artists or albums by number, in order */
static void found_put(const finder_t *f, int kind, const char *v, found_t h, const sounds_end_t *e, const sound_t *ask, const one_t *o, const uint32_t *g)
{
    char path[240], name[KEPT_NAME + 1];
    if (strlen(v) > KEPT_NAME - 40 || !found_path(f, path, sizeof path)) return;
    found_name(name, sizeof name, kind, v);
    const size_t fix = sizeof h + (size_t)h.ends * sizeof *e + (size_t)h.asks * sizeof *ask, most = fix < KEPT_DATA ? (KEPT_DATA - fix) / sizeof(found_one_t) : 0;
    if (h.ones > most) h.ones = (uint32_t)most;
    if (h.ones < enough_like(h.among)) return;
    const size_t left = (KEPT_DATA - fix - h.ones * sizeof(found_one_t)) / 8;
    if (h.groups > left) h.groups = (uint32_t)left;          /* those far behind have no order then */
    const size_t size = fix + h.ones * sizeof(found_one_t) + (size_t)h.groups * 8;
    uint8_t *d = calloc(1, size), *at = d;
    if (!d) return;
    h.form = FORM; h.model = TAG_MODEL; h.songs = f->n;
    memcpy(at, &h, sizeof h); at += sizeof h;
    memcpy(at, e, h.ends * sizeof *e); at += h.ends * sizeof *e;
    memcpy(at, ask, (size_t)h.asks * sizeof *ask); at += (size_t)h.asks * sizeof *ask;
    for (uint32_t i = 0; i < h.ones; i++, at += sizeof(found_one_t)) { found_one_t x = { .v = o[i].v }; split(o[i].song, x.song); memcpy(at, &x, sizeof x); }
    for (uint32_t i = 0; i < h.groups; i++, at += 8) {
        uint32_t x[2];
        split(library_song_key(get(f->id, kind == FK_NEAR_ARTIST ? f->artist[g[i]].first : get(f->on_album, f->album[g[i]].first))), x);
        memcpy(at, x, 8);
    }
    (void)kept_put(path, name, d, size);                     /* if not, it is looked for again next time */
    free(d);
}
static uint32_t apart(uint32_t a, uint32_t b) { return a > b ? a - b : b - a; }
static bool is_news(void *ctx, uint64_t song, const uint8_t *rec) { scan_t *s = ctx; return song != s->self && scan(ctx, song, rec); }
/* False: it has to be looked for. What came since is compared for a song's; an artist's or album's stays as it is until there is a fiftieth more or less */
static bool found_get(finder_t *f, int kind, const char *v, col_t *c)
{
    char path[240], name[KEPT_NAME + 1];
    if (strlen(v) > KEPT_NAME - 40 || !found_path(f, path, sizeof path)) return false;
    found_name(name, sizeof name, kind, v);
    size_t size;
    uint8_t *d = kept_get(path, name, &size);
    found_t h;
    if (!d || size < sizeof h) { free(d); return false; }
    memcpy(&h, d, sizeof h);
    const bool group = kind == FK_NEAR_ARTIST || kind == FK_NEAR_ALBUM;
    bool ok = h.form == FORM && h.model == TAG_MODEL && h.ends <= SOUNDS_DEVICES && h.asks && h.asks <= SMALL && h.ones <= KEPT_DATA && h.groups <= KEPT_DATA
        && size == sizeof h + h.ends * sizeof(sounds_end_t) + h.asks * sizeof(sound_t) + h.ones * sizeof(found_one_t) + h.groups * 8;
    sounds_end_t e[SOUNDS_DEVICES];
    int ends = (int)h.ends;
    const uint8_t *at = d + sizeof h;
    uint64_t all = 0;
    if (ok) { memcpy(e, at, h.ends * sizeof *e); at += h.ends * sizeof *e; }
    for (int i = 0; ok && i < ends; i++) all += e[i].end;
    sound_list_t q = { 0 };
    scan_t s = { .f = f, .k = 1, .whole = kind != FK_PART, .self = group ? 0 : library_song_now(strtoull(v, NULL, 16)) };
    if (ok) {
        s.room = h.ones + 64;
        q.n = (int)h.asks;
        ok = (s.one = malloc(s.room * sizeof *s.one)) != NULL && (q.s = malloc(h.asks * sizeof *q.s)) != NULL;
        if (ok) memcpy(q.s, at, h.asks * sizeof *q.s);
        at += h.asks * sizeof *q.s;
    }
    for (uint32_t i = 0; ok && i < h.ones; i++, at += sizeof(found_one_t)) {
        found_one_t x;
        memcpy(&x, at, sizeof x);
        const uint64_t song = library_song_now(joined(x.song));
        s.one[s.ones++] = (one_t){ song, x.v, place_song(f, song) };
    }
    if (ok && group) {
        ok = apart(f->n, h.songs) <= h.songs / 50 && sounds_since(f->root, e, &ends, all / 50, TAG_MODEL, NULL, NULL);
        const u24_t *of = kind == FK_NEAR_ARTIST ? f->artist_of : f->album_of;
        const uint32_t groups = kind == FK_NEAR_ARTIST ? f->artists : f->albums;
        uint32_t *rank = ok ? malloc((groups + 1) * sizeof *rank) : NULL;
        ok = rank != NULL;
        for (uint32_t i = 0; ok && i < groups; i++) rank[i] = LIB_NONE;
        for (uint32_t i = 0; ok && i < h.groups; i++, at += 8) {
            uint32_t x[2];
            memcpy(x, at, 8);
            const uint32_t p = place_song(f, library_song_now(joined(x))), g = p == LIB_NONE ? LIB_NONE : get(of, p);
            if (g != LIB_NONE && rank[g] == LIB_NONE) rank[g] = i;
        }
        if (ok) {
            to_column(c, s.one, s.ones, h.among, LIB_NONE);
            c->near = h.near;
            free(c->rank);
            c->rank = rank;
            c->rank_of = kind == FK_NEAR_ARTIST ? FK_ARTIST : FK_ALBUM;
        }
    } else if (ok) {
        const uint32_t were = s.ones, self = kind == FK_LIKE ? place_song(f, s.self) : LIB_NONE;
        const float last = were ? s.one[were - 1].v : -9;
        const bool whole = h.ones == h.all;
        int of[SMALL] = { 0 };
        uint32_t there = 0;
        s.q = &q; s.of = of;
        ok = (s.ask = aligned_alloc(16, h.asks * sizeof *s.ask)) != NULL;
        for (uint32_t i = 0; ok && i < h.asks; i++) songparts_ask(&s.ask[i], q.s[i].v);
        ok = ok && sounds_since(f->root, e, &ends, NEWS, TAG_MODEL, is_news, &s);
        free(s.ask);
        for (uint32_t i = were; ok && i < s.ones; i++) {     /* one that was listened to again counts as it is now */
            bool again = false;
            for (uint32_t k = 0; k < i; k++) if (s.one[k].song == s.one[i].song) { s.one[k].v = -99; again = true; }
            if (!again) { h.all++; h.among += s.one[i].p != LIB_NONE && s.one[i].p != self; }
            if (!whole && s.one[i].v < last) s.one[i].v = -99;      /* others were as near, and weren't kept */
        }
        if (ok && s.ones > were) {
            qsort(s.one, s.ones, sizeof *s.one, nearest_first);
            while (s.ones && s.one[s.ones - 1].v < -50) s.ones--;
            h.ones = s.ones;
            h.ends = (uint32_t)ends;
            found_put(f, kind, v, h, e, q.s, s.one, NULL);
        }
        for (uint32_t i = 0; ok && i < s.ones; i++) there += s.one[i].p != LIB_NONE && s.one[i].p != self;
        ok = ok && there >= enough_like(h.among) / 4 * 3;    /* too many of them are gone from the library */
        if (ok) to_column(c, s.one, s.ones, h.among, self);
    }
    if (ok) {
        free(c->ask);
        c->asks = 0;
        if ((c->ask = malloc((size_t)q.n * SONGPARTS_SOUND))) for (; c->asks < q.n; c->asks++) memcpy(c->ask + c->asks * SONGPARTS_SOUND, q.s[c->asks].v, SONGPARTS_SOUND);
    }
    free(q.s);
    free(s.one);
    free(d);
    return ok;
}

static bool one_more(void *ctx, uint64_t song, const uint8_t *rec) { (void)song; return sound_list_add(ctx, rec, -1); }
static bool like(finder_t *f, int kind, const char *v, col_t *c)
{
    if (found_get(f, kind, v, c)) return true;
    sound_list_t q = { 0 };
    int of[SMALL] = { 0 }, k = 1;
    float size[SMALL] = { 0 }, all = 0;
    uint8_t *self = calloc(f->n + 1, 1);                     /* what it is itself isn't like it */
    bool ok = self != NULL;
    if (ok && !f->sounds) ok = (f->sounds = sounds_look(f->root)) != NULL;
    const u24_t *group_of = NULL;
    uint32_t groups = 0;
    if (ok && (kind == FK_LIKE || kind == FK_PART)) {
        const uint64_t key = library_song_now(strtoull(v, NULL, 16));
        const char *t = strchr(v, FIND_BY), *no = t ? strchr(t + 1, FIND_BY) : NULL;
        uint8_t *rec = sounds_look_get(f->sounds, key, TAG_MODEL);
        const uint32_t p = place_song(f, key);
        if (p != LIB_NONE && kind == FK_LIKE) self[p] = 1;
        ok = !rec || sound_list_add(&q, rec, kind == FK_PART && no ? atoi(no + 1) : -1);
        free(rec);
        if (q.n > SMALL) q.n = SMALL;
    } else if (ok) {
        const bool who = kind == FK_NEAR_ARTIST;
        group_of = who ? f->artist_of : f->album_of;
        groups = who ? f->artists : f->albums;
        const uint32_t is = who ? artist_who(f, v) : 0;
        for (uint32_t g = 0; ok && g < groups; g++) {
            if (!(who ? artist_is(f, g, v, is) : album_is(f, g, v))) continue;
            const lib_group_t *a = who ? &f->artist[g] : &f->album[g];
            uint64_t key[32];
            for (uint32_t i = 0, n; ok && i < a->count; i += n) {
                for (n = 0; n < 32 && i + n < a->count; n++) {
                    const uint32_t p = who ? a->first + i + n : get(f->on_album, a->first + i + n);
                    self[p] = 1;
                    key[n] = library_song_key(get(f->id, p));
                }
                ok = sounds_look_some(f->sounds, key, n, TAG_MODEL, one_more, &q) && (n < 32 || on(f));
            }
        }
        if (ok && q.n) ok = (k = sound_clusters(&q, of)) > 0;
    }
    if (!ok || !q.n) { free(q.s); free(self); return ok; }
    for (int i = 0; i < q.n; i++) { size[of[i]] += q.s[i].len; all += q.s[i].len; }
    for (int i = 0; i < k; i++) size[i] /= all;
    const size_t K = (size_t)k;
    scan_t s = { .f = f, .q = &q, .of = of, .k = k, .whole = kind != FK_PART, .group_of = group_of, .groups = groups };
    s.his = group_of ? malloc((f->n + 1) * K * sizeof *s.his) : NULL;
    rank_t *r = malloc((f->n + 1) * sizeof *r);
    float *song_rank = malloc((f->n + 1) * sizeof *song_rank), *gplace = NULL;
    s.ask = aligned_alloc(16, (size_t)q.n * sizeof *s.ask);
    ok = (s.his || !group_of) && r && song_rank && s.ask;
    for (int i = 0; ok && i < q.n; i++) songparts_ask(&s.ask[i], q.s[i].v);
    if (group_of) {
        s.mine = malloc((groups + 1) * (size_t)q.n * sizeof *s.mine);
        s.ghis = calloc((groups + 1) * K, sizeof *s.ghis);
        s.glen = calloc(groups + 1, sizeof *s.glen);
        gplace = malloc((groups + 1) * sizeof *gplace);
        ok = ok && s.mine && s.ghis && s.glen && gplace;
        for (size_t i = 0; ok && i < (groups + 1) * (size_t)q.n; i++) s.mine[i] = -9;
    }
    for (size_t i = 0; ok && group_of && i < (f->n + 1) * K; i++) s.his[i] = -9;
    ok = ok && sounds_look_each(f->sounds, TAG_MODEL, scan, &s);
    uint32_t m = 0;
    if (ok && !group_of) {
        for (uint32_t i = 0; i < s.ones; i++) m += s.one[i].p != LIB_NONE && !self[s.one[i].p];
        if (s.ones) qsort(s.one, s.ones, sizeof *s.one, nearest_first);
        uint32_t own = LIB_NONE;
        for (uint32_t i = 0; i < f->n && own == LIB_NONE; i++) if (self[i]) own = i;
        to_column(c, s.one, s.ones, m, own);
        const uint32_t some = 2 * enough_like(m);
        sounds_end_t e[SOUNDS_DEVICES];
        const int ends = sounds_look_ends(f->sounds, e);
        if (m) found_put(f, kind, v, (found_t){ .among = m, .all = s.ones, .ends = (uint32_t)ends, .asks = (uint32_t)q.n, .ones = s.ones < some ? s.ones : some }, e, q.s, s.one, NULL);
    } else if (ok) {
        /* a group as a whole: how near its sounds are to the cluster, and how near it comes to each of the cluster's */
        for (uint32_t g = 0; g < groups; g++) for (int j = 0; j < k; j++) {
            float *x = &s.ghis[(size_t)g * K + (size_t)j], y = 0, len = 0;
            for (int i = 0; i < q.n; i++) if (of[i] == j) { y += s.mine[(size_t)g * (size_t)q.n + (size_t)i] * q.s[i].len; len += q.s[i].len; }
            *x = s.glen[g] > 0 ? *x / s.glen[g] + y / len : -9;
        }
        for (uint32_t i = 0; i < f->n; i++) if (self[i]) {
            for (int j = 0; j < k; j++) s.his[(size_t)i * K + (size_t)j] = -9;
            if (get(group_of, i) != LIB_NONE) for (int j = 0; j < k; j++) s.ghis[(size_t)get(group_of, i) * K + (size_t)j] = -9;
        }
        ok = mix(s.his, f->n, k, size, song_rank) && mix(s.ghis, groups, k, size, gplace);
        for (uint32_t i = 0; ok && i < f->n; i++) if (isfinite(song_rank[i]))
            r[m++] = (rank_t){ song_rank[i] / 40 + (get(group_of, i) != LIB_NONE && isfinite(gplace[get(group_of, i)]) ? gplace[get(group_of, i)] : 1e6f), i };
        qsort(r, m, sizeof *r, smaller_first);
        /* of one artist or album three at most among the first ones, for the others to be seen */
        uint8_t *per = ok ? calloc(groups + 1, 1) : NULL;
        rank_t *w = per ? malloc((m + 1) * sizeof *w) : NULL;
        if (w) {
            uint32_t to = 0;
            uint8_t *lead = calloc(m + 1, 1);
            for (uint32_t i = 0; lead && i < m && to < 60; i++) { const uint32_t g = get(group_of, r[i].i); if (g == LIB_NONE || per[g] < 3) { if (g != LIB_NONE) per[g]++; lead[i] = 1; w[to++] = r[i]; } }
            for (uint32_t i = 0; lead && i < m; i++) if (!lead[i]) w[to++] = r[i];
            if (lead) memcpy(r, w, m * sizeof *r);
            free(lead);
        }
        free(per); free(w);
        c->near = .5f;                                       /* a part that goes with one of its styles */
        if (ok) in_order(f, c, r, m);
        const uint32_t few = ok ? enough_like(m) : 0;
        one_t *o = ok && m ? malloc(few * sizeof *o) : NULL;      /* the songs, before r is used for the groups */
        for (uint32_t i = 0; o && i < few; i++) o[i] = (one_t){ library_song_key(get(f->id, r[i].i)), 0, r[i].i };
        if (ok && (c->rank = malloc((groups + 1) * sizeof *c->rank))) {
            uint32_t e = 0;
            for (uint32_t g = 0; g < groups; g++) { c->rank[g] = LIB_NONE; if (isfinite(gplace[g])) r[e++] = (rank_t){ gplace[g], g }; if (e == f->n) break; }
            qsort(r, e, sizeof *r, smaller_first);
            for (uint32_t i = 0; i < e; i++) c->rank[r[i].i] = i;
            c->rank_of = kind == FK_NEAR_ARTIST ? FK_ARTIST : FK_ALBUM;
            uint32_t *g = o ? malloc((e + 1) * sizeof *g) : NULL;
            for (uint32_t i = 0; g && i < e; i++) g[i] = r[i].i;
            sounds_end_t to[SOUNDS_DEVICES];
            const int ends = sounds_look_ends(f->sounds, to);
            if (g) found_put(f, kind, v, (found_t){ .among = m, .all = m, .ends = (uint32_t)ends, .asks = (uint32_t)q.n, .ones = few, .groups = e, .near = c->near }, to, q.s, o, g);
            free(g);
        }
        free(o);
    }
    if (ok && (c->ask = malloc((size_t)q.n * SONGPARTS_SOUND))) {
        c->asks = q.n;
        for (int i = 0; i < q.n; i++) memcpy(c->ask + i * SONGPARTS_SOUND, q.s[i].v, SONGPARTS_SOUND);
    }
    free(s.one); free(s.his); free(s.ask); free(s.mine); free(s.ghis); free(s.glen); free(gplace); free(song_rank); free(r); free(q.s); free(self);
    return ok;
}

/* The songs whose titles name this artist, "Song (B Remix)". One that doesn't say it is a mix counts if another one of its album does */
typedef struct { finder_t *f; char *text; size_t len, cap; uint32_t n, ncap, p; uint8_t *seen; bool ok; } naming_t;
static void on_name(void *arg, const char *known, int sure)
{
    naming_t *g = arg;
    const size_t n = strlen(known) + 1;
    if (n < 2 || !g->ok) return;
    if (g->len + n > g->cap) { char *x = realloc(g->text, g->cap = g->cap * 2 + n + 4096); if (!x) { g->ok = false; return; } g->text = x; }
    if (g->n == g->ncap) { credit_t *x = realloc(g->f->named, (g->ncap = g->ncap * 2 + 512) * sizeof *x); if (!x) { g->ok = false; return; } g->f->named = x; }
    g->f->named[g->n++] = (credit_t){ { .at = g->len }, g->p, (uint8_t)sure };
    memcpy(g->text + g->len, known, n);
    g->len += n;
}
static void on_title(void *arg, uint32_t id, const char *title)
{
    naming_t *g = arg;
    if (!g->ok || (g->p = place(g->f, id)) == LIB_NONE) return;
    g->seen[g->p] = 1;
    credits_each(title, on_name, g);
}
static int by_name(const void *a, const void *b) { return strcmp(((const credit_t *)a)->text, ((const credit_t *)b)->text); }
static bool names(finder_t *f)                               /* all titles are read once for it */
{
    if (f->names) return true;
    naming_t g = { .f = f, .seen = calloc(f->n + 1, 1) };
    char title[LIB_TITLE_MAX];
    g.ok = g.seen != NULL;
    if (g.ok) library_titles(on_title, &g);
    library_reading(true);
    for (uint32_t i = 0; g.ok && i < f->n; i++) if (!g.seen[i]) { const uint32_t id = get(f->id, i); on_title(&g, id, library_title(id, title)); }
    library_reading(false);
    free(g.seen);
    if (!g.ok) { free(g.text); free(f->named); f->named = NULL; return false; }
    for (uint32_t i = 0; i < g.n; i++) f->named[i].text = g.text + f->named[i].at;
    if (g.n) qsort(f->named, g.n, sizeof *f->named, by_name);
    f->nnamed = g.n;
    f->names = g.text ? g.text : calloc(1, 1);
    return f->names != NULL;
}
/* The songs whose titles name this one, by place: 2 in `is`. And on an album where one surely does, those that perhaps do. list: where they are, `cap` of them; returns how many */
static uint32_t credits_in(finder_t *f, const char *name, uint8_t *is, uint32_t *list, uint32_t cap)
{
    char v[CREDIT];
    uint32_t lo = 0, hi = f->nnamed, m = 0, n = 0;
    if (!credits_known(name, v)) return 0;
    const size_t len = strlen(v);
    while (lo < hi) { const uint32_t mid = lo + (hi - lo) / 2; if (strcmp(f->named[mid].text, v) < 0) lo = mid + 1; else hi = mid; }
    for (uint32_t i = lo; i < f->nnamed && !strncmp(f->named[i].text, v, len); i++) {
        const credit_t *k = &f->named[i];
        if (!credits_begins(k->text, v, len) || (k->sure & CREDIT_WHOLE && k->text[len])) continue;
        if (!is[k->p]) { if (m == cap) break; list[m++] = k->p; }
        if ((k->sure & 3) > is[k->p]) is[k->p] = k->sure & 3;
    }
    for (uint32_t i = 0; i < m; i++) {
        if (is[list[i]] != 1) continue;
        const uint32_t g = get(f->album_of, list[i]);
        bool sure = false;
        for (uint32_t k = 0; g != LIB_NONE && !sure && k < f->album[g].count; k++) sure = is[get(f->on_album, f->album[g].first + k)] == 2;
        if (sure) is[list[i]] = 3;
    }
    for (uint32_t i = 0; i < m; i++) { const uint32_t p = list[i]; if (is[p] > 1) list[n++] = p; is[p] = 0; }
    return n;
}
static bool credited(finder_t *f, const char *name, uint8_t *in)
{
    uint8_t *is = calloc(f->n + 1, 1);
    uint32_t *list = malloc((f->n + 1) * sizeof *list);
    const bool ok = is && list && names(f);
    const uint32_t n = ok ? credits_in(f, name, is, list, f->n) : 0;
    for (uint32_t i = 0; i < n; i++) in[list[i]] = 1;
    free(is);
    free(list);
    return ok;
}
/* All titles, or all paths, are read as they stand in their tables, from first to last: asking for each song's by itself reads a piece of a table
 * for nearly every song. Those the tables don't have yet are few, and are asked for after that */
typedef struct { finder_t *f; col_t *c; const char *v; bool in; uint8_t *seen; } all_t;
static bool seen_at(const all_t *a, uint32_t p) { return a->seen[p / 8] >> p % 8 & 1; }
static uint32_t all_at(all_t *a, uint32_t id)
{
    const uint32_t p = place(a->f, id);
    if (p == LIB_NONE || p >= a->f->n) return LIB_NONE;
    a->seen[p / 8] |= (uint8_t)(1 << p % 8);
    return p;
}
static void all_title(void *arg, uint32_t id, const char *title) { all_t *a = arg; const uint32_t p = all_at(a, id); if (p != LIB_NONE) a->c->in[p] |= search_same(title, a->v); }
static void all_path(void *arg, uint32_t id, const char *path)
{
    all_t *a = arg;
    const uint32_t p = all_at(a, id);
    if (p != LIB_NONE) a->c->in[p] |= search_path(search_path_own(path, a->f->root), a->v, a->in) != 0;
}
/* The folder a song is in, as finder_path has it: "Compilations/Summer"; "" for the library's own */
static const char *folder_of(const finder_t *f, uint32_t p)
{
    const char *d = library_text(get(f->id, p), LIB_FOLDER), *z = strrchr(f->root, '/');
    const size_t all = strlen(f->root), top = z ? (size_t)(z - f->root) : 0;
    if ((!strncmp(d, f->root, all) && !strcmp(d + all, "/Library")) || (!strncmp(d, f->root, top) && !d[top])) return "";
    return search_path_own(d, f->root);
}
static bool fill(finder_t *f, const find_term_t *t, col_t *c)
{
    char v[LIB_PATH_MAX + 2];
    const char *p = t->text;
    const bool sound = heard(t->kind);
    if (!(c->in = calloc(f->n + 1, 1))) return false;
    if ((sound || similar(t->kind)) && !t->other && !(c->like = calloc(f->n + 1, sizeof *c->like))) return false;
    if (sound) {
        int tag[VALUES], n = 0;
        while (n < VALUES && value(&p, v, sizeof v)) if ((tag[n] = tag_of(t->kind, v)) >= 0) n++;
        uint16_t *none = c->like ? NULL : calloc(f->n + 1, sizeof *none);
        if (none) c->like = none;
        into_t to = { f, c, true };
        const bool ok = c->like && (!f->fits || fits_look_read(f->fits, tag, n, take_tag, &to));
        if (none) { free(none); c->like = NULL; }
        if (!ok) { f->old = true; return false; }
        if (t->other) for (uint32_t i = 0; i < f->n; i++) c->in[i] = !c->in[i];      /* Other: every song that fits none of the headings, also one nobody has listened to */
        return true;
    }
    if (t->kind == FK_YEAR) {
        uint8_t *want = calloc(1, 65536 / 8);
        while (want && value(&p, v, sizeof v)) { const uint16_t y = (uint16_t)atoi(v); if (y) want[y / 8] |= (uint8_t)(1 << y % 8); }
        for (uint32_t i = 0; want && i < f->n; i++) { const uint16_t y = library_year(get(f->id, i)); c->in[i] = (want[y / 8] >> y % 8 & 1) != t->other; }
        free(want);
        return want != NULL;
    }
    if (t->kind == FK_GENRE && !genres(f)) return false;
    if (t->kind == FK_COPY) copies(f);
    while (value(&p, v, sizeof v)) {
        switch (t->kind) {
        case FK_ARTIST: {
            const uint32_t who = artist_who(f, v);
            for (uint32_t g = 0; g < f->artists; g++) if (artist_is(f, g, v, who)) memset(c->in + f->artist[g].first, 1, f->artist[g].count);
            if (!FIND_IS_WORDS(v) && !credited(f, v, c->in)) return false;
            break;
        }
        case FK_ALBUM:  for (uint32_t g = album_first(f, v); g != LIB_NONE; g = album_next(f, g, v)) for (uint32_t i = 0; i < f->album[g].count; i++) c->in[get(f->on_album, f->album[g].first + i)] = 1; break;
        case FK_GENRE: {
            const uint16_t g = genre_named(f, v);
            for (uint32_t i = 0; g && i < f->n; i++) c->in[i] |= f->genre_of[i] == g;
            break;
        }
        case FK_FORMAT:
            for (int k = 0; k < FORMAT_N; k++) if (FORMATS[k] && !strcmp(FORMATS[k], v)) {
                uint32_t *ids, n = library_of_format((uint8_t)k, true, &ids);
                for (uint32_t i = 0; ids && i < n; i++) { const uint32_t at = place(f, ids[i]); if (at != LIB_NONE) c->in[at] = 1; }
                free(ids);
            }
            break;
        case FK_DECK: {
            const uint32_t who = deck_of(v);
            for (uint32_t i = 0; who && i < f->n; i++) c->in[i] |= (library_on(get(f->id, i)) & who) != 0;
            break;
        }
        case FK_TITLE: {
            char title[LIB_TITLE_MAX];
            all_t a = { .f = f, .c = c, .v = v, .seen = calloc(f->n / 8 + 1, 1) };
            if (!a.seen) return false;
            library_reading(true);
            library_titles(all_title, &a);
            for (uint32_t i = 0; i < f->n; i++) { if (i % 256 == 255 && !on(f)) break; if (!seen_at(&a, i)) all_title(&a, get(f->id, i), library_title(get(f->id, i), title)); }
            library_reading(false);
            free(a.seen);
            break;
        }
        case FK_PATH: {                                      /* from the card's root on: what that is called isn't theirs */
            char path[LIB_PATH_MAX], want[LIB_PATH_MAX];
            if (*v == FIND_BY) { for (uint32_t i = 0; i < f->n; i++) c->in[i] |= in_folder(folder_of(f, i), v + 1); break; }      /* the folders are in memory */
            const bool in = *v && v[strlen(v) - 1] == '/';
            text_plain(want, sizeof want, v);
            if (!*want) break;
            all_t a = { .f = f, .c = c, .v = want, .in = in, .seen = calloc(f->n / 8 + 1, 1) };
            if (!a.seen) return false;
            library_reading(true);
            library_paths(all_path, &a);
            for (uint32_t i = 0; i < f->n; i++) { if (i % 256 == 255 && !on(f)) break; if (!seen_at(&a, i)) all_path(&a, get(f->id, i), library_path(get(f->id, i), path)); }
            library_reading(false);
            free(a.seen);
            break;
        }
        case FK_COPY: for (uint32_t i = 0; f->copies && i < f->n; i++) c->in[i] |= f->copies[i] > 1; break;
        case FK_LIKE: case FK_PART: case FK_NEAR_ARTIST: case FK_NEAR_ALBUM: if (!like(f, t->kind, v, c)) return false; break;
        default: break;
        }
    }
    if (t->other) for (uint32_t i = 0; i < f->n; i++) c->in[i] = !c->in[i];
    return on(f);
}
static col_t *col_of(finder_t *f, const find_term_t *t)
{
    char key[8];
    snprintf(key, sizeof key, "%d%c", t->kind, t->other ? '!' : '=');
    const size_t k = strlen(key);
    col_t *c = f->col;
    for (int i = 0; i < COLS; i++) {
        col_t *x = &f->col[i];
        if (x->key && !strncmp(x->key, key, k) && !strcmp(x->key + k, t->text)) { x->used = ++f->clock; return x; }
        if (x->used < c->used) c = x;
    }
    col_drop(c);
    c->key = malloc(k + strlen(t->text) + 1);
    if (!c->key || !fill(f, t, c)) { col_drop(c); return NULL; }
    strcpy(c->key, key);
    strcat(c->key, t->text);
    c->used = ++f->clock;
    return c;
}

/* ---- all terms together ---- */
typedef struct { uint8_t *in; uint16_t *score; bool scored, played, added; } set_t;
static void set_drop(set_t *s) { free(s->in); free(s->score); }

/* ---- what a search by sound found, kept on the card: all its songs, and how well each fits. Asked again, also after a restart, it is one piece to
 * read instead of a column for each word. A bit for each song of the library, then two bytes for each that is in it ---- */
#define BEST_FORM 1
typedef struct { uint32_t form, model, of, n; uint64_t stamp; } best_t;
static uint64_t mixed(uint64_t h, uint64_t v) { h = (h ^ v) * 0x9E3779B97F4A7C15ull; return h ^ h >> 29; }
static uint64_t text_mixed(const char *t) { uint64_t h = 14695981039346656037u; while (*t) h = (h ^ (uint8_t)*t++) * 1099511628211u; return h; }
/* What these answers are made of: the songs in their order, what is known of them without their titles, and the table of what fits */
static uint64_t stamp(finder_t *f)
{
    static const lib_text_t WHAT[] = { LIB_ARTIST, LIB_ALBUM, LIB_GENRE, LIB_FOLDER };
    enum { KINDS = sizeof WHAT / sizeof *WHAT };
    if (f->stamp) return f->stamp;
    const char *was[KINDS] = { 0 };
    uint64_t of[KINDS] = { 0 }, h = mixed(mixed(mixed(7, f->n), f->made), f->rows);
    for (uint32_t i = 0; i < f->n; i++) {
        const uint32_t id = get(f->id, i);
        h = mixed(mixed(h, library_song_key(id)), (uint64_t)library_year(id) << 32 | get(f->row, i));
        for (int k = 0; k < KINDS; k++) {                    /* the same text is at the same place, and songs of an album come one after another */
            const char *t = library_text(id, WHAT[k]);
            if (t != was[k]) { was[k] = t; of[k] = text_mixed(t); }
            h = mixed(h, of[k]);
        }
    }
    return f->stamp = h ? h : 1;
}
static bool in_memory(const finder_t *f, const find_term_t *t)
{
    char key[8];
    snprintf(key, sizeof key, "%d%c", t->kind, t->other ? '!' : '=');
    const size_t k = strlen(key);
    for (int i = 0; i < COLS; i++) if (f->col[i].key && !strncmp(f->col[i].key, key, k) && !strcmp(f->col[i].key + k, t->text)) return true;
    return false;
}
/* false: not one of these, or all of it is in memory. Which order it is shown in doesn't matter: that is no part of it */
static bool best_named(const finder_t *f, const find_term_t *t, int n, char *path, size_t cap, char name[KEPT_NAME + 1])
{
    find_term_t w[FIND_TERMS];
    bool fresh = false;
    int k = 0;
    for (int i = 0; i < n; i++) {
        if (!t[i].text) continue;
        switch (t[i].kind) {
        case FK_TITLE: case FK_ARTIST: case FK_FORMAT: case FK_DECK: case FK_COPY: return false;      /* these change without the stamp: an artist is named in titles, too */
        case FK_PATH: if (!FIND_IS_FOLDER(&t[i])) return false; break;
        default: if (similar(t[i].kind)) return false;       /* found_put keeps them */
        }
        if (k == FIND_TERMS) return false;
        fresh |= heard(t[i].kind) && !t[i].other && !in_memory(f, &t[i]);
        w[k++] = t[i];
    }
    return fresh && finder_write(w, k, name, KEPT_NAME + 1) && snprintf(path, cap, "%s/Tables/best.tbl", f->root) < (int)cap;
}
static bool best_get(finder_t *f, const char *path, const char *name, set_t *s)
{
    size_t size;
    uint8_t *d = kept_get(path, name, &size);
    const size_t bits = f->n / 8 + 1;
    best_t h;
    bool ok = d && size >= sizeof h + bits;
    if (ok) { memcpy(&h, d, sizeof h); ok = h.form == BEST_FORM && h.model == TAG_MODEL && h.of == f->n && h.n <= f->n && size == sizeof h + bits + (size_t)h.n * 2 && h.stamp == stamp(f); }
    if (!ok) { free(d); return false; }
    const uint8_t *in = d + sizeof h, *v = in + bits;
    uint32_t m = 0;
    for (uint32_t i = 0; i < f->n; i++) m += in[i / 8] >> i % 8 & 1;
    ok = m == h.n;
    for (uint32_t i = 0; ok && i < f->n; i++) if ((s->in[i] = in[i / 8] >> i % 8 & 1)) { memcpy(&s->score[i], v, 2); v += 2; }
    free(d);
    return ok;
}
static void best_put(finder_t *f, const char *path, const char *name, const set_t *s)
{
    const size_t bits = f->n / 8 + 1;
    best_t h = { .form = BEST_FORM, .model = TAG_MODEL, .of = f->n };
    for (uint32_t i = 0; i < f->n; i++) h.n += s->in[i];
    const size_t size = sizeof h + bits + (size_t)h.n * 2;
    uint8_t *d = size <= KEPT_DATA ? calloc(1, size) : NULL;
    if (!d) return;
    h.stamp = stamp(f);
    memcpy(d, &h, sizeof h);
    uint8_t *in = d + sizeof h, *v = in + bits;
    for (uint32_t i = 0; i < f->n; i++) if (s->in[i]) { in[i / 8] |= (uint8_t)(1 << i % 8); memcpy(v, &s->score[i], 2); v += 2; }
    (void)kept_put(path, name, d, size);                     /* if not, it is worked out again next time */
    free(d);
}
static bool through(finder_t *f, const find_term_t *t, int n, set_t *s)
{
    char path[240], *name = malloc(KEPT_NAME + 1);
    const bool keep = name && best_named(f, t, n, path, sizeof path, name);
    *s = (set_t){ .in = malloc(f->n + 1), .score = calloc(f->n + 1, sizeof *s->score) };
    uint32_t *sum = calloc(f->n + 1, sizeof *sum);
    uint16_t *least = malloc((f->n + 1) * sizeof *least);
    int liked = 0;
    bool ok = s->in && s->score && sum && least;
    if (ok) { memset(s->in, 1, f->n + 1); memset(least, 0xff, (f->n + 1) * sizeof *least); }
    const bool had = ok && keep && best_get(f, path, name, s);
    for (int i = 0; ok && i < n; i++) {
        if (t[i].kind == FK_PLAYS) { s->played = true; plays(f); continue; }
        if (t[i].kind == FK_ADDED) { s->added = true; added(f); continue; }
        if (!t[i].text || had) continue;
        const col_t *c = col_of(f, &t[i]);
        if (!(ok = c != NULL)) break;
        for (uint32_t k = 0; k < f->n; k++) s->in[k] &= c->in[k];
        if (!c->like) continue;
        liked++;
        for (uint32_t k = 0; k < f->n; k++) { sum[k] += c->like[k]; if (c->like[k] < least[k]) least[k] = c->like[k]; }
    }
    for (uint32_t k = 0; ok && liked && k < f->n; k++) s->score[k] = (uint16_t)((sum[k] / (uint32_t)liked + least[k] / 2) & 0xffff);     /* 32512 and half of it, at most */
    s->scored = liked > 0 || had;
    if (ok && keep && !had) best_put(f, path, name, s);
    free(name);
    if (s->played && !f->plays) s->played = false;
    if (s->added && !f->added) s->added = false;
    free(sum);
    free(least);
    if (!ok) { set_drop(s); *s = (set_t){ 0 }; }
    return ok;
}
typedef struct { uint32_t added, plays, i; uint16_t score; } sort_t;
static int best_first(const void *pa, const void *pb)
{
    const sort_t *a = pa, *b = pb;
    if (a->added != b->added) return a->added > b->added ? -1 : 1;
    if (a->plays != b->plays) return a->plays > b->plays ? -1 : 1;
    if (a->score != b->score) return a->score > b->score ? -1 : 1;
    return a->i < b->i ? -1 : a->i > b->i;
}
static sort_t *sorted(const finder_t *f, const set_t *s, uint32_t *n)
{
    uint32_t m = 0;
    for (uint32_t i = 0; i < f->n; i++) m += s->in[i];
    sort_t *o = malloc((m + 1) * sizeof *o);
    *n = 0;
    if (!o) return NULL;
    for (uint32_t i = 0; i < f->n; i++) if (s->in[i]) o[(*n)++] = (sort_t){ s->added ? f->added[i] : 0, s->played ? f->plays[i] : 0, i, s->score[i] };
    if (s->scored || s->played || s->added) qsort(o, m, sizeof *o, best_first);
    return o;
}

uint32_t *finder_songs(finder_t *f, const find_term_t *t, int n, uint32_t *count)
{
    set_t s;
    uint32_t *out = NULL, m = 0;
    *count = 0;
    if (!through(f, t, n, &s)) return NULL;
    const find_term_t *album = NULL;
    for (int i = 0; i < n; i++) if (t[i].kind == FK_ALBUM && t[i].text && !t[i].other && !FIND_IS_WORDS(t[i].text) && !strchr(t[i].text, FIND_OR)) album = no_album(t[i].text) ? NULL : &t[i];
    for (int i = 0; i < n; i++) if (t[i].kind == FK_PLAYS) album = NULL;
    if (album) {                                             /* whole, as it is on the record */
        out = malloc((f->n + 1) * sizeof *out);
        for (uint32_t g = out ? album_first(f, album->text) : LIB_NONE; g != LIB_NONE; g = album_next(f, g, album->text)) {
            uint32_t some = 0;
            for (uint32_t i = 0; i < f->album[g].count; i++) some += s.in[get(f->on_album, f->album[g].first + i)];
            for (uint32_t i = 0; some && i < f->album[g].count; i++) { const uint32_t p = get(f->on_album, f->album[g].first + i); out[m++] = get(f->id, p) | (s.in[p] ? 0 : FIND_OUT); }
        }
    } else {
        sort_t *o = sorted(f, &s, &m);
        out = o ? malloc((m + 1) * sizeof *out) : NULL;
        for (uint32_t i = 0; out && i < m; i++) out[i] = get(f->id, o[i].i);
        free(o);
    }
    set_drop(&s);
    if (out) *count = m;
    return out;
}

/* ---- headings ---- */
void finder_heads_free(find_head_t *h, uint32_t n) { for (uint32_t i = 0; h && i < n; i++) free(h[i].term.text); free(h); }

typedef struct { float worth; uint32_t songs, added, plays, first, g; } crowd_t;
static int worth_first(const void *pa, const void *pb)
{
    const crowd_t *a = pa, *b = pb;
    if (a->added != b->added) return a->added > b->added ? -1 : 1;
    if (a->plays != b->plays) return a->plays > b->plays ? -1 : 1;
    if (a->worth != b->worth) return a->worth > b->worth ? -1 : 1;
    return a->g < b->g ? -1 : a->g > b->g;
}
static void sleeves(const finder_t *f, uint32_t who, uint32_t out[4])      /* the albums that most of an artist's songs are on */
{
    struct { uint32_t album, songs, first; } a[24];
    int n = 0;
    uint32_t lines;
    const uint32_t *line = joint_lines(f->joint, who, &lines);
    for (uint32_t l = 0; l < lines; l++) for (uint32_t g = line[l], i = 0; i < f->artist[g].count; i++) {
        const uint32_t p = f->artist[g].first + i, al = get(f->album_of, p);
        int k = 0;
        if (al == LIB_NONE || !*library_text(get(f->id, p), LIB_ALBUM)) continue;
        while (k < n && a[k].album != al) k++;
        if (k == n) { if (n == 24) continue; a[n].album = al; a[n].songs = 0; a[n++].first = get(f->id, p); }
        a[k].songs++;
    }
    for (int i = 0; i < 4; i++) {
        int best = -1;
        for (int k = 0; k < n; k++) if (a[k].songs && (best < 0 || a[k].songs > a[best].songs)) best = k;
        out[i] = best < 0 ? LIB_NONE : a[best].first;
        if (best >= 0) a[best].songs = 0;
    }
}
/* the artists or albums of these songs, those first that have most of what fits best */
static find_head_t *crowds(finder_t *f, const find_term_t *t, int n, find_kind_t by, const set_t *s, uint32_t *count)
{
    if (by == FK_ARTIST && !joints(f)) return NULL;
    const uint32_t groups = by == FK_ARTIST ? joint_artists(f->joint) : f->albums, *rank = NULL;
    const u24_t *of = by == FK_ARTIST ? f->artist_of : f->album_of;
    uint32_t m, e = 0;
    crowd_t *c = calloc(groups + 1, sizeof *c);
    sort_t *o = c ? sorted(f, s, &m) : NULL;
    find_head_t *h = NULL;
    if (!o) { free(c); return NULL; }
    for (int i = 0; i < n; i++) if (t[i].text && similar(t[i].kind)) { const col_t *k = col_of(f, &t[i]); if (k && k->rank && k->rank_of == (int)by) rank = k->rank; }
    for (uint32_t i = 0; i < m; i++) {
        const uint32_t own = get(of, o[i].i);
        if (own == LIB_NONE) continue;
        uint32_t several = 1;
        const uint32_t *in = by == FK_ARTIST ? joint_of(f->joint, own, &several) : &own;
        for (uint32_t k = 0; k < several; k++) {             /* a song of two stands under both */
            crowd_t *x = &c[in[k]];
            if (!x->songs++) x->first = get(f->id, o[i].i);
            x->worth += 1 - .6f * (float)i / (float)m;
            x->plays += o[i].plays;
            if (o[i].added > x->added) x->added = o[i].added;
        }
    }
    for (uint32_t g = 0; g < groups; g++) {
        if (!c[g].songs) continue;
        uint32_t of_it = by == FK_ARTIST ? 0 : f->album[g].count, at = rank && by != FK_ARTIST ? rank[g] : LIB_NONE, lines = 0;
        const uint32_t *line = by == FK_ARTIST ? joint_lines(f->joint, g, &lines) : NULL;
        for (uint32_t k = 0; k < lines; k++) { of_it += f->artist[line[k]].count; if (rank && rank[line[k]] < at) at = rank[line[k]]; }
        const float all = (float)of_it;
        c[g].g = g;
        c[g].worth = rank ? (at == LIB_NONE ? 0 : 1 / (1 + (float)at)) : s->scored ? c[g].worth / (powf(all, by == FK_ARTIST ? .8f : 1) + 2.5f) : 0;      /* nothing says how well: A to Z */
        c[e++] = c[g];
    }
    qsort(c, e, sizeof *c, worth_first);
    for (uint32_t i = 0; by == FK_ALBUM && i + 1 < e; i++) if (!*album_name(f, c[i].g)) { const crowd_t none = c[i]; memmove(c + i, c + i + 1, (e - i - 1) * sizeof *c); c[e - 1] = none; break; }      /* those of no album last */
    h = calloc(e + 1, sizeof *h);
    for (uint32_t i = 0; h && i < e; i++) {
        const char *name = by == FK_ARTIST ? joint_name(f->joint, c[i].g) : album_name(f, c[i].g), *who = by == FK_ARTIST || !*name ? "" : album_by(f, c[i].g);
        const size_t len = strlen(name) + strlen(who) + 2;
        h[i] = (find_head_t){ { by, false, malloc(len) }, c[i].first, c[i].songs, by == FK_ALBUM && *name ? f->album[c[i].g].count : 0, { LIB_NONE, LIB_NONE, LIB_NONE, LIB_NONE } };
        if (h[i].term.text) snprintf(h[i].term.text, len, by == FK_ARTIST ? "%s" : "%s%c%s", name, FIND_BY, who);
        if (by == FK_ARTIST) sleeves(f, c[i].g, h[i].covers);
    }
    *count = h ? e : 0;
    free(c);
    free(o);
    return h;
}

/* the values there are of a kind: what is heard by its place in the list, a genre by its number, a format */
typedef struct { char text[120]; uint32_t songs, first; } cand_t;
/* the devices that have some of these songs, and how many */
static cand_t *decks(const finder_t *f, const uint8_t *in, uint32_t *count)
{
    cand_t *c = calloc(LIB_DECKS + 1, sizeof *c);
    *count = 0;
    if (!c) return NULL;
    for (uint32_t i = 0; i < f->n; i++) {
        const uint32_t on = in[i] ? library_on(get(f->id, i)) : 0;
        for (uint32_t k = 0; on >> k; k++) if (on >> k & 1 && !c[k].songs++) c[k].first = get(f->id, i);
    }
    for (uint32_t k = 0; k <= LIB_DECKS; k++) {
        char name[LIB_DECK_NAME];
        if (!c[k].songs || !library_deck(k, name)) continue;
        cand_t x = c[k];
        snprintf(x.text, sizeof x.text, "%s", name);
        c[(*count)++] = x;
    }
    return c;
}
static bool begins(const char *t, const char *with) { const size_t n = strlen(with); return !strncmp(t, with, n) && t[n] == '/'; }
static int more_first(const void *a, const void *b) { const cand_t *x = a, *y = b; return x->songs != y->songs ? (x->songs > y->songs ? -1 : 1) : strcmp(x->text, y->text); }

typedef struct { finder_t *f; const uint8_t *in; const uint16_t *score; cand_t *c; } count_t;
static void count_tag(void *ctx, int k, const uint8_t *col)
{
    const count_t *t = ctx;
    cand_t *c = &t->c[k];
    uint32_t best = 0;
    c->first = LIB_NONE;
    for (uint32_t i = 0; i < t->f->n; i++) {
        if (!t->in[i] || get(t->f->row, i) == LIB_NONE || !(col[get(t->f->row, i)] & TAG_FITS)) continue;
        const uint32_t like = (uint32_t)col[get(t->f->row, i)] + t->score[i] / 256u;
        c->songs++;
        if (like > best) { best = like; c->first = get(t->f->id, i); }
    }
}

/* The years of these songs, the first one first */
typedef struct { uint16_t year; uint32_t songs, first; } year_t;
static year_t *years(finder_t *f, const uint8_t *in, uint32_t *count)
{
    enum { FROM = 1800, MANY = 400 };                        /* library_year has them between those */
    year_t *y = calloc(MANY, sizeof *y);
    uint32_t n = 0;
    for (uint32_t i = 0; y && i < f->n; i++) {
        const uint32_t id = get(f->id, i), k = in[i] ? library_year(id) - (uint32_t)FROM : MANY;
        if (k < MANY && !y[k].songs++) y[k].first = id;
    }
    for (uint32_t k = 0; y && k < MANY; k++) if (y[k].songs) { y[n] = y[k]; y[n++].year = (uint16_t)(k + FROM); }
    *count = n;
    return y;
}
/* One layer of folders: those that m songs (their places) are in, below the first `in` letters of their paths, which are the same for all of them.
 * They stand in the order in which the songs bring them, so nothing is sorted, and only this layer's are in memory. which: of each song the
 * number of its folder, NO_FOLDER: it is in none here */
typedef struct { const char *path; uint32_t end, hash, songs, first; } folder_t;       /* path up to end is the folder's */
#define NO_FOLDER UINT32_MAX
static folder_t *layer(const finder_t *f, const uint32_t *p, uint32_t m, size_t in, uint32_t *which, uint32_t *count)
{
    uint32_t n = 0, room = 32, cap = 64, *slot = calloc(cap, sizeof *slot);      /* number + 1 */
    folder_t *d = malloc(room * sizeof *d);
    const char *was = NULL;
    bool ok = slot && d;
    for (uint32_t i = 0; ok && i < m; i++) {
        const char *own = folder_of(f, p[i]);
        if (i && own == was) { which[i] = which[i - 1]; if (which[i] != NO_FOLDER) d[which[i]].songs++; continue; }      /* an album's songs are one after the other */
        was = own;
        const size_t from = in + (in && own[in] == '/'), len = strcspn(own + from, "/");
        if (!len) { which[i] = NO_FOLDER; continue; }
        uint32_t h = 2166136261u;
        for (size_t k = 0; k < len; k++) h = (h ^ (uint8_t)own[from + k]) * 16777619u;
        uint32_t j = h & (cap - 1);
        while (slot[j]) {
            const folder_t *x = &d[slot[j] - 1];
            if (x->hash == h && x->end == from + len && !strncmp(x->path + from, own + from, len)) break;
            j = (j + 1) & (cap - 1);
        }
        if (slot[j]) { which[i] = slot[j] - 1; d[which[i]].songs++; continue; }
        if (n == room) {
            folder_t *more = realloc(d, room * 2 * sizeof *d);
            uint32_t *wide = more ? calloc(cap * 2, sizeof *wide) : NULL;
            if (more) d = more;
            if (!(ok = wide != NULL)) break;
            free(slot);
            slot = wide; room *= 2; cap *= 2;
            for (uint32_t k = 0; k < n; k++) { uint32_t q = d[k].hash & (cap - 1); while (slot[q]) q = (q + 1) & (cap - 1); slot[q] = k + 1; }
            for (j = h & (cap - 1); slot[j];) j = (j + 1) & (cap - 1);
        }
        d[n] = (folder_t){ own, (uint32_t)(from + len), h, 1, p[i] };
        which[i] = n++;
        slot[j] = n;
    }
    free(slot);
    if (!ok) { free(d); return NULL; }
    *count = n;
    return d;
}
/* the places of what these terms let through, the best first, and how much of their paths is the innermost folder among the terms */
static uint32_t *foldered(finder_t *f, const find_term_t *t, int n, const set_t *s, uint32_t *m, size_t *in)
{
    *in = 0;
    for (int i = 0; i < n; i++) if (FIND_IS_FOLDER(&t[i]) && !t[i].other && !strchr(t[i].text, FIND_OR)) {
        const size_t len = strlen(t[i].text + 1) - loose(t[i].text + 1);
        if (len > *in) *in = len;
    }
    sort_t *o = sorted(f, s, m);
    uint32_t *p = o ? malloc((*m + 1) * sizeof *p) : NULL;
    for (uint32_t i = 0; p && i < *m; i++) p[i] = o[i].i;
    free(o);
    return p;
}
static find_head_t *folders(finder_t *f, const find_term_t *t, int n, const set_t *s, uint32_t *count)
{
    uint32_t m, e = 0, k = 0, others = 0, first = LIB_NONE;
    size_t in;
    uint32_t *p = foldered(f, t, n, s, &m, &in), *which = p ? malloc((m + 1) * sizeof *which) : NULL;
    folder_t *d = which ? layer(f, p, m, in, which, &e) : NULL;
    find_head_t *h = d ? calloc(e + 1, sizeof *h) : NULL;
    for (uint32_t i = 0; h && i < e; i++) {
        char *v = malloc(d[i].end + 2);
        if (!v) continue;
        snprintf(v, d[i].end + 2, "%c%s", FIND_BY, d[i].path);
        h[k++] = (find_head_t){ { FK_PATH, false, v }, get(f->id, d[i].first), d[i].songs, 0, { LIB_NONE, LIB_NONE, LIB_NONE, LIB_NONE } };
    }
    for (uint32_t i = 0; h && i < m; i++) if (which[i] == NO_FOLDER && !others++) first = p[i];
    char *v = others ? malloc(in + 3) : NULL;                /* those beside the folders, last */
    if (v) {
        const char *own = folder_of(f, first);
        snprintf(v, in + 3, "%c%.*s/", FIND_BY, (int)in, own);
        h[k++] = (find_head_t){ { FK_PATH, false, v }, get(f->id, first), others, 0, { LIB_NONE, LIB_NONE, LIB_NONE, LIB_NONE } };
    }
    *count = k;
    free(d); free(which); free(p);
    return h;
}
static find_head_t *heads(finder_t *f, const find_term_t *t, int n, find_kind_t by, bool inner, uint32_t *count)
{
    set_t s;
    *count = 0;
    if (!through(f, t, n, &s)) return NULL;
    if (by == FK_ARTIST || by == FK_ALBUM) { find_head_t *h = crowds(f, t, n, by, &s, count); set_drop(&s); return h; }
    if (by == FK_PATH) { find_head_t *h = folders(f, t, n, &s, count); set_drop(&s); return h; }
    uint32_t all = 0, most = 0, e = 0;
    for (uint32_t i = 0; i < f->n; i++) all += s.in[i];
    const uint32_t enough = by == FK_FORMAT || by == FK_COPY || by == FK_YEAR || by == FK_GROUP || by == FK_DECK ? 1 : all >= 40 ? 4 : all >= 12 ? 2 : 1;
    cand_t *c = NULL;
    int *tag = NULL;
    bool ok = true;
    if (by == FK_COPY) {                                     /* a heading for each song that is there more than once, with its files in it */
        copies(f);
        uint32_t m;
        sort_t *o = sorted(f, &s, &m);
        find_head_t *h = o ? calloc(m + 1, sizeof *h) : NULL;
        for (uint32_t i = 0; h && f->copies && i < m; i++) if (f->copies[o[i].i] > 1) {
            find_term_t like_it;
            if (!finder_like(&like_it, get(f->id, o[i].i), -1)) continue;
            like_it.kind = FK_COPY;
            h[e++] = (find_head_t){ like_it, get(f->id, o[i].i), f->copies[o[i].i], 0, { LIB_NONE, LIB_NONE, LIB_NONE, LIB_NONE } };
        }
        free(o);
        set_drop(&s);
        *count = h ? e : 0;
        return h;
    }
    if (heard(by)) {
        most = TAGS;
        c = calloc(most, sizeof *c);
        tag = malloc(most * sizeof *tag);
        ok = c && tag;
        const size_t skip = strlen(KIND[by].name) + 1;
        for (int k = 0; ok && k < TAGS; k++) {
            const char *p = tags_path(k);
            if (strncmp(p, KIND[by].name, skip - 1) || p[skip - 1] != '/') continue;
            p += skip;
            /* the large ones, and what is inside of one that was chosen; not that one itself, nor what it is inside of */
            bool use = inner ? begins(p, t[n - 1].text) : !strchr(p, '/') || by == FK_GROUP;
            for (int i = 0; !inner && i < n; i++) if (t[i].kind == by && t[i].text && !t[i].other && !strchr(t[i].text, FIND_OR) && begins(p, t[i].text)) use = true;
            for (int i = 0; i < n; i++) if (t[i].kind == by && t[i].text) {
                char v[300];
                for (const char *q = t[i].text; value(&q, v, sizeof v);) if (!strcmp(v, p) || (begins(v, p) && !t[i].other)) use = false;
            }
            if (!use) continue;
            snprintf(c[e].text, sizeof c[e].text, "%s", p);
            tag[e++] = k;
        }
        count_t to = { f, s.in, s.score, c };
        if (ok && f->fits && !fits_look_read(f->fits, tag, (int)e, count_tag, &to)) { f->old = true; ok = false; }
    } else if (by == FK_GENRE && (ok = genres(f))) {
        most = f->genres;
        c = calloc(most + 1, sizeof *c);
        ok = c != NULL;
        for (uint32_t g = 0; ok && g < most; g++) { snprintf(c[g].text, sizeof c[g].text, "%s", f->genre[g].name); c[g].first = LIB_NONE; }
        for (uint32_t i = 0; ok && i < f->n; i++) if (s.in[i] && f->genre_of[i]) { cand_t *x = &c[f->genre_of[i] - 1]; if (!x->songs++) x->first = get(f->id, i); }
        for (uint32_t g = 0; ok && g < most; g++) {
            bool use = c[g].songs != 0;
            for (int i = 0; use && i < n; i++) if (t[i].kind == FK_GENRE && t[i].text) { char v[300]; for (const char *q = t[i].text; value(&q, v, sizeof v);) if (genre_named(f, v) == g + 1) use = false; }
            if (use) c[e++] = c[g];
        }
    } else if (by == FK_YEAR) {
        year_t *y = years(f, s.in, &most);
        c = y ? calloc(most + 1, sizeof *c) : NULL;
        ok = c != NULL;
        for (uint32_t k = 0; ok && k < most; k++) {
            bool use = true;
            for (int i = 0; use && i < n; i++) if (t[i].kind == FK_YEAR && t[i].text && !t[i].other) { char v[300]; for (const char *q = t[i].text; value(&q, v, sizeof v);) if (atoi(v) == y[k].year) use = false; }
            if (use) { snprintf(c[e].text, sizeof c[e].text, "%u", y[k].year); c[e].songs = y[k].songs; c[e++].first = y[k].first; }
        }
        free(y);
    } else if (by == FK_FORMAT) {
        most = (uint32_t)FORMAT_N;
        c = calloc(most, sizeof *c);
        ok = c != NULL;
        for (int k = 0; ok && k < FORMAT_N; k++) {
            uint32_t *ids, m = FORMATS[k] ? library_of_format((uint8_t)k, true, &ids) : (ids = NULL, 0), songs = 0, first = LIB_NONE;
            for (uint32_t i = 0; ids && i < m; i++) { const uint32_t p = place(f, ids[i]); if (p != LIB_NONE && s.in[p] && !songs++) first = ids[i]; }
            free(ids);
            bool use = songs != 0;
            for (int i = 0; use && i < n; i++) if (t[i].kind == FK_FORMAT && t[i].text && !t[i].other && !strcmp(t[i].text, FORMATS[k])) use = false;
            if (use) { snprintf(c[e].text, sizeof c[e].text, "%s", FORMATS[k]); c[e].songs = songs; c[e++].first = first; }
        }
    }
    else if (by == FK_DECK) {                                /* a song is under each that has it */
        c = decks(f, s.in, &most);
        ok = c != NULL;
        for (uint32_t k = 0; ok && k < most; k++) {
            bool use = true;
            for (int i = 0; use && i < n; i++) if (t[i].kind == FK_DECK && t[i].text) { char v[300]; for (const char *q = t[i].text; value(&q, v, sizeof v);) if (!strcmp(v, c[k].text)) use = false; }
            if (use) { const cand_t x = c[k]; c[e++] = x; }
        }
    }
    /* the large ones get a heading; a single small one too, more of them are what Other is for */
    uint32_t m = 0;
    if (ok && c) {
        if (by != FK_DECADE && by != FK_YEAR) qsort(c, e, sizeof *c, more_first);
        const uint32_t top = by == FK_GENRE ? 16 : e;
        uint32_t small = 0, last = 0;
        for (uint32_t i = 0; i < e; i++) {
            if (c[i].songs >= enough && m < top) { const cand_t x = c[m]; c[m] = c[i]; c[i] = x; m++; }        /* the others stay behind */
        }
        for (uint32_t i = m; i < e; i++) if (c[i].songs) { small++; last = i; }
        if (small == 1) { const cand_t x = c[m]; c[m] = c[last]; c[last] = x; m++; }
    }
    find_head_t *h = ok ? calloc(m + 2, sizeof *h) : NULL;
    if (h) {
        size_t len = 1;
        for (uint32_t i = 0; i < m; i++) {
            h[i] = (find_head_t){ { by, false, strdup(c[i].text) }, c[i].first, c[i].songs, 0, { LIB_NONE, LIB_NONE, LIB_NONE, LIB_NONE } };
            len += strlen(c[i].text) + 1;
        }
        /* and whatever none of them has */
        char *text = malloc(len);
        if (text) {
            *text = 0;
            for (uint32_t i = 0; i < m; i++) { if (i) strncat(text, (char[]){ FIND_OR, 0 }, 1); strcat(text, c[i].text); }
            find_term_t o = { by, true, text };
            const col_t *k = m || heard(by) || by == FK_GENRE || by == FK_YEAR ? col_of(f, &o) : NULL;
            uint32_t songs = 0, first = LIB_NONE;
            for (uint32_t i = 0; k && i < f->n; i++) if (s.in[i] && k->in[i] && !songs++) first = get(f->id, i);
            if (songs) h[m++] = (find_head_t){ o, first, songs, 0, { LIB_NONE, LIB_NONE, LIB_NONE, LIB_NONE } };
            else free(text);
        }
        *count = m;
    }
    free(c);
    free(tag);
    set_drop(&s);
    return h;
}

int finder_under(finder_t *f, const find_head_t *h, uint32_t n, uint32_t song)
{
    const uint32_t p = place(f, song);
    if (p == LIB_NONE) return -1;
    for (uint32_t i = 0; i < n; i++) {
        const find_term_t *t = &h[i].term;
        if (!t->text) continue;
        if (FIND_IS_FOLDER(t)) { if (in_folder(folder_of(f, p), t->text + 1)) return (int)i; continue; }
        if (t->kind == FK_ARTIST || t->kind == FK_ALBUM || t->kind == FK_COPY) {       /* there can be thousands of these: by the name */
            bool is = false;
            char v[600];
            find_term_t own = { 0 };
            if (t->kind == FK_COPY && !finder_like(&own, song, -1)) return -1;
            for (const char *q = t->text; !is && value(&q, v, sizeof v);)
                is = t->kind == FK_ARTIST ? artist_is(f, get(f->artist_of, p), v, artist_who(f, v)) : t->kind == FK_ALBUM ? album_is(f, get(f->album_of, p), v) : !strcmp(own.text, v);
            finder_drop(&own, 1);
            if (is != t->other) return (int)i;
            continue;
        }
        const col_t *c = col_of(f, t);
        if (!c) return -1;
        if (c->in[p]) return (int)i;
    }
    return -1;
}

/* ---- playing ---- */
typedef struct { finder_t *f; uint8_t *had; uint32_t *out, n; bool whole; } order_t;       /* whole: an album was asked for, or the list is divided by them, and they play as they are on the record */
bool finder_finer(const find_term_t *t)
{
    if (t->kind == FK_PATH) return !t->text || (FIND_IS_FOLDER(t) && !t->other && !strchr(t->text, FIND_OR) && !loose(t->text + 1));
    if (!heard(t->kind) || t->kind == FK_GROUP || t->other || (t->text && strchr(t->text, FIND_OR))) return false;
    const size_t skip = strlen(KIND[t->kind].name);
    for (int k = 0; k < TAGS; k++) {
        const char *p = tags_path(k);
        if (strncmp(p, KIND[t->kind].name, skip) || p[skip] != '/') continue;
        if (t->text ? begins(p + skip + 1, t->text) : strchr(p + skip + 1, '/') != NULL) return true;
    }
    return false;
}
find_head_t *finder_heads(finder_t *f, const find_term_t *t, int n, find_kind_t by, uint32_t *count) { return heads(f, t, n, by, false, count); }
find_head_t *finder_inner(finder_t *f, const find_term_t *t, int n, uint32_t *count) { return heads(f, t, n, (find_kind_t)t[n - 1].kind, true, count); }
bool finder_worth(const find_head_t *h, uint32_t n) { return n > 1 || (n && !h[0].term.other && !(FIND_IS_FOLDER(&h[0].term) && loose(h[0].term.text + 1))); }
static void give(order_t *o, uint32_t p) { if (!o->had[p]) { o->had[p] = 1; o->out[o->n++] = get(o->f->id, p); } }
/* All in a folder, or in all of them, as the headings show it: out of one search, instead of one for each folder */
static bool branch(order_t *o, uint32_t *p, uint32_t m, size_t in)
{
    uint32_t n = 0, *which = malloc((m + 1) * sizeof *which), *list = malloc((m + 1) * sizeof *list), *from = NULL;
    folder_t *d = which && list ? layer(o->f, p, m, in, which, &n) : NULL;
    bool ok = d && (from = calloc(n + 2, sizeof *from));
    if (ok) {                                                /* each folder's songs beside each other, in the order they were in; the loose ones behind them */
        for (uint32_t i = 0; i < m; i++) { if (which[i] == NO_FOLDER) which[i] = n; from[which[i] + 1]++; }
        for (uint32_t k = 0; k <= n; k++) from[k + 1] += from[k];
        for (uint32_t i = 0; i < m; i++) list[from[which[i]]++] = p[i];
        memcpy(p, list, m * sizeof *p);
    }
    free(from); free(list); free(which);
    uint32_t at = 0;
    for (uint32_t k = 0; ok && k < n; k++) { ok = on(o->f) && branch(o, p + at, d[k].songs, d[k].end); at += ok ? d[k].songs : 0; }
    for (; ok && at < m; at++) give(o, p[at]);
    free(d);
    return ok;
}
static bool by_folder(order_t *o, const find_term_t *t, int n)
{
    set_t s;
    uint32_t m;
    size_t in;
    if (!through(o->f, t, n, &s)) return false;
    uint32_t *p = foldered(o->f, t, n, &s, &m, &in);
    set_drop(&s);
    const bool ok = p && branch(o, p, m, in);
    free(p);
    return ok;
}
static bool walk(order_t *o, find_term_t *t, int n, const find_kind_t *by, int left);
static bool inside(order_t *o, find_term_t *t, int n, const find_kind_t *by, int left)       /* a heading: the finer ones in it first, as they are shown */
{
    if (!left && !o->whole && FIND_IS_FOLDER(&t[n - 1])) return by_folder(o, t, n);
    if (n < FIND_TERMS * 2 && finder_finer(&t[n - 1])) {
        uint32_t m;
        find_head_t *h = finder_inner(o->f, t, n, &m);
        bool ok = h != NULL;
        const bool worth = ok && finder_worth(h, m);
        for (uint32_t i = 0; ok && worth && i < m; i++) { t[n] = h[i].term; ok = walk(o, t, n + 1, by, left); }
        finder_heads_free(h, m);
        if (!ok || worth) return ok;
    }
    return walk(o, t, n, by, left);
}
/* The last headings of a list by artist or album, or by artist and then album: there are thousands of them, so not each is a search of its own.
 * What walk does for each, out of one search. *done: this is it */
typedef struct { uint8_t *is; uint32_t *list, *own; } room_t;
static int by_number(const void *a, const void *b) { const uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b; return x < y ? -1 : x > y; }
static void give_album(order_t *o, uint32_t g, const uint8_t *in)
{
    for (uint32_t i = 0; i < o->f->album[g].count; i++) { const uint32_t p = get(o->f->on_album, o->f->album[g].first + i); if (o->whole || in[p]) give(o, p); }
}
/* Newest, most played or what fits best first: the songs under one heading in that order, as finder_songs has them */
static sort_t ranked(const finder_t *f, const set_t *s, uint32_t p) { return (sort_t){ s->added ? f->added[p] : 0, s->played ? f->plays[p] : 0, p, s->score[p] }; }
static void give_ranked(order_t *o, sort_t *x, uint32_t n)
{
    if (n > 1) qsort(x, n, sizeof *x, best_first);
    for (uint32_t i = 0; i < n; i++) give(o, x[i].i);
}
static uint32_t rank_album(const finder_t *f, const set_t *s, uint32_t g, const uint8_t *in, sort_t *x)
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < f->album[g].count; i++) { const uint32_t p = get(f->on_album, f->album[g].first + i); if (in[p]) x[n++] = ranked(f, s, p); }
    return n;
}
/* What is in r->own of an artist, by album: that album first that has the newest song, or the most plays, and what is of none last */
static void give_by_album(order_t *o, const set_t *s, bool plays, room_t *r, uint32_t e, sort_t *x)
{
    finder_t *f = o->f;
    uint32_t a = 0, m = 0;
    for (uint32_t k = 0; k < e; k++) { const uint32_t g = get(f->album_of, r->own[k]); if (g != LIB_NONE && *album_name(f, g)) r->list[a++] = g; r->is[r->own[k]] = 1; }
    qsort(r->list, a, sizeof *r->list, by_number);
    for (uint32_t k = 0; k < a; k++) {
        if (k && r->list[k] == r->list[k - 1]) continue;
        sort_t *one = &x[m++];
        *one = (sort_t){ .i = r->list[k] };
        for (uint32_t i = 0; i < f->album[one->i].count; i++) {
            const uint32_t p = get(f->on_album, f->album[one->i].first + i);
            if (!r->is[p]) continue;
            const sort_t song = ranked(f, s, p);
            one->plays += song.plays;
            if (song.added > one->added) one->added = song.added;
        }
    }
    qsort(x, m, sizeof *x, best_first);
    for (uint32_t k = 0; k < m; k++) if (plays) give_ranked(o, x + m, rank_album(f, s, x[k].i, r->is, x + m)); else give_album(o, x[k].i, r->is);     /* there is room: each album has a song of its own */
    m = 0;
    for (uint32_t k = 0; k < e; k++) { const uint32_t p = r->own[k], g = get(f->album_of, p); if (g == LIB_NONE || !*album_name(f, g)) x[m++] = ranked(f, s, p); r->is[p] = 0; }
    give_ranked(o, x, m);
}
static bool many(order_t *o, find_term_t *t, int n, const find_kind_t *by, int left, bool *done)
{
    finder_t *f = o->f;
    const bool two = left == 2 && by[0] == FK_ARTIST && by[1] == FK_ALBUM;
    *done = false;
    if (!two && !(left == 1 && (by[0] == FK_ALBUM || by[0] == FK_ARTIST))) return true;
    if (by[0] == FK_ARTIST && !two && o->whole) return true;
    bool order = false, played = false;                      /* the songs come in an order of their own; an album keeps its own, but not when what is played most comes first */
    for (int i = 0; i < n; i++) {
        if (t[i].text && ((two && similar(t[i].kind)) || t[i].kind == FK_ALBUM)) return true;
        order |= FIND_ORDERS(t[i].kind);
        played |= t[i].kind == FK_PLAYS;
    }
    set_t s;
    if (!through(f, t, n, &s)) return false;
    uint32_t m = 0;
    room_t r = { 0 };
    find_head_t *h = NULL;
    bool ok = true;
    if (s.scored && two) { set_drop(&s); return true; }        /* an artist's albums have an order of their own then */
    order |= s.scored;
    sort_t *x = order ? malloc((f->n + 1) * sizeof *x) : NULL;
    if (order && !x) { set_drop(&s); return false; }
    *done = true;
    if (by[0] == FK_ALBUM) {
        h = crowds(f, t, n, FK_ALBUM, &s, &m);
        ok = h != NULL && album_names(f);
        for (uint32_t i = 0; ok && i < m; i++) {
            const char *v = h[i].term.text;
            for (uint32_t g = no_album(v) ? LIB_NONE : album_first(f, v); g != LIB_NONE; g = album_next(f, g, v)) {
                bool some = false;
                for (uint32_t k = 0; !some && k < f->album[g].count; k++) some = s.in[get(f->on_album, f->album[g].first + k)];
                if (some && played) give_ranked(o, x, rank_album(f, &s, g, s.in, x));
                else if (some) give_album(o, g, s.in);
            }
            uint32_t e = 0;
            if (no_album(v)) for (uint32_t p = 0; p < f->n; p++) if (s.in[p] && !*library_text(get(f->id, p), LIB_ALBUM)) { if (order) x[e++] = ranked(f, &s, p); else give(o, p); }
            if (e) give_ranked(o, x, e);
        }
    } else {
        h = crowds(f, t, n, FK_ARTIST, &s, &m);
        r = (room_t){ calloc(f->n + 1, 1), malloc((f->n + 1) * sizeof *r.list), malloc((f->n + 1) * sizeof *r.own) };
        ok = h && r.is && r.list && r.own && names(f);
        for (uint32_t i = 0; ok && i < m; i++) {
            const char *v = h[i].term.text;
            uint32_t lines = 0, e = 0;
            const uint32_t who = artist_who(f, v), *line = who == UINT32_MAX ? NULL : joint_lines(f->joint, who, &lines);
            const uint32_t c = credits_in(f, v, r.is, r.list, f->n);
            for (uint32_t k = 0; k < c; k++) if (s.in[r.list[k]]) { r.is[r.list[k]] = 1; r.own[e++] = r.list[k]; }
            for (uint32_t k = 0; k < lines; k++) for (uint32_t q = 0; q < f->artist[line[k]].count; q++) { const uint32_t p = f->artist[line[k]].first + q; if (s.in[p] && !r.is[p]) { r.is[p] = 1; r.own[e++] = p; } }
            for (uint32_t k = 0; k < e; k++) r.is[r.own[k]] = 0;
            if (i % 64 == 63 && !on(f)) ok = false;
            if (order && two) { give_by_album(o, &s, played, &r, e, x); continue; }
            if (order) { for (uint32_t k = 0; k < e; k++) x[k] = ranked(f, &s, r.own[k]); give_ranked(o, x, e); continue; }
            qsort(r.own, e, sizeof *r.own, by_number);
            if (!two) { for (uint32_t k = 0; k < e; k++) give(o, r.own[k]); continue; }
            uint32_t a = 0;                                  /* its albums, in their order, and then what is of none */
            for (uint32_t k = 0; k < e; k++) { const uint32_t g = get(f->album_of, r.own[k]); if (g != LIB_NONE && *album_name(f, g)) r.list[a++] = g; }
            qsort(r.list, a, sizeof *r.list, by_number);
            for (uint32_t k = 0; k < a; k++) if (!k || r.list[k] != r.list[k - 1]) give_album(o, r.list[k], s.in);
            for (uint32_t k = 0; k < e; k++) { const uint32_t g = get(f->album_of, r.own[k]); if (g == LIB_NONE || !*album_name(f, g)) give(o, r.own[k]); }
        }
        free(r.is); free(r.list); free(r.own);
    }
    finder_heads_free(h, m);
    free(x);
    set_drop(&s);
    return ok;
}
static bool walk(order_t *o, find_term_t *t, int n, const find_kind_t *by, int left)
{
    uint32_t m;
    if (!on(o->f)) return false;
    if (!left) {
        uint32_t *ids = finder_songs(o->f, t, n, &m);
        for (uint32_t i = 0; ids && i < m; i++) {
            const uint32_t p = ids[i] & FIND_OUT && !o->whole ? LIB_NONE : place(o->f, ids[i] & ~FIND_OUT);
            if (p != LIB_NONE && !o->had[p]) { o->had[p] = 1; o->out[o->n++] = ids[i] & ~FIND_OUT; }
        }
        free(ids);
        return ids != NULL;
    }
    if (*by == FK_COPY || n >= FIND_TERMS * 2) return walk(o, t, n, by + 1, left - 1);
    if (*by == FK_PATH && left == 1 && !o->whole) return by_folder(o, t, n);
    bool done;
    if (!many(o, t, n, by, left, &done)) return false;
    if (done) return true;
    find_head_t *h = finder_heads(o->f, t, n, *by, &m);
    bool ok = h != NULL;
    for (uint32_t i = 0; ok && i < m; i++) { t[n] = h[i].term; ok = inside(o, t, n + 1, by + 1, left - 1); }
    finder_heads_free(h, m);
    return ok;
}
uint32_t *finder_order(finder_t *f, const find_term_t *t, int n, bool only, uint32_t *count)
{
    find_term_t path[FIND_TERMS * 2 + 1];
    find_kind_t by[FIND_TERMS];
    int np = 0, nb = 0;
    bool finer = false;
    for (int i = 0; i < n; i++) if (t[i].other && !t[i].text) finer = np && path[np - 1].text; else if (t[i].text || FIND_ORDERS(t[i].kind)) { if (np < FIND_TERMS * 2) path[np++] = t[i]; } else if (nb < FIND_TERMS) by[nb++] = (find_kind_t)t[i].kind;
    order_t o = { f, calloc(f->n + 1, 1), malloc((f->n + 1) * sizeof *o.out), 0, false };
    for (int i = 0; i < np && !only; i++) o.whole |= path[i].kind == FK_ALBUM && path[i].text && !path[i].other;
    for (int i = 0; i < nb && !only; i++) o.whole |= by[i] == FK_ALBUM;
    *count = 0;
    const bool ok = o.had && o.out && (finer ? inside : walk)(&o, path, np, by, nb);
    free(o.had);
    if (!ok) { free(o.out); return NULL; }
    *count = o.n;
    return o.out;
}

/* ---- what can be chosen ---- */
void finder_values_free(find_value_t *v, uint32_t n) { for (uint32_t i = 0; v && i < n; i++) free(v[i].value); free(v); }
typedef struct { uint32_t g, songs, first; bool exact; } named_t;
static int nearest_name(const void *pa, const void *pb)
{
    const named_t *a = pa, *b = pb;
    if (a->exact != b->exact) return a->exact ? -1 : 1;
    return a->songs != b->songs ? (a->songs > b->songs ? -1 : 1) : a->g < b->g ? -1 : a->g > b->g;
}
static int by_value(const void *a, const void *b) { return strcasecmp(((const find_value_t *)a)->value, ((const find_value_t *)b)->value); }
/* What is typed into Track against one title. Of each kind (the very name, begins so, has it) the first TITLES_MOST in the search's order are kept */
typedef struct { const finder_t *f; const uint8_t *in; const char *typed, *want; size_t len; uint8_t *seen; uint32_t best[3][TITLES_MOST], c[3]; } typed_t;
static int by_u32(const void *a, const void *b) { const uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b; return x < y ? -1 : x > y; }
static void typed_one(typed_t *y, uint32_t p, const char *title)
{
    char have[LIB_TITLE_MAX];
    if (!search_same(title, y->typed)) return;
    text_plain(have, sizeof have, title);
    const int k = !strcmp(have, y->want) ? 0 : !strncmp(have, y->want, y->len) ? 1 : 2;
    uint32_t *b = y->best[k];
    if (y->c[k] < TITLES_MOST) { b[y->c[k]++] = p; return; }
    uint32_t last = 0;
    for (uint32_t i = 1; i < TITLES_MOST; i++) if (b[i] > b[last]) last = i;
    if (p < b[last]) b[last] = p;
}
static void typed_title(void *arg, uint32_t id, const char *title)
{
    typed_t *y = arg;
    const uint32_t p = place(y->f, id);
    if (p == LIB_NONE || p >= y->f->n) return;
    y->seen[p / 8] |= (uint8_t)(1 << p % 8);
    if (y->in[p]) typed_one(y, p, title);
}

find_value_t *finder_values(finder_t *f, const find_term_t *t, int n, find_kind_t of, const char *typed, uint32_t *count)
{
    *count = 0;
    find_value_t *v = NULL;
    uint32_t m = 0;
    if (heard(of)) {                                         /* always the same list, whatever else is chosen; the sound groups with the largest first, as the tags have them */
        const size_t skip = strlen(KIND[of].name) + 1;
        v = calloc(TAGS, sizeof *v);
        for (int k = 0; v && k < TAGS; k++) {
            const char *p = tags_path(k);
            if (!strncmp(p, KIND[of].name, skip - 1) && p[skip - 1] == '/' && (v[m].value = strdup(p + skip))) { v[m].song = LIB_NONE; m++; }
        }
        *count = m;
        return v;
    }
    set_t s;
    if (!through(f, t, n, &s)) return NULL;
    if (of == FK_GENRE && genres(f) && (v = calloc(f->genres + 1, sizeof *v))) {
        for (uint32_t i = 0; i < f->n; i++) if (s.in[i] && f->genre_of[i]) v[f->genre_of[i] - 1].songs++;
        for (uint32_t g = 0; g < f->genres; g++) if (v[g].songs) { const uint32_t songs = v[g].songs; v[m++] = (find_value_t){ strdup(f->genre[g].name), LIB_NONE, songs }; }
        for (uint32_t i = m; i < f->genres; i++) v[i] = (find_value_t){ 0 };
        for (uint32_t i = 0; i < m; i++) if (!v[i].value) { finder_values_free(v, m); set_drop(&s); return NULL; }
        qsort(v, m, sizeof *v, by_value);
    } else if (of == FK_YEAR) {
        uint32_t c;
        year_t *y = years(f, s.in, &c);
        v = y ? calloc(c + 1, sizeof *v) : NULL;
        while (v && c--) { char is[8]; snprintf(is, sizeof is, "%u", y[c].year); if ((v[m].value = strdup(is))) { v[m].song = LIB_NONE; v[m++].songs = y[c].songs; } }      /* the latest first */
        free(y);
    } else if (of == FK_DECK) {
        uint32_t c;
        cand_t *d = decks(f, s.in, &c);
        v = d ? calloc(c + 1, sizeof *v) : NULL;
        for (uint32_t i = 0; v && i < c; i++) if ((v[m].value = strdup(d[i].text))) { v[m].song = LIB_NONE; v[m++].songs = d[i].songs; }
        free(d);
        if (v) qsort(v, m, sizeof *v, by_value);
    } else if (of == FK_FORMAT && (v = calloc((size_t)FORMAT_N, sizeof *v))) {
        for (int k = 0; k < FORMAT_N; k++) {
            uint32_t *ids, c = FORMATS[k] ? library_of_format((uint8_t)k, true, &ids) : (ids = NULL, 0), songs = 0;
            for (uint32_t i = 0; ids && i < c; i++) { const uint32_t p = place(f, ids[i]); songs += p != LIB_NONE && s.in[p]; }
            free(ids);
            if (songs && (v[m].value = strdup(FORMATS[k]))) { v[m].song = LIB_NONE; v[m++].songs = songs; }
        }
        qsort(v, m, sizeof *v, by_value);
    } else if (of == FK_TITLE && typed && *typed) {          /* the very name, then those that begin so, then the others */
        char want[120], have[LIB_TITLE_MAX], title[LIB_TITLE_MAX];
        text_plain(want, sizeof want, typed);
        const size_t len = strlen(want);
        /* The titles are only on the card: they are read as they stand in their table, from first to last, which is all of it once. Asking
         * for each song's by itself read a piece of the table for nearly every song */
        typed_t y = { .f = f, .in = s.in, .typed = typed, .want = want, .len = len, .seen = calloc((f->n + 7) / 8 + 1, 1) };
        uint32_t (*best)[TITLES_MOST] = y.best, *c = y.c;
        library_reading(true);
        if (y.seen) library_titles(typed_title, &y);
        for (uint32_t i = 0; y.seen && i < f->n; i++) {      /* those that the table doesn't have yet: few */
            if (i % 256 == 255 && !on(f)) break;
            if (!s.in[i] || y.seen[i / 8] >> i % 8 & 1) continue;
            typed_one(&y, i, library_title(get(f->id, i), title));
        }
        free(y.seen);
        for (int k = 0; k < 3; k++) {                        /* in the search's order, as before */
            qsort(best[k], c[k], sizeof best[k][0], by_u32);
            for (uint32_t i = 0; i < c[k]; i++) best[k][i] = get(f->id, best[k][i]);
        }
        (void)have;
        v = calloc(TITLES_MOST, sizeof *v);
        for (int k = 0; v && k < 3; k++) for (uint32_t i = 0; i < c[k] && m < TITLES_MOST; i++)
            if ((v[m].value = strdup(library_title(best[k][i], title)))) { v[m].song = best[k][i]; v[m++].songs = 1; }
        library_reading(false);
    } else if ((of == FK_ALBUM || (of == FK_ARTIST && joints(f))) && typed && *typed) {
        const uint32_t groups = of == FK_ARTIST ? joint_artists(f->joint) : f->albums;
        named_t *c = malloc((groups + 1) * sizeof *c);
        uint32_t e = 0;
        char want[120], have[200];
        text_plain(want, sizeof want, typed);
        for (uint32_t g = 0; c && g < groups; g++) {
            const char *name = of == FK_ARTIST ? joint_name(f->joint, g) : f->album[g].count ? album_name(f, g) : "";
            if (!*name || !search_same(name, typed)) continue;
            uint32_t songs = 0, first = LIB_NONE;
            uint32_t lines = 1;
            const uint32_t *line = of == FK_ARTIST ? joint_lines(f->joint, g, &lines) : &g;
            for (uint32_t l = 0; l < lines; l++) {
                const lib_group_t *a = of == FK_ARTIST ? &f->artist[line[l]] : &f->album[g];
                for (uint32_t i = 0; i < a->count; i++) { const uint32_t p = of == FK_ARTIST ? a->first + i : get(f->on_album, a->first + i); if (s.in[p] && !songs++) first = get(f->id, p); }
            }
            if (!songs) continue;
            text_plain(have, sizeof have, library_file_under(name));
            c[e++] = (named_t){ g, songs, first, !strcmp(have, want) };
        }
        if (c) qsort(c, e, sizeof *c, nearest_name);
        v = c ? calloc(e + 1, sizeof *v) : NULL;
        for (uint32_t i = 0; v && i < e; i++) {
            const char *name = of == FK_ARTIST ? joint_name(f->joint, c[i].g) : album_name(f, c[i].g), *who = of == FK_ARTIST ? "" : album_by(f, c[i].g);
            const size_t len = strlen(name) + strlen(who) + 2;
            char *x = malloc(len);
            if (!x) break;
            snprintf(x, len, of == FK_ARTIST ? "%s" : "%s%c%s", name, FIND_BY, who);
            v[m++] = (find_value_t){ x, c[i].first, c[i].songs };
        }
        free(c);
    }
    set_drop(&s);
    *count = v ? m : 0;
    return v;
}

/* ---- one song's parts ---- */
void finder_letter(const songparts_part_t *p, char letter[4], char up[4])
{
    *up = 0;
    if (p->letter < 26) snprintf(letter, 4, "%c", 'A' + p->letter); else snprintf(letter, 4, "%d", p->letter % 999 + 1);
    if (p->form == 1) strcpy(up, "'");
    else if (p->form == 2) strcpy(up, "''");
    else if (p->form > 2) snprintf(up, 4, "%d", p->form % 1000);
}
find_part_t *finder_parts(finder_t *f, uint32_t song, const find_term_t *t, int n, int *count, bool *asked)
{
    *count = 0;
    *asked = false;
    if (!f->sounds && !(f->sounds = sounds_look(f->root))) return NULL;
    uint8_t *rec = sounds_look_get(f->sounds, library_song_key(song), TAG_MODEL);
    if (!rec) return NULL;
    const int parts = songparts_record_parts(rec), k = songparts_record_sounds(rec);
    find_part_t *o = calloc((size_t)parts + 1, sizeof *o);
    float *worst = malloc(((size_t)k + 1) * sizeof *worst);  /* how well a sound fits what it fits least */
    bool *fits = malloc((size_t)k + 1);
    if (!o || !worst || !fits) { free(rec); free(o); free(worst); free(fits); return NULL; }
    for (int j = 0; j < k; j++) { worst[j] = INFINITY; fits[j] = true; }
    for (int j = 0; j < k; j++) {
        const int8_t *v = songparts_record_sound(rec, j);
        uint8_t tags[TAGS];
        bool known = false;
        for (int i = 0; i < n; i++) {
            if (!t[i].text) continue;
            bool fit = false;
            float x = 0;
            if (heard(t[i].kind) && f->fits) {
                if (!known) {                                /* the part alone, as if it were a song */
                    float w[SONGPARTS_SOUND];
                    size_t size;
                    for (int d = 0; d < SONGPARTS_SOUND; d++) w[d] = v[d];
                    const songparts_part_t p = { .from = 0, .to = 30 };
                    const tag_facts_t none = { "", "", "" };
                    uint8_t *one = songparts_record_make(TAG_MODEL, &p, (int[]){ 0 }, 1, w, 1, &size);
                    if (!one || !tags_of(one, &none, tags)) memset(tags, 0, sizeof tags);
                    free(one);
                    known = true;
                }
                char val[300];
                for (const char *q = t[i].text; value(&q, val, sizeof val);) {
                    const int tag = tag_of(t[i].kind, val);
                    if (tag < 0) continue;
                    fit |= (tags[tag] & TAG_FITS) != 0;
                    x = fmaxf(x, (float)(tags[tag] & 0x7f) / 127);
                }
                if (t[i].other) { fit = !fit; x = 1 - x; }
            } else if (similar(t[i].kind) && !t[i].other) {
                const col_t *c = col_of(f, &t[i]);
                if (!c || !c->asks) continue;
                x = -1;
                for (int a = 0; a < c->asks; a++) x = fmaxf(x, songparts_alike(c->ask + a * SONGPARTS_SOUND, v));
                fit = x >= c->near;
            } else continue;
            *asked = true;
            fits[j] &= fit;
            worst[j] = fminf(worst[j], x);
        }
    }
    int best = 0;
    bool some = false;
    for (int j = 0; j < k; j++) { some |= fits[j]; if (worst[j] > worst[best]) best = j; }
    if (!some && k) fits[best] = true;                       /* the song fits, so what comes closest is meant */
    for (int i = 0; i < parts; i++) { const int j = songparts_record_part(rec, i, &o[i].p); o[i].fits = fits[j]; }
    *count = parts;
    free(rec);
    free(worst);
    free(fits);
    return o;
}

/* ---- what a song, an artist or a mood is like ---- */
typedef struct { finder_t *f; const uint8_t *in; uint32_t *n, *usual; } about_t;
static void count_about(void *ctx, int k, const uint8_t *col)
{
    const about_t *a = ctx;
    for (uint32_t i = 0; i < a->f->n; i++) {
        const uint32_t r = get(a->f->row, i);
        if (r == LIB_NONE || !(col[r] & TAG_FITS)) continue;
        a->usual[k]++;
        if (a->in[i]) a->n[k] += a->usual ? 1 : 0;
    }
}
typedef struct { uint32_t n; int k; } most_t;
static int most_first(const void *a, const void *b) { const most_t *x = a, *y = b; return x->n != y->n ? (x->n > y->n ? -1 : 1) : x->k - y->k; }
static find_kind_t kind_of(int tag, const char **rest)
{
    const char *p = tags_path(tag);
    for (int k = 0; k < FK_CHOICES; k++) { const size_t n = strlen(KIND[k].name); if (KIND[k].heard && !strncmp(p, KIND[k].name, n) && p[n] == '/') { *rest = p + n + 1; return (find_kind_t)k; } }
    *rest = p;
    return FK_KINDS;
}
/* The artists of a song, or of all songs of an album (song LIB_NONE): those of their artist lines, then those their titles name */
#define PEOPLE 40
static uint32_t people(finder_t *f, uint32_t song, uint32_t album, find_term_t *out)
{
    enum { WHOLE = 300 };                                    /* an album with more songs isn't one: they have no album, most of the time */
    const uint32_t p = song == LIB_NONE ? LIB_NONE : place(f, song), n = album == LIB_NONE || f->album[album].count > WHOLE ? 0 : f->album[album].count;
    uint32_t o = 0, some;
    if (!joints(f)) return 0;
    #define PERSON(name) do { const char *x = (name); bool had = !*x || o == PEOPLE; for (uint32_t z = 0; !had && z < o; z++) had = !strcasecmp(out[z].text, x); if (!had && (out[o].text = strdup(x))) out[o++].kind = FK_ARTIST; } while (0)
    for (uint32_t i = 0; i < (p == LIB_NONE ? n : 1); i++) {
        const uint32_t at = p == LIB_NONE ? get(f->on_album, f->album[album].first + i) : p;
        const uint32_t *a = joint_of(f->joint, get(f->artist_of, at), &some);
        for (uint32_t k = 0; k < some && *library_text(get(f->id, at), LIB_ARTIST); k++) PERSON(joint_name(f->joint, a[k]));
    }
    char (*title)[LIB_TITLE_MAX] = malloc((n + 1) * sizeof *title), (*name)[CREDIT] = malloc((PEOPLE + 8) * sizeof *name);
    int e = 0;
    if (title && name) {
        library_reading(true);
        for (uint32_t i = 0; i < n; i++) library_title(get(f->id, get(f->on_album, f->album[album].first + i)), title[i]);
        library_reading(false);
        if (p != LIB_NONE) library_title(song, title[n]); else *title[n] = 0;
        for (uint32_t i = 0; i <= n && e < PEOPLE; i++) {
            const int from = e;
            e += credits_of(f->joint, title[i], name + e, 8);
            for (int k = from; k < e; k++) for (uint32_t z = 0; z < n; z++) if (joint_find(f->joint, name[k]) == UINT32_MAX) credits_shorten(name[k], title[z]);
        }
        for (int k = 0; k < e; k++) if (p == LIB_NONE || credits_name(title[n], name[k])) PERSON(name[k]);
    }
    free(title); free(name);
    #undef PERSON
    return o;
}
/* What fits a song, from its own record, as fits.c does it. false: nobody has listened to it */
static bool tags_from(finder_t *f, uint32_t song, uint8_t v[TAGS])
{
    if (!f->fits || !(f->sounds || (f->sounds = sounds_look(f->root)))) return false;
    uint8_t *rec = sounds_look_get(f->sounds, library_song_key(song), TAG_MODEL);
    const tag_facts_t says = { library_text(song, LIB_GENRE), library_text(song, LIB_ALBUM), library_text(song, LIB_ARTIST) };
    const bool ok = rec && tags_of(rec, &says, v);
    free(rec);
    return ok;
}
#ifndef FEW
#define FEW 48
#endif
static uint32_t count_few(finder_t *f, const uint8_t *in, uint32_t *c)      /* how many songs each tag fits; returns how many were listened to */
{
    uint8_t v[TAGS];
    uint32_t n = 0;
    for (uint32_t i = 0; i < f->n; i++) {
        if (!in[i] || get(f->row, i) == LIB_NONE || !tags_from(f, get(f->id, i), v)) continue;
        n++;
        for (int k = 0; k < TAGS; k++) c[k] += (v[k] & TAG_FITS) != 0;
    }
    return n;
}
find_term_t *finder_about(finder_t *f, uint32_t song, const find_term_t *t, int n, uint32_t *count)
{
    enum { MANY = 36 };
    find_term_t *out = calloc(PEOPLE + MANY + 4 + LIB_DECKS + 1, sizeof *out);
    int *tag = malloc(TAGS * sizeof *tag);
    most_t *m = calloc(TAGS, sizeof *m);
    uint32_t o = 0, e = 0, who = 0;
    *count = 0;
    bool ok = out && tag && m;
    for (int k = 0; ok && k < TAGS; k++) tag[k] = k;
    if (ok && !t) {
        const uint32_t p = place(f, song);
        if (p != LIB_NONE) o = who = people(f, song, get(f->album_of, p), out);
        const char *genre = library_text(song, LIB_GENRE);
        if (*genre && (out[o].text = strdup(genre))) out[o++].kind = FK_GENRE;
        char year[8];
        snprintf(year, sizeof year, "%u", library_year(song));
        if (*year != '0' && (out[o].text = strdup(year))) out[o++].kind = FK_YEAR;
        char name[LIB_DECK_NAME];                            /* the devices that have it, where there are others; who and MANY don't count them */
        const uint32_t on = library_decks() ? library_on(song) : 0;
        for (uint32_t i = 0; i <= LIB_DECKS; i++) if (on >> i & 1 && library_deck(i, name) && (out[o].text = strdup(name))) { out[o++].kind = FK_DECK; who++; }
        uint8_t v[TAGS];                                     /* of the tables that would be all */
        if (tags_from(f, song, v)) for (int k = 0; k < TAGS; k++) if (v[k] & TAG_FITS) m[e++] = (most_t){ v[k] & 0x7f, k };
    } else if (ok) {
        set_t s;
        ok = through(f, t, n, &s);
        uint32_t *c = calloc(TAGS * 2, sizeof *c), of = 0, all = 0;
        for (uint32_t i = 0; ok && i < f->n; i++) if (s.in[i]) { all++; of += get(f->row, i) != LIB_NONE; }
        const find_term_t *last = n ? &t[n - 1] : NULL;
        const bool album = last && last->kind == FK_ALBUM, one = album || (last && last->kind == FK_ARTIST);
        if (ok && album && last->text && !last->other && !FIND_IS_WORDS(last->text) && !strchr(last->text, FIND_OR))
            for (uint32_t i = 0; i < f->n; i++) if (s.in[i]) { if (get(f->album_of, i) != LIB_NONE) o = who = people(f, LIB_NONE, get(f->album_of, i), out); break; }
        about_t a = { f, ok ? s.in : NULL, c, c ? c + TAGS : NULL };
        if (ok && c && genres(f)) {                          /* the genres in its files: of an album any, of an artist what a fifth has */
            uint32_t *g = calloc(f->genres + 1, sizeof *g);
            for (uint32_t i = 0; g && i < f->n; i++) if (s.in[i]) g[f->genre_of[i]]++;
            for (int k = 0; g && k < 4; k++) {
                uint32_t best = 0;
                for (uint32_t i = 1; i <= f->genres; i++) if (g[i] && (!best || g[i] > g[best])) best = i;
                if (!best || (!album && g[best] * (one ? 5 : 10) < all)) break;
                g[best] = 0;
                if ((out[o].text = strdup(f->genre[best - 1].name))) out[o++].kind = FK_GENRE;
            }
            free(g);
        }
        bool read = ok && c && of;
        if (read && one && all <= FEW) of = count_few(f, s.in, c);      /* the tables would be read whole for it, 8 MB, and the next question waits */
        else if (read) read = fits_look_read(f->fits, tag, TAGS, count_about, &a);
        if (read && of)
            for (int k = 0; k < TAGS; k++) {
                const bool use = one ? c[k] * (album ? 2u : 3u) >= of : c[k] * 5 >= of && (float)c[k] >= 1.5f * (float)of * (float)c[TAGS + k] / (float)f->heard;
                if (use && c[k]) m[e++] = (most_t){ c[k], k };
            }
        free(c);
        if (ok) set_drop(&s);
    }
    if (ok) qsort(m, e, sizeof *m, most_first);
    for (uint32_t i = 0; ok && i < e && o < who + MANY; i++) {
        const char *rest;
        const find_kind_t k = kind_of(m[i].k, &rest);
        bool had = k == FK_KINDS;
        for (int j = 0; t && j < n; j++) had |= t[j].kind == k && t[j].text && !strcmp(t[j].text, rest);
        if (!had && (out[o].text = strdup(rest))) out[o++].kind = (uint8_t)k;
    }
    free(tag);
    free(m);
    if (!ok) { free(out); return NULL; }
    *count = o;
    return out;
}

bool finder_like(find_term_t *to, uint32_t song, int part)
{
    char t[LIB_TITLE_MAX], v[LIB_TITLE_MAX + 40];
    library_title(song, t);
    for (char *c = t; *c; c++) if ((uint8_t)*c < ' ') *c = ' ';
    int n = snprintf(v, sizeof v, "%016" PRIx64 "%c%s", library_song_key(song), FIND_BY, t);
    if (part >= 0) snprintf(v + n, sizeof v - (size_t)n, "%c%d", FIND_BY, part);
    *to = (find_term_t){ part >= 0 ? FK_PART : FK_LIKE, false, strdup(v) };
    return to->text != NULL;
}
bool finder_known(finder_t *f, uint32_t song)
{
    if (!f->sounds && !(f->sounds = sounds_look(f->root))) return false;
    uint8_t *rec = sounds_look_get(f->sounds, library_song_key(song), TAG_MODEL);
    free(rec);
    return rec != NULL;
}
bool finder_known_any(finder_t *f, const find_term_t *who)
{
    if (!who->text || (who->kind != FK_ARTIST && who->kind != FK_ALBUM)) return false;
    const bool a = who->kind == FK_ARTIST;
    const uint32_t is = a ? artist_who(f, who->text) : 0;
    for (uint32_t g = 0; g < (a ? f->artists : f->albums); g++) {
        if (!(a ? artist_is(f, g, who->text, is) : album_is(f, g, who->text))) continue;
        const lib_group_t *l = a ? &f->artist[g] : &f->album[g];
        for (uint32_t i = 0; i < l->count; i++) if (finder_known(f, get(f->id, a ? l->first + i : get(f->on_album, l->first + i)))) return true;
    }
    return false;
}
uint32_t finder_unheard(finder_t *f, const find_term_t *t, int n, uint32_t *id, uint32_t most)
{
    uint32_t m = 0;
    if (!f->sounds && !(f->sounds = sounds_look(f->root))) return 0;
    for (int k = 0; k < n; k++) {
        if (!similar(t[k].kind) || !t[k].text) continue;
        const char *v = t[k].text;
        const bool who = t[k].kind == FK_NEAR_ARTIST, one = t[k].kind == FK_LIKE || t[k].kind == FK_PART;
        const uint32_t is = who ? artist_who(f, v) : 0, only = one ? place_song(f, library_song_now(strtoull(v, NULL, 16))) : LIB_NONE;
        for (uint32_t g = 0; g < (one ? only != LIB_NONE : who ? f->artists : f->albums) && m < most; g++) {
            if (!one && !(who ? artist_is(f, g, v, is) : album_is(f, g, v))) continue;
            const lib_group_t *a = one ? NULL : who ? &f->artist[g] : &f->album[g];
            for (uint32_t i = 0; i < (a ? a->count : 1) && m < most; i++) {
                const uint32_t s = get(f->id, !a ? only : who ? a->first + i : get(f->on_album, a->first + i));
                uint8_t *rec = sounds_look_get(f->sounds, library_song_key(s), TAG_MODEL);
                if (!rec && !library_scape(s)) id[m++] = s;
                free(rec);
            }
        }
    }
    return m;
}
bool finder_near(find_term_t *to, const find_term_t *who)
{
    *to = (find_term_t){ who->kind == FK_ARTIST ? FK_NEAR_ARTIST : FK_NEAR_ALBUM, false, who->text ? strdup(who->text) : NULL };
    return to->text != NULL;
}
