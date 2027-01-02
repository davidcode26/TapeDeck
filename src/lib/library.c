#include "lib/last_of.h"
#include "library.h"
#include "app/psram.h"
#include "path_names.h"
#include "lib/device.h"
#include "audiofiles/bigfile.h"
#include "streamdb/flow.h"
#include "songid/song_id.h"
#include "audiofiles/media_read.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <time.h>

#ifdef ESP_PLATFORM
#include "board/board.h"
#include "rec/recorder.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#ifdef TD_PLAIN_FILES
#include <dirent.h>
#else
#include "ff.h"
#endif
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
static const char *TAG = "lib";
/* s_lock: the tables. Mostly held briefly, but some read the card with it, so the screen's task doesn't take it: it asks lib/lines.h. s_brief: who has
 * which song and what the decks are called; nothing else is done while it is held, and it is taken last. s_file: writing songs.tbl, its notes and titles.tbl. s_read: reading from them.
 * Taken in this order: s_file, s_lock, s_read. */
#define BIG(n)   heap_caps_malloc(n, MALLOC_CAP_SPIRAM)
#ifdef LIB_SPINLOCKS
/* -DLIB_SPINLOCKS=1: the three locks without FreeRTOS. A search takes s_lock a few times for every song, and a FreeRTOS mutex costs four critical
 * sections each time it is taken and given back, with nobody else wanting it. This one costs a compare-and-swap. Whoever finds it taken tries
 * a little while, as it is mostly free again at once, and then sleeps a tick at a time: so the one holding it isn't hurried as a mutex would
 * hurry it (no priority is lent), and nobody is promised to be next. May be taken again by who has it, as the mutexes may. */
#include <stdatomic.h>
#include "freertos/task.h"
typedef struct { _Atomic(TaskHandle_t) by; int deep; } spin_t;
static spin_t s_lock, s_file, s_read, s_way, s_brief;
static void spin_take(spin_t *m)
{
    const TaskHandle_t me = xTaskGetCurrentTaskHandle();
    if (atomic_load_explicit(&m->by, memory_order_relaxed) == me) { m->deep++; return; }
    for (int tries = 0;; tries++) {
        TaskHandle_t none = NULL;
        if (atomic_compare_exchange_weak_explicit(&m->by, &none, me, memory_order_acquire, memory_order_relaxed)) break;
        if (tries >= 200) vTaskDelay(1);
    }
    m->deep = 1;
}
static void spin_give(spin_t *m) { if (--m->deep == 0) atomic_store_explicit(&m->by, NULL, memory_order_release); }
#define TAKE(m)  spin_take(&(m))
#define GIVE(m)  spin_give(&(m))
#else
static SemaphoreHandle_t s_lock, s_file, s_read, s_way, s_brief;
#define TAKE(m)  do { if (m) xSemaphoreTakeRecursive(m, portMAX_DELAY); } while (0)
#define GIVE(m)  do { if (m) xSemaphoreGiveRecursive(m); } while (0)
#endif
#define LOGI(...) ESP_LOGI(TAG, __VA_ARGS__)
#define MEM_RESERVE (3u * 1024 * 1024)       /* PSRAM left for covers, audio buffers and the screen */
#else
#include <dirent.h>
#include <pthread.h>
#define BIG(n)   malloc(n)
static pthread_mutex_t s_lock, s_file, s_read, s_way, s_brief;       /* real ones here too: the tests look for races */
#ifdef LIB_WATCH                             /* test/ui/test_board.c: who takes those that are held while the card is read? */
void lib_watch(const char *what);
#define TAKE(m)  do { if (&(m) != &s_brief) lib_watch(#m); pthread_mutex_lock(&(m)); } while (0)
#else
#define TAKE(m)  pthread_mutex_lock(&(m))
#endif
#define GIVE(m)  pthread_mutex_unlock(&(m))
#define LOGI(...) do { printf(__VA_ARGS__); putchar('\n'); } while (0)
#endif
#include <errno.h>
#include <time.h>
#include <unistd.h>
#define LOCK()   TAKE(s_lock)
#define UNLOCK() GIVE(s_lock)

#define SONGS_HEAD    0x31535444u   /* "TDS1": Tables/songs.tbl */
#define NOTES_MOST(n) (128 + (n) / 64)    /* so many changes are noted beside it before it is written anew */
#define SORT_ROOM      (64 * 1024)   /* to put the notes in order */
#define INDEX_MAGIC   0x584C4454u   /* "TDLX": index.bin, which was there before the table. Read once more, then gone */
#define INDEX_VERSION 5
#define INDEX_NO_IDS  4             /* without the IDs: they are made of what it has */
#define INDEX_NO_FROM 3             /* the one before didn't have where a song is from: the next scan looks into each file */
#define MAX_DEPTH     8
#define BLOCK         1024          /* songs per table block */
#define MAX_BLOCKS    128           /* 131072 songs */
#define CHUNK         65536         /* string memory is taken in pieces this big */
#define BATCH_MAX     2000          /* new songs are put in their places together while the card is read, and then written down: so many at most */
#define BATCH_MIN     200           /* so many are worth it at any time */
#define BATCH_S       3             /* fewer, in a small library: every few seconds, so that something is to be seen */

#define SERVED_ID     LIB_SERVER_IDS            /* a server's songs have ids from here: the index is numbered without them */
_Static_assert(SERVED_ID == BLOCK * MAX_BLOCKS, "library.h");

enum { F_ART = 1, F_PARTIAL = 2, F_DEAD = 4, F_OURS = 8, F_SERVED = 16, F_TWIN = 32, F_HERE = 64, F_CARD = 128 };      /* TWIN: there is a better file of the same song; HERE: and on the same album. CARD: its path is in songs.tbl */

#define YEAR_UNREAD 0xFFFF   /* its row is from before there were years in them: the next scan looks into the file once more */
/* What the songs of an album have in common, once for all of them. Never changed but for the last two: a song that differs gets another one */
typedef struct {
    const char *artist, *album, *genre, *place, *dir;        /* dir: the folder. All interned: equal text is the same pointer */
    uint32_t sample_rate;
    uint16_t track_total, year;                              /* year: 0: it doesn't say; YEAR_UNREAD: nobody has looked */
    uint8_t  channels, format, from, by;                     /* by: 0, or which deck's song it is that this one borrows: 1 to LIB_DECKS */
    uint32_t songs;                                          /* as of the last one_spelling, which also says how the artist is spelled here */
    _Atomic(const char *) shown;
} shared_t;

/* What is rarely asked for. It is in songs.tbl, with the path and the title; in memory only until it is there. Served: always in memory */
typedef struct {
    song_id_t track;               /* the song: the same for all its files */
    uint64_t  size;
    int64_t   mtime;
    uint64_t  file;                /* this file, by chance; served: 0, or what the deck it is lent by calls it */
    uint32_t  origin;              /* where in songs.tsv the song's first line is; 0: not written yet */
    uint32_t  duration_ms;
    char      text[];              /* the path, and behind its 0 the title */
} rest_t;
typedef struct { song_id_t track; uint64_t size; int64_t mtime; uint64_t file; uint32_t origin, duration_ms; char path[LIB_PATH_MAX], title[LIB_TITLE_MAX]; } more_t;      /* the same, brought here */

/* A song. Changed only with s_lock, and what songs.tbl has of it with s_file, too. With 50,000 of them each byte in here is 50 KB */
typedef struct {
    uint64_t song;                 /* made of all of the track ID: by this songs are compared. Two that are the same by chance are as rare as with hash */
    union { rest_t *rest; uint32_t at; };      /* F_CARD: its row in songs.tbl, from 1; 0: nowhere */
    const shared_t *of;
    uint32_t name;                 /* its row in titles.tbl, from 1; 0: it has none yet */
    uint16_t track_no;             /* how often it was heard isn't here: see heard_of */
    uint8_t  flags, seen;
} entry_t;
#ifdef ESP_PLATFORM
#if UINTPTR_MAX == UINT32_MAX
_Static_assert(sizeof(entry_t) == 24, "docs/SYNC.md counts on it");      /* the file ID and the length are in songs.tbl: see nums_of */
#endif
#endif

static entry_t  *s_blk[2 * MAX_BLOCKS];
static _Atomic uint32_t s_slots, s_served_slots;   /* ids given out */
static uint32_t *s_sorted, *s_titles, s_sorted_cap;   /* in browse order; by title: the living songs that the lists on the card do not have: new or changed ones, and the served */
static uint32_t *s_tracks, s_ntracks;          /* by track ID, the best file first: as of the last find_twins */
static _Atomic uint32_t s_nx, s_n_served;   /* of s_sorted; and how many of them are served */
static _Atomic uint32_t s_listed;              /* living songs that the lists on the card have: they are in none of the three above */
#define COUNT() (s_nx + s_listed)
static _Atomic lib_from_t s_from = LIB_BOTH;
typedef struct chunk { struct chunk *next; size_t used; _Alignas(8) char mem[]; } chunk_t;
static chunk_t  *s_chunk;
typedef struct { void *slot; uint32_t cap, n; } hash_t;
static hash_t    s_paths;                      /* pslot_t: the served songs, and those of the card that paths.tbl has not: see find_path */
static hash_t    s_names;                      /* const char * */
static hash_t    s_shared;                     /* const shared_t * */
static char      s_dir[200], s_index[200];
static uint32_t  s_probes;
static uint32_t  s_saved;                      /* slots that are on the card: in songs.tbl or in its notes */
static bool      s_rewrite;                    /* songs.tbl is missing or of another kind: it is to be written now */
static uint32_t *s_dirty, s_ndirty, s_dirty_cap;       /* songs that changed or went since their row or note was written */
static bool      s_note_all;                   /* nobody knows which any more, or they come from index.bin: a note for every song */
static uint32_t  s_ver;                        /* so many notes there are: each has its number, and of two of a song the later one wins */
static bool      s_was_index;                  /* index.bin is still there */
static uint8_t   s_pass, s_serve_pass;         /* scan number, for entry_t.seen; and of the server's catalogue */
static lib_status_t s_st;

static entry_t *E(uint32_t id) { return &s_blk[id / BLOCK][id % BLOCK]; }
static uint16_t kbps_of(uint64_t size, uint32_t ms) { const uint64_t k = ms ? size * 8 / ms : 0; return k < UINT16_MAX ? (uint16_t)k : UINT16_MAX; }
static uint64_t song_of(const song_id_t *t) { uint64_t h[2]; memcpy(h, t->b, sizeof h); return h[0] ^ h[1]; }
/* A song of another deck is in the tables like one of the card, with an id as those have, but it is a served one: see lending below. Its seen: */
enum { ALSO_HERE = 1, LIMBO = 2 };             /* this card has the song, too, and that one is shown; it came just now, and is in no list yet */
static bool lent(const entry_t *e) { return e->of->by != 0; }
static bool shadow(const entry_t *e) { return lent(e) && e->seen & ALSO_HERE; }
static bool known(uint32_t id) { return id < SERVED_ID ? id < s_slots : id - SERVED_ID < s_served_slots; }
static bool alive(uint32_t id) { return known(id) && !(E(id)->flags & F_DEAD); }
static bool mine(uint32_t id) { return id < SERVED_ID && known(id) && !(E(id)->flags & F_SERVED); }      /* a file of this card */

/* ---- memory ---------------------------------------------------------------------- */
static bool room(uint32_t slots)
{
#ifdef ESP_PLATFORM
    /* a few songs more take next to nothing while their block has room: refused, another deck's list is gone through again at every look */
    if (heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < (slots % BLOCK ? MEM_RESERVE / 3 : MEM_RESERVE)) return false;
#endif
    return slots < BLOCK * MAX_BLOCKS;
}

static void *piece(size_t n, size_t align)       /* stays where it is, and isn't freed by itself */
{
    size_t at = s_chunk ? (s_chunk->used + align - 1) / align * align : 0;
    if (!s_chunk || at + n > CHUNK - sizeof(chunk_t)) {
        chunk_t *c = malloc(CHUNK);
        if (!c) return NULL;
        c->next = s_chunk;
        s_chunk = c;
        at = 0;
    }
    s_chunk->used = at + n;
    return s_chunk->mem + at;
}
static const char *keep(const char *s)
{
    const size_t n = strlen(s) + 1;
    if (n == 1) return "";
    char *d = piece(n, 1);
    return d ? memcpy(d, s, n) : NULL;
}

static uint32_t hash_str(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s) h = (h ^ (uint8_t)*s++) * 16777619u;
    return h;
}

static uint64_t hash_path(const char *s)
{
    uint64_t h = 14695981039346656037ull;
    while (*s) h = (h ^ (uint8_t)*s++) * 1099511628211ull;
    return h;
}

/* makes room for one more in an open-addressed table; rehash puts an old item into the new one */
static bool hash_grow(hash_t *h, size_t item, uint32_t (*hash_of)(const void *))
{
    if ((h->n + 1) * 5 <= h->cap * 4) return true;           /* four of five may be taken: twice as many slots for each more would be memory for nothing */
    uint32_t cap = h->cap ? h->cap * 2 : 1024;
    uint8_t *t = calloc(cap, item), *old = h->slot;
    static const uint8_t zero[8];
    if (!t) return false;
    for (uint32_t i = 0; i < h->cap; i++) {
        if (!memcmp(old + i * item, zero, item)) continue;
        uint32_t j = hash_of(old + i * item) & (cap - 1);
        while (memcmp(t + j * item, zero, item)) j = (j + 1) & (cap - 1);
        memcpy(t + j * item, old + i * item, item);
    }
    free(old);
    h->slot = t;
    h->cap = cap;
    return true;
}

static uint32_t name_hash(const void *p) { return hash_str(*(const char *const *)p); }
typedef struct { uint32_t id1, tag; } pslot_t;    /* id + 1, and the low half of hash_path */
static uint32_t path_hash(const void *p) { return ((const pslot_t *)p)->tag; }

static const char *intern(const char *s)
{
    if (!*s) return "";
    if (!hash_grow(&s_names, sizeof(char *), name_hash)) return NULL;
    const char **t = s_names.slot;
    uint32_t j = hash_str(s) & (s_names.cap - 1);
    for (; t[j]; j = (j + 1) & (s_names.cap - 1)) if (!strcmp(t[j], s)) return t[j];
    const char *k = keep(s);
    if (k) { t[j] = k; s_names.n++; }
    return k;
}

static uint32_t shared_hash(const void *p)
{
    const shared_t *a = *(const shared_t *const *)p;
    const uint32_t v[] = { (uint32_t)(uintptr_t)a->artist, (uint32_t)(uintptr_t)a->album, (uint32_t)(uintptr_t)a->genre, (uint32_t)(uintptr_t)a->place, (uint32_t)(uintptr_t)a->dir,
                           a->sample_rate, (uint32_t)a->track_total << 16 | a->channels, (uint32_t)a->format << 8 | a->from, (uint32_t)a->by << 16 | a->year };
    uint32_t h = 2166136261u;
    for (int i = 0; i < 9; i++) h = (h ^ v[i]) * 16777619u, h ^= h >> 15;
    return h;
}
static bool same_shared(const shared_t *a, const shared_t *b)
{
    return a->artist == b->artist && a->album == b->album && a->genre == b->genre && a->place == b->place && a->dir == b->dir && a->sample_rate == b->sample_rate &&
           a->track_total == b->track_total && a->channels == b->channels && a->format == b->format && a->from == b->from && a->year == b->year && a->by == b->by;
}
/* its strings are interned already */
static const shared_t *share(const shared_t *s)
{
    if (!hash_grow(&s_shared, sizeof(shared_t *), shared_hash)) return NULL;
    const shared_t **t = s_shared.slot;
    uint32_t j = shared_hash(&s) & (s_shared.cap - 1);
    for (; t[j]; j = (j + 1) & (s_shared.cap - 1)) if (same_shared(t[j], s)) return t[j];
    shared_t *n = piece(sizeof *n, _Alignof(shared_t));
    if (!n) return NULL;
    *n = *s;
    n->shown = n->artist;                         /* until one_spelling */
    s_shared.n++;
    return t[j] = n;
}
/* What the card has of it is no longer so: it gets a note with the next writing. Lock held */
static void touch(uint32_t id)
{
    if (id >= SERVED_ID) return;
    if (s_ndirty == s_dirty_cap) {
        uint32_t *d = realloc(s_dirty, (s_dirty_cap + 256) * sizeof *d);
        if (!d) { s_note_all = true; return; }
        s_dirty = d;
        s_dirty_cap += 256;
    }
    s_dirty[s_ndirty++] = id;
}
/* The last changes, for those that count songs (library_changes). Lock held */
static lib_change_t s_chg[64] IN_PSRAM;
static uint32_t     s_nchg;
static void changed(uint32_t id, bool came) { s_chg[s_nchg++ % 64] = (lib_change_t){ id, came }; }

static bool s_twins_old;
static bool path_of(uint32_t id, char *out);
static void was_at(uint32_t id, const char *path);
static void gone(uint32_t id)
{
    entry_t *e = E(id);
    char p[LIB_PATH_MAX];
    if (!(e->flags & F_DEAD) && mine(id) && path_of(id, p)) was_at(id, p);
    if (!(e->flags & F_DEAD)) changed(id, false);
    if (id < SERVED_ID && e->name && !(e->flags & F_DEAD)) { s_listed--; s_twins_old = true; }
    e->flags |= F_DEAD;
    touch(id);
}

/* it came here another way. Lock held */
static void now_from(uint32_t id, uint8_t from)
{
    entry_t *e = E(id);
    shared_t s = *e->of;
    s.from = from;
    const shared_t *n = share(&s);
    if (n) { e->of = n; touch(id); }
}

static void now_year(uint32_t id, uint16_t year)
{
    entry_t *e = E(id);
    shared_t s = *e->of;
    s.year = year;
    const shared_t *n = share(&s);
    if (n) { e->of = n; touch(id); }
}

static uint32_t find_path(const char *path);

/* ---- songs that turned out to be one: Tables/same.notes, a row for each pair, only added to ----
 * Two files that sound the same were given two track IDs before anybody knew. Nothing of them is written anew for that: the pair says
 * that the one song is the other from now on, and whoever reads a track ID is told the one that counts. */
typedef struct { uint64_t from; song_id_t was, to; uint32_t origin; bool noted; } same_t;      /* from: song_of(was). origin: of `to` */
static same_t  *s_same;                           /* in the order of from. Lock held */
static uint32_t s_nsame, s_same_cap;

static same_t *same_of(uint64_t song)
{
    uint32_t lo = 0, hi = s_nsame;
    while (lo < hi) { const uint32_t mid = (lo + hi) / 2; if (s_same[mid].from < song) lo = mid + 1; else hi = mid; }
    return lo < s_nsame && s_same[lo].from == song ? &s_same[lo] : NULL;
}
/* The track ID that counts for this one, and where its song's first line is. Lock held */
static void now_is(song_id_t *t, uint32_t *origin)
{
    for (int i = 0; i < 8 && s_nsame; i++) {      /* a song that became another may become a third */
        const same_t *x = same_of(song_of(t));
        if (!x) return;
        *t = x->to;
        if (origin) *origin = x->origin;
    }
}
static bool same_put(const same_t *x)
{
    same_t *at = same_of(x->from);
    if (at) { const bool noted = at->noted && !memcmp(&at->to, &x->to, sizeof x->to); *at = *x; at->noted = noted && x->noted; return true; }
    if (!memcmp(&x->was, &x->to, sizeof x->to)) return true;
    if (s_nsame == s_same_cap) {
        same_t *t = realloc(s_same, (s_same_cap + 64) * sizeof *t);
        if (!t) return false;
        s_same = t;
        s_same_cap += 64;
    }
    uint32_t i = s_nsame++;
    for (; i && s_same[i - 1].from > x->from; i--) s_same[i] = s_same[i - 1];
    s_same[i] = *x;
    return true;
}

/* ---- the songs: in Tables/songs.tbl, a list of streamdb/flow.h, with what changed since noted beside it ---- */
#define PATH_ROOM sizeof ((lib_track_t *)0)->path
_Static_assert(PATH_ROOM == LIB_PATH_MAX, "library.h");
static flow_list_t *s_tbl;                       /* songs.tbl: a row for each id, in their order. s_read held for it */
static int s_stay;                               /* many will be asked for: the files stay open */

static bool table_name(char *p, size_t cap, const char *name)
{
    const char *slash = strrchr(s_index, '/');
    return snprintf(p, cap, "%.*sTables/%s", slash ? (int)(slash + 1 - s_index) : 0, s_index, name) < (int)cap;
}
static void tbl_close(void) { flow_list_free(s_tbl); s_tbl = NULL; }

typedef struct { song_id_t track; uint64_t file; uint32_t origin; } ids_t;
/* A song's row: its id is the key. First what is asked for most often. A song that is gone has an empty one, so its id stays taken.
 * False: it doesn't fit */
static bool put_row(flow_new_t *to, uint32_t id, uint32_t at, const entry_t *e, const more_t *m)
{
    flow_new(to, id, 1, at);
    if (e->flags & F_DEAD) return true;
    uint64_t t[2];
    memcpy(t, m->track.b, sizeof t);
    flow_add_text(to, m->path);
    flow_add_text(to, m->title);
    flow_add_num(to, m->size);
    flow_add_num(to, lent(e) ? e->of->by : (uint64_t)m->mtime);
    flow_add_num(to, t[0]);
    flow_add_num(to, t[1]);
    flow_add_num(to, m->origin);
    flow_add_num(to, m->file);
    flow_add_num(to, m->duration_ms);
    flow_add_num(to, e->of->sample_rate);
    flow_add_num(to, e->track_no);
    flow_add_num(to, e->of->track_total);
    flow_add_num(to, e->of->channels);
    flow_add_num(to, e->of->format);
    flow_add_num(to, e->flags & (F_ART | F_PARTIAL | F_OURS | F_SERVED));
    flow_add_num(to, e->of->from);
    flow_add_text(to, e->of->artist);
    flow_add_text(to, e->of->album);
    flow_add_text(to, e->of->genre);
    flow_add_text(to, e->of->place);
    flow_add_num(to, e->of->year);
    return !to->full;
}
/* The beginning of a row. then: where it goes on */
static bool row_more(const flow_row_t *r, more_t *m, flow_cols_t *then)
{
    flow_cols_t c = flow_cols(r);
    const char *path = flow_text(&c), *title = flow_text(&c);
    if (c.bad || strlen(path) >= sizeof m->path || strlen(title) >= sizeof m->title) return false;
    strcpy(m->path, path);
    strcpy(m->title, title);
    uint64_t t[2];
    m->size = flow_num(&c);
    m->mtime = (int64_t)flow_num(&c);
    t[0] = flow_num(&c);
    t[1] = flow_num(&c);
    memcpy(m->track.b, t, sizeof t);
    m->origin = (uint32_t)flow_num(&c);
    m->file = flow_num(&c);
    m->duration_ms = (uint32_t)flow_num(&c);
    if (then) *then = c;
    return !c.bad;
}
/* The rest of it, into t */
static bool row_rest(flow_cols_t *c, lib_track_t *t)
{
    t->sample_rate = (uint32_t)flow_num(c);
    t->track_no = (uint16_t)flow_num(c);
    t->track_total = (uint16_t)flow_num(c);
    t->channels = (uint8_t)flow_num(c);
    t->format = (uint8_t)flow_num(c);
    const uint8_t flags = (uint8_t)flow_num(c);
    t->from = (uint8_t)flow_num(c);
    t->has_art = flags & F_ART;
    t->partial = flags & F_PARTIAL;
    t->ours = flags & F_OURS;
    t->served = flags & F_SERVED;
    const char *s[4];
    for (int i = 0; i < 4; i++) s[i] = flow_text(c);
    if (c->bad || strlen(s[0]) >= sizeof t->artist || strlen(s[1]) >= sizeof t->album || strlen(s[2]) >= sizeof t->genre || strlen(s[3]) >= sizeof t->place) return false;
    strcpy(t->artist, s[0]);
    strcpy(t->album, s[1]);
    strcpy(t->genre, s[2]);
    strcpy(t->place, s[3]);
    t->year = c->p < c->end ? (uint16_t)flow_num(c) : YEAR_UNREAD;
    return !c->bad;
}

/* What the table has of the song in that row. s_read held */
static bool read_more(uint32_t id, uint32_t row, more_t *m)
{
    char p[240];
    flow_row_t r;
    if (!s_tbl && !(table_name(p, sizeof p, "songs.tbl") && (s_tbl = flow_list(p)))) return false;
    return flow_list_at(s_tbl, row - 1, &r) && r.key == id && r.len && row_more(&r, m, NULL);
}

/* The lists on the card: the songs in browse order, by title, and by song. n: whose row it is. s_read held for them */
enum { BY_ORDER, BY_TITLE, BY_TRACK, BY_ALBUM, BY_GENRE, BY_FROM, BY_FILE, BY_PATH, LISTS };       /* ALBUM, GENRE, FROM: what those shelves go by. FILE: by file ID, to find one */
static flow_list_t *s_lists[LISTS];
static void lists_close(void) { for (int k = 0; k < LISTS; k++) { flow_list_free(s_lists[k]); s_lists[k] = NULL; } }
static void rest_files(void)                      /* no file stays open between two looks, unless there will be many */
{
    if (s_stay) return;
    flow_list_rest(s_tbl);
    for (int k = 0; k < LISTS; k++) flow_list_rest(s_lists[k]);
}
static void many_reads(bool on) { TAKE(s_read); s_stay += on ? 1 : -1; rest_files(); GIVE(s_read); }

/* All of a song that isn't in its entry. Any of the locks may be held, but it is better if none is: this waits for the card.
 * False: nobody knows, and there are no names in it */
static bool more_of(uint32_t id, more_t *m)
{
    for (int again = 0; again < 3; again++) {     /* the table may be replaced by a new one meanwhile */
        m->path[0] = m->title[0] = 0;
        LOCK();
        const bool ok = known(id), card = ok && E(id)->flags & F_CARD;
        const uint32_t at = card ? E(id)->at : 0;
        if (ok && !card) {
            const rest_t *r = E(id)->rest;
            m->track = r->track;
            m->size = r->size;
            m->mtime = r->mtime;
            m->origin = r->origin;
            m->file = r->file;
            m->duration_ms = r->duration_ms;
            snprintf(m->path, sizeof m->path, "%s", r->text);
            snprintf(m->title, sizeof m->title, "%s", r->text + strlen(r->text) + 1);
            now_is(&m->track, &m->origin);
        }
        UNLOCK();
        if (!card) { if (!ok) memset(m, 0, sizeof *m); return ok; }
        if (!at) break;
        TAKE(s_read);
        const bool got = read_more(id, at, m);
        rest_files();
        GIVE(s_read);
        if (got) { LOCK(); now_is(&m->track, &m->origin); UNLOCK(); return true; }
    }
    memset(m, 0, sizeof *m);
    return false;
}
static bool path_of(uint32_t id, char *out)
{
    more_t m;
    const bool ok = more_of(id, &m);
    memcpy(out, m.path, sizeof m.path);
    return ok;
}

/* ---- where a path is ----
 * No song keeps its path, or a hash of it, in memory. paths.tbl has those of the card: its rows go by folder (the key: hash_path of
 * the folder) and in a folder by file_tag of the name, so a folder's files are beside each other and a scan that goes through a
 * folder in that order reads its rows from first to last. The songs it doesn't have yet, and a server's, are in s_paths. */
static bool listed(uint32_t id);
static uint32_t file_tag(const char *name) { return (uint32_t)(hash_path(name) >> 16); }
static const char *file_name(const char *path) { const char *z = strrchr(path, '/'); return z ? z + 1 : path; }
static uint64_t dir_key(const char *path)        /* of the folder a file is in */
{
    const char *z = strrchr(path, '/');
    uint64_t h = 14695981039346656037ull;
    for (const char *c = path; z && c < z; c++) h = (h ^ (uint8_t)*c) * 1099511628211ull;
    return h;
}
static bool is_path(uint32_t id, const char *path)
{
    char p[LIB_PATH_MAX];
    const entry_t *e = E(id);
    if (!(e->flags & F_CARD)) return !strcmp(e->rest->text, path);
    return path_of(id, p) && !strcmp(p, path);
}
static bool paths_add(uint32_t id, const char *path)
{
    const uint32_t tag = (uint32_t)hash_path(path);
    const pslot_t *t = s_paths.slot;
    for (uint32_t j = tag & (s_paths.cap - 1); s_paths.cap && t[j].id1; j = (j + 1) & (s_paths.cap - 1)) if (t[j].id1 == id + 1 && t[j].tag == tag) return true;
    if (!hash_grow(&s_paths, sizeof(pslot_t), path_hash)) return false;
    pslot_t *h = s_paths.slot;
    uint32_t j = tag & (s_paths.cap - 1);
    while (h[j].id1) j = (j + 1) & (s_paths.cap - 1);
    h[j] = (pslot_t){ id + 1, tag };
    s_paths.n++;
    return true;
}
/* Anew, without those that paths.tbl has now. Lock held */
static void paths_rebuild(void)
{
    char p[LIB_PATH_MAX];
    free(s_paths.slot);
    memset(&s_paths, 0, sizeof s_paths);
    many_reads(true);
    for (uint32_t i = 0; i < s_served_slots; i++) paths_add(SERVED_ID + i, E(SERVED_ID + i)->rest->text);      /* also one that is gone: find_served */
    for (uint32_t i = 0; i < s_slots; i++) {
        const entry_t *e = E(i);
        if (e->flags & F_DEAD || listed(i)) continue;
        if (!(e->flags & F_CARD)) paths_add(i, e->rest->text);
        else if (path_of(i, p)) paths_add(i, p);
    }
    many_reads(false);
}
/* The songs of the card that are gone, and where they were: the last of them. find_gone and library_is_at ask */
#define GONE_MAX 4096
typedef struct { uint64_t hash; uint32_t id; } was_t;
static was_t   *s_was;
static uint32_t s_nwas, s_was_cap;
static void was_at(uint32_t id, const char *path)
{
    if (s_nwas == s_was_cap) {
        if (s_was_cap >= GONE_MAX) { memmove(s_was, s_was + GONE_MAX / 4, (s_nwas - GONE_MAX / 4) * sizeof *s_was); s_nwas -= GONE_MAX / 4; }
        else { was_t *t = realloc(s_was, (s_was_cap + 64) * sizeof *t); if (!t) return; s_was = t; s_was_cap += 64; }
    }
    s_was[s_nwas++] = (was_t){ hash_path(path), id };
}

/* The title, from the list of titles if it is in there: songs that follow each other in it are read together. out: LIB_TITLE_MAX */
static bool row_title(const flow_row_t *r, char *out)         /* the last column of BY_TITLE */
{
    flow_cols_t c = flow_cols(r);
    flow_text(&c); flow_text(&c); flow_text(&c); flow_num(&c); flow_text(&c); flow_num(&c);
    const char *t = flow_text(&c);
    if (c.bad || strlen(t) >= LIB_TITLE_MAX) return false;
    strcpy(out, t);
    return true;
}
static const char *title_of(uint32_t id, char *out)
{
    out[0] = 0;
    LOCK();
    const bool ok = known(id), card = ok && E(id)->flags & F_CARD;
    const uint32_t row = card ? E(id)->name : 0;
    if (ok && !card) { const char *t = E(id)->rest->text; snprintf(out, LIB_TITLE_MAX, "%s", t + strlen(t) + 1); }
    UNLOCK();
    if (!card) return out;
    if (row) {
        flow_row_t r;
        TAKE(s_read);
        bool got = s_lists[BY_TITLE] && flow_list_at(s_lists[BY_TITLE], row - 1, &r) && r.n == id;
        if (got) got = row_title(&r, out);
        rest_files();
        GIVE(s_read);
        if (got) return out;
    }
    more_t m;
    more_of(id, &m);
    memcpy(out, m.title, sizeof m.title);
    return out;
}

/* ---- how often each song was heard, and when last ----
 * Tables/heard.tbl has a row for each song that was played: key: the song, n: how often, at: when last, as library_played's order.
 * It is made anew from the history at each start: library_unheard, then all of the history through library_played, then
 * library_heard_done, and written only if it isn't what it was. What is played after that is in memory until the next start: s_hot. */
#define HEARD_HEAD 0x31484454u                    /* "TDH1" */
typedef struct { uint64_t song; uint32_t plays, heard; } hot_t;
static hot_t      *s_hot;                         /* by song; s_lock */
static uint32_t    s_nhot, s_hot_cap, s_heard_last;
static flow_list_t *s_heard_tbl;                      /* s_read held for it */
#define HEARD_ROOM 8192
static hot_t      *s_heard_rows;                  /* while the history is read: its plays as they come. HEARD_ROOM of them; if there are more: */
static uint32_t    s_nheard;
static flow_out_t *s_heard_in;                    /* all of them, on the card */
static void hearing_ends(void)                    /* lock held */
{
    if (s_heard_in) flow_done(s_heard_in, false);
    s_heard_in = NULL;
    free(s_heard_rows);
    s_heard_rows = NULL;
    s_nheard = 0;
}

static uint32_t hot_at(uint64_t song)
{
    uint32_t lo = 0, hi = s_nhot;
    while (lo < hi) { const uint32_t mid = (lo + hi) / 2; if (s_hot[mid].song < song) lo = mid + 1; else hi = mid; }
    return lo;
}
static void heard_put(uint64_t song, uint32_t plays, uint32_t heard)         /* lock held */
{
    const uint32_t at = hot_at(song);
    if (at == s_nhot || s_hot[at].song != song) {
        if (s_nhot == s_hot_cap) {
            hot_t *more = realloc(s_hot, (s_hot_cap + 64) * sizeof *more);
            if (!more) return;
            s_hot = more;
            s_hot_cap += 64;
        }
        memmove(s_hot + at + 1, s_hot + at, (s_nhot - at) * sizeof *s_hot);
        s_nhot++;
    }
    s_hot[at] = (hot_t){ song, plays, heard };
}
/* all: the table, if it was brought into memory for many of them (heard_table); else it is asked */
static hot_t heard_in(const hot_t *all, uint32_t n, uint64_t song)
{
    hot_t h = { song, 0, 0 };
    LOCK();
    const uint32_t at = hot_at(song);
    const bool hot = at < s_nhot && s_hot[at].song == song;
    if (hot) h = s_hot[at];
    UNLOCK();
    if (hot || !song) return h;
    if (all) {
        uint32_t lo = 0, hi = n;
        while (lo < hi) { const uint32_t mid = (lo + hi) / 2; if (all[mid].song < song) lo = mid + 1; else hi = mid; }
        return lo < n && all[lo].song == song ? all[lo] : h;
    }
    flow_row_t r;
    uint32_t row = 0;
    TAKE(s_read);
    if (s_heard_tbl && flow_list_find(s_heard_tbl, song, "", 0, &row) && flow_list_at(s_heard_tbl, row, &r) && r.key == song) { h.plays = r.n; h.heard = r.at; }
    if (!s_stay) flow_list_rest(s_heard_tbl);
    GIVE(s_read);
    return h;
}
static hot_t heard_of(uint64_t song) { return heard_in(NULL, 0, song); }
static hot_t *heard_table(uint32_t *n)            /* all of it, in its order; malloc'd, NULL: there is none */
{
    char p[240];
    uint32_t head = 0;
    flow_row_t r;
    *n = 0;
    TAKE(s_read);
    const uint32_t rows = s_heard_tbl ? flow_list_rows(s_heard_tbl) : 0;
    GIVE(s_read);
    hot_t *a = rows ? BIG(rows * sizeof *a) : NULL;
    flow_t *f = a && table_name(p, sizeof p, "heard.tbl") ? flow_table(p, &head, sizeof head) : NULL;
    while (f && *n < rows && flow_next(f, &r)) a[(*n)++] = (hot_t){ r.key, r.n, r.at };
    flow_free(f);
    return a;
}
static void heard_open(void)
{
    char p[240];
    TAKE(s_read);
    flow_list_free(s_heard_tbl);
    s_heard_tbl = s_index[0] && table_name(p, sizeof p, "heard.tbl") ? flow_list(p) : NULL;
    GIVE(s_read);
}
static void heard_close(void)
{
    hearing_ends();
    flow_list_free(s_heard_tbl);
    s_heard_tbl = NULL;
    free(s_hot);
    s_hot = NULL;
    s_nhot = s_hot_cap = s_heard_last = 0;
}

static void unlist(uint32_t id);
static bool put_more(uint32_t id, const more_t *m);
/* The file ID and the length of a song. They are not in its entry: what the card has of it is read. Any lock may be held */
static void nums_of(uint32_t id, uint64_t *file, uint32_t *ms)
{
    uint64_t f = 0;
    uint32_t d = 0;
    if (known(id)) {
        const entry_t *e = E(id);
        if (!(e->flags & F_CARD)) { f = e->rest->file; d = e->rest->duration_ms; }
        else { more_t m; if (more_of(id, &m)) { f = m.file; d = m.duration_ms; } }
    }
    if (file) *file = f;
    if (ms) *ms = d;
}
static uint64_t file_of(uint32_t id) { uint64_t f; nums_of(id, &f, NULL); return f; }
static uint32_t ms_of(uint32_t id) { uint32_t d; nums_of(id, NULL, &d); return d; }
/* Both locks held; served: s_lock */
static void set_file(uint32_t id, uint64_t file)
{
    entry_t *e = E(id);
    more_t m;
    if (!(e->flags & F_CARD)) { if (e->rest->file != file) { e->rest->file = file; touch(id); unlist(id); } return; }
    if (more_of(id, &m) && m.file != file) { m.file = file; put_more(id, &m); }
}
/* The file IDs of songs that songs.tbl has and files.tbl has not yet: they wait in memory for the next writing of the lists, and
 * finding a file among them would read the card once for each. Sorted by id; emptied when the lists are written. Takes s_lock */
typedef struct { uint64_t file; uint32_t id; uint16_t kbps; } wfile_t;
static wfile_t *s_wf;
static uint32_t s_nwf, s_wf_cap;
static uint32_t wfile_at(uint32_t id) { uint32_t lo = 0, hi = s_nwf; while (lo < hi) { const uint32_t m = (lo + hi) / 2; if (s_wf[m].id < id) lo = m + 1; else hi = m; } return lo; }
static void wfile_drop(uint32_t id)
{
    const uint32_t at = wfile_at(id);
    if (at < s_nwf && s_wf[at].id == id) { memmove(s_wf + at, s_wf + at + 1, (s_nwf - at - 1) * sizeof *s_wf); s_nwf--; }
}
static void wfile_clear(void) { free(s_wf); s_wf = NULL; s_nwf = s_wf_cap = 0; }
static void waiting(uint32_t id, uint64_t *file, uint16_t *kbps)
{
    LOCK();
    const entry_t *e = E(id);
    wfile_t w = { .id = id };
    if (!(e->flags & F_CARD)) { w.file = e->rest->file; w.kbps = kbps_of(e->rest->size, e->rest->duration_ms); }
    else {
        uint32_t at = wfile_at(id);
        if (at < s_nwf && s_wf[at].id == id) w = s_wf[at];
        else {
            more_t m;
            if (more_of(id, &m)) { w.file = m.file; w.kbps = kbps_of(m.size, m.duration_ms); }
            at = wfile_at(id);                    /* the lock was held all along, but it costs nothing */
            if (s_nwf == s_wf_cap) { const uint32_t cap = s_wf_cap + s_wf_cap / 2 + 256; wfile_t *t = realloc(s_wf, cap * sizeof *t); if (t) { s_wf = t; s_wf_cap = cap; } }
            if (s_nwf < s_wf_cap) { memmove(s_wf + at + 1, s_wf + at, (s_nwf - at) * sizeof *s_wf); s_wf[at] = w; s_nwf++; }
        }
    }
    UNLOCK();
    if (file) *file = w.file;
    if (kbps) *kbps = w.kbps;
}
static uint64_t waiting_file(uint32_t id) { uint64_t f; waiting(id, &f, NULL); return f; }
/* The same with the lock held, for going through all of them: tens of thousands are in memory anyway, when other decks have them */
static uint64_t waits_as(uint32_t id) { return E(id)->flags & F_CARD ? waiting_file(id) : E(id)->rest->file; }
static uint16_t waiting_kbps(uint32_t id) { uint16_t k; waiting(id, NULL, &k); return k; }
static uint32_t s_seen_ms;                    /* the scan's: how long the file is that it looked at last */
static uint64_t s_sum_ms, s_all_ms;           /* what it has added up so far; and what the last whole one had, with what was added since */
static bool     s_summed;                     /* there was one */
/* Is the file as it was when it was read? Lock held */
static bool same_file(uint32_t id, uint64_t size, int64_t mtime, uint32_t *ms)      /* ms: how long it is */
{
    const entry_t *e = E(id);
    more_t m;
    if (!(e->flags & F_CARD)) { if (ms) *ms = e->rest->duration_ms; return e->rest->size == size && e->rest->mtime == mtime; }
    if (!more_of(id, &m)) return false;
    if (ms) *ms = m.duration_ms;
    return m.size == size && m.mtime == mtime;
}
/* Brings back into memory what songs.tbl has of a song, changed: until it is written anew. Both locks held; served: s_lock */
static bool put_more(uint32_t id, const more_t *m)
{
    entry_t *e = E(id);
    if (!(e->flags & F_CARD) && !strcmp(e->rest->text + strlen(e->rest->text) + 1, m->title)) {
        e->rest->track = m->track;
        e->rest->size = m->size;
        e->rest->mtime = m->mtime;
        e->rest->origin = m->origin;
        e->rest->file = m->file;
        e->rest->duration_ms = m->duration_ms;
    } else {
        const size_t p = strlen(m->path) + 1, t = strlen(m->title) + 1;
        rest_t *r = id >= SERVED_ID ? NULL : BIG(sizeof *r + p + t);
        if (!r) return false;
        *r = (rest_t){ .track = m->track, .size = m->size, .mtime = m->mtime, .origin = m->origin, .file = m->file, .duration_ms = m->duration_ms };
        memcpy(r->text, m->path, p);
        memcpy(r->text + p, m->title, t);
        if (!(e->flags & F_CARD)) free(e->rest);
        e->rest = r;
        e->flags &= (uint8_t)~F_CARD;
    }
    wfile_drop(id);
    touch(id);
    song_id_t now = m->track;
    now_is(&now, NULL);
    e->song = song_of(&now);
    unlist(id);
    return true;
}

const char *library_title(uint32_t id, char *out) { return title_of(id, out); }
void library_reading(bool on) { many_reads(on); }
/* Who looks up thousands of songs in the background has the locks nearly all the time, a read of the card each. Somebody waits for the other one,
 * who needs them once a song: 35,000 songs were shuffled in 42 s. s_way is taken before the others, and with none of them held */
void library_first(bool on) { if (on) TAKE(s_way); else GIVE(s_way); }
void library_let_pass(void) { TAKE(s_way); GIVE(s_way); }
/* The folders are in memory: only the names are read, from paths.tbl */
void library_paths(void (*on)(void *arg, uint32_t id, const char *path), void *arg)
{
    char name[LIB_PATH_MAX], path[LIB_PATH_MAX];
    many_reads(true);
    for (uint32_t i = 0, got = 1; got; i++) {
        flow_row_t r;
        uint32_t id = LIB_NONE;
        TAKE(s_read);
        got = s_lists[BY_PATH] && flow_list_at(s_lists[BY_PATH], i, &r);
        if (got) {
            flow_cols_t c = flow_cols(&r);
            flow_num(&c);
            snprintf(name, sizeof name, "%s", flow_text(&c));
            if (!c.bad) id = r.n;
        }
        GIVE(s_read);
        if (id == LIB_NONE) continue;
        LOCK();
        const bool is = listed(id) && r.key == hash_path(E(id)->of->dir) && snprintf(path, sizeof path, "%s/%s", E(id)->of->dir, name) < (int)sizeof path;
        UNLOCK();
        if (is) on(arg, id, path);
    }
    many_reads(false);
}
void library_titles(void (*on)(void *arg, uint32_t id, const char *title), void *arg)
{
    char t[LIB_TITLE_MAX];
    many_reads(true);
    for (uint32_t i = 0, got = 1; got; i++) {
        flow_row_t r;
        uint32_t id = LIB_NONE;
        TAKE(s_read);
        got = s_lists[BY_TITLE] && flow_list_at(s_lists[BY_TITLE], i, &r);
        if (got && row_title(&r, t)) id = r.n;
        GIVE(s_read);
        if (id == LIB_NONE) continue;
        LOCK();
        const bool is = listed(id) && E(id)->name == i + 1;  /* else it is an old line */
        UNLOCK();
        if (is) on(arg, id, t);
    }
    many_reads(false);
}
const char *library_path(uint32_t id, char *out) { path_of(id, out); return out; }
bool library_is_at(uint32_t id, const char *path)          /* also one that is gone */
{
    if (!known(id)) return false;
    LOCK();
    bool is = false;
    if (!mine(id) || !(E(id)->flags & F_DEAD)) is = is_path(id, path);
    else { const uint64_t h = hash_path(path); for (uint32_t i = s_nwas; i-- && !is;) is = s_was[i].id == id && s_was[i].hash == h; }
    UNLOCK();
    return is;
}
uint64_t library_path_hash(uint32_t id) { char p[LIB_PATH_MAX]; return known(id) && path_of(id, p) ? hash_path(p) : 0; }

/* Who has a song: a bit for each place, by the song's id. Of a lent one they are in lent.tbl; of one of the card they are those of the lent
 * one that is the same song, as of the last find_twins */
static uint16_t *s_bits;
static uint32_t s_nbits;
static uint32_t s_decks_on;                                  /* library_decks */
static uint32_t s_on_pass;                                   /* another number: songs of others came into the lists, or went. Who has which, and what the decks are called, isn't in it */
static _Atomic uint32_t s_shadows;                           /* so many lent songs are here as well */
static uint64_t s_lent_ms;                                   /* how long the others are */
static uint32_t s_spare, s_spares;                           /* ids that were nobody's when the songs were loaded, so nothing knows them: lent songs take them */
static bool s_lending, s_lent_new;                           /* their lists are being read; lent.tbl isn't as things are */
static lib_lender_t s_lender[LIB_DECKS];
static char s_deck[LIB_DECKS + 1][LIB_DECK_NAME];
static uint16_t bits_of(uint32_t id) { return id < s_nbits ? s_bits[id] : 0; }
static bool bits_set(uint32_t id, uint16_t to)               /* lock held */
{
    if (bits_of(id) == to) return true;
    if (id >= s_nbits) {
        const uint32_t n = (s_slots > id ? s_slots : id + 1) + 1024;
        uint16_t *b = BIG(n * sizeof *b), *was = s_bits;
        if (!b) return false;
        if (s_nbits) memcpy(b, s_bits, s_nbits * sizeof *b);
        memset(b + s_nbits, 0, (n - s_nbits) * sizeof *b);
        TAKE(s_brief);
        s_bits = b;
        s_nbits = n;
        GIVE(s_brief);
        free(was);
    }
    TAKE(s_brief);
    s_bits[id] = to;
    GIVE(s_brief);
    return true;
}

static void free_all(void)
{
    for (uint32_t i = 0; i < s_slots; i++) if (!(E(i)->flags & F_CARD)) free(E(i)->rest);
    wfile_clear();
    TAKE(s_read);
    tbl_close();
    lists_close();
    heard_close();
    GIVE(s_read);
    s_listed = 0;
    for (uint32_t i = 0; i < 2 * MAX_BLOCKS; i++) { free(s_blk[i]); s_blk[i] = NULL; }
    while (s_chunk) { chunk_t *n = s_chunk->next; free(s_chunk); s_chunk = n; }
    free(s_paths.slot);
    free(s_was); s_was = NULL; s_nwas = s_was_cap = 0;
    free(s_names.slot);
    free(s_shared.slot);
    free(s_sorted);
    free(s_titles);
    memset(&s_paths, 0, sizeof s_paths);
    memset(&s_names, 0, sizeof s_names);
    memset(&s_shared, 0, sizeof s_shared);
    free(s_tracks);
    free(s_dirty);
    free(s_same);
    s_same = NULL;
    s_nsame = s_same_cap = 0;
    s_dirty = NULL;
    s_ndirty = s_dirty_cap = 0;
    s_sorted = NULL;
    s_titles = NULL;
    s_tracks = NULL;
    s_ntracks = 0;
    s_twins_old = true;
    s_slots = s_served_slots = s_nx = s_n_served = s_sorted_cap = 0;
    TAKE(s_brief);
    free(s_bits);
    s_bits = NULL;
    s_nbits = 0;
    GIVE(s_brief);
    s_decks_on = s_shadows = s_spare = s_spares = 0;
    s_lent_ms = 0;
    s_lending = s_lent_new = false;
    memset(s_lender, 0, sizeof s_lender);
}

/* ---- browse order ------------------------------------------------------------------ */
#define file_under library_file_under

static int cmp_str(const char *a, const char *b) { return a == b ? 0 : strcasecmp(file_under(a), file_under(b)); }

/* Where each song is in s_titles, by slot, while something is sorted: so that needs no titles from the card. s_lock held for it */
static uint32_t *s_rank;
static uint32_t slot_of(uint32_t id) { return id < SERVED_ID ? id : s_slots + (id - SERVED_ID); }
static void rank_begin(void)
{
    if (s_rank || !(s_rank = BIG((s_slots + s_served_slots + 1) * sizeof *s_rank))) return;
    memset(s_rank, 0, (s_slots + s_served_slots + 1) * sizeof *s_rank);
    for (uint32_t i = 0; i < s_nx; i++) s_rank[slot_of(s_titles[i])] = i + 1;
}
static void rank_end(void) { free(s_rank); s_rank = NULL; }

static int cmp_title(uint32_t a, uint32_t b)
{
    if (a == b) return 0;
    if (s_rank && s_rank[slot_of(a)] && s_rank[slot_of(b)]) return s_rank[slot_of(a)] < s_rank[slot_of(b)] ? -1 : 1;
    /* two of titles.tbl: its rows are in this order. Their titles from the card, for every two songs of an album without track numbers,
     * took a board 47 s with 36,000 songs, and the lock all the while */
    if (s_rank && !s_rank[slot_of(a)] && !s_rank[slot_of(b)] && E(a)->flags & E(b)->flags & F_CARD && E(a)->name && E(b)->name && E(a)->name != E(b)->name) return E(a)->name < E(b)->name ? -1 : 1;
    char ta[LIB_TITLE_MAX], tb[LIB_TITLE_MAX];
    return cmp_str(title_of(a, ta), title_of(b, tb));
}

static int cmp_album(uint32_t ia, uint32_t ib)
{
    const entry_t *a = E(ia), *b = E(ib);
    int c;
    if ((c = cmp_str(a->of->artist, b->of->artist))) return c;
    if ((c = cmp_str(a->of->album, b->of->album))) return c;
    return a->track_no == b->track_no ? 0 : a->track_no < b->track_no ? -1 : 1;
}
static int cmp_place(uint32_t ia, uint32_t ib)
{
    const entry_t *a = E(ia), *b = E(ib);
    if (a->of->dir != b->of->dir) return strcmp(a->of->dir, b->of->dir);
    return ia < ib ? -1 : ia > ib;                /* in one folder: the one that came first */
}
static int cmp_ids(uint32_t a, uint32_t b)
{
    int c = cmp_album(a, b);
    if (!c) c = cmp_title(a, b);
    return c ? c : cmp_place(a, b);
}

static int cmp_sort(const void *a, const void *b) { return cmp_ids(*(const uint32_t *)a, *(const uint32_t *)b); }

static bool sorted_room(uint32_t more)
{
    if (s_nx + more <= s_sorted_cap) return true;
    uint32_t cap = s_sorted_cap ? s_sorted_cap : 512;
    do cap += cap / 4; while (cap < s_nx + more);
    uint32_t *t = realloc(s_sorted, cap * sizeof *t);
    if (!t) return false;
    s_sorted = t;
    if (!(t = realloc(s_titles, cap * sizeof *t))) return false;
    s_titles = t;
    s_sorted_cap = cap;
    return true;
}

static int cmp_titles(uint32_t a, uint32_t b)
{
    int c = cmp_title(a, b);
    if (!c) c = cmp_album(a, b);
    return c ? c : cmp_place(a, b);
}

/* Puts songs in the order of their titles. Those are brought into memory for it, in the order they have on the card */
typedef struct { uint32_t id; const char *title; } titled_t;
static int cmp_titled(const void *pa, const void *pb)
{
    const titled_t *a = pa, *b = pb;
    int c = cmp_str(a->title, b->title);
    if (!c) c = cmp_album(a->id, b->id);
    return c ? c : cmp_place(a->id, b->id);
}
static int cmp_id(const void *a, const void *b) { const uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b; return x < y ? -1 : x > y; }
static int cmp_sort_titles(const void *a, const void *b) { return cmp_titles(*(const uint32_t *)a, *(const uint32_t *)b); }
static void sort_titles(uint32_t *ids, uint32_t n)
{
    if (n < 2) return;
    chunk_t *mine = NULL;
    titled_t *t = BIG(n * sizeof *t);
    more_t *m = malloc(sizeof *m);
    bool ok = t && m;
    many_reads(true);
    qsort(ids, n, sizeof *ids, cmp_id);
    for (uint32_t i = 0; ok && i < n; i++) {
        more_of(ids[i], m);
        const size_t l = strlen(m->title) + 1;
        if (!mine || mine->used + l > CHUNK - sizeof(chunk_t)) {
            chunk_t *c = malloc(CHUNK);
            if (!c) { ok = false; break; }
            c->next = mine;
            c->used = 0;
            mine = c;
        }
        t[i] = (titled_t){ ids[i], memcpy(mine->mem + mine->used, m->title, l) };
        mine->used += l;
    }
    if (ok) {
        qsort(t, n, sizeof *t, cmp_titled);
        for (uint32_t i = 0; i < n; i++) ids[i] = t[i].id;
    } else qsort(ids, n, sizeof *ids, cmp_sort_titles);       /* no memory: slowly */
    many_reads(false);
    while (mine) { chunk_t *c = mine->next; free(mine); mine = c; }
    free(m);
    free(t);
}

/* where id belongs (or is) among the first n of a sorted list */
static uint32_t place_in(const uint32_t *list, uint32_t n, uint32_t id, int (*cmp)(uint32_t, uint32_t))
{
    uint32_t lo = 0, hi = n;
    many_reads(true);
    while (lo < hi) {
        uint32_t mid = (lo + hi) / 2;
        if (cmp(list[mid], id) < 0) lo = mid + 1; else hi = mid;
    }
    many_reads(false);
    return lo;
}
static uint32_t place(const uint32_t *list, uint32_t id, int (*cmp)(uint32_t, uint32_t)) { return place_in(list, s_nx, id, cmp); }

/* n more, in order, go into a list of `have`. Each finds its place by halving: a title is a look at the card */
static void merge(uint32_t *list, uint32_t have, const uint32_t *in, uint32_t n, int (*cmp)(uint32_t, uint32_t))
{
    many_reads(true);
    while (n) {
        const uint32_t p = place_in(list, have, in[n - 1], cmp);
        memmove(list + p + n, list + p, (have - p) * sizeof *list);
        have = p;
        n--;
        list[p + n] = in[n];
    }
    many_reads(false);
}

static void sorted_insert(uint32_t id)
{
    uint32_t p = place(s_sorted, id, cmp_ids), t = place(s_titles, id, cmp_titles);
    memmove(s_sorted + p + 1, s_sorted + p, (s_nx - p) * sizeof *s_sorted);
    memmove(s_titles + t + 1, s_titles + t, (s_nx - t) * sizeof *s_titles);
    s_sorted[p] = s_titles[t] = id;
    s_nx++;
    s_twins_old = true;
}

/* ---- the lists on the card ------------------------------------------------------------
 * order.tbl, titles.tbl and tracks.tbl have the songs of the card in browse order, by title and by song: what s_sorted, s_titles
 * and s_tracks had of them. A row is made of what the songs are sorted by, so two rows compare as the songs do, and the tables can be
 * searched and merged without a look at the songs. Songs that came or changed since the tables were written are in the three lists
 * in memory, and their rows in the tables, if they have any, are passed over: a song is in the tables if it has a name (entry_t.name,
 * its row in titles.tbl). All three are written together, and say so with the same number at their head. */
#define LISTS_HEAD 0x374C4454u                    /* "TDL7" */
#define LISTS_MOST(n) (32 + (n) / 64)             /* so many songs wait in memory before the lists are written anew */
#define AT_ONCE (64 * 1024)                       /* so much of a table that is read from first to last */
#define RUN_MAX 32                                /* files of one song that are looked at */
static const char *const s_list_file[LISTS] = { "order.tbl", "titles.tbl", "tracks.tbl", "albums.tbl", "genres.tbl", "origins.tbl", "files.tbl", "paths.tbl" };
static uint8_t from_of(uint32_t id);
static void find_twins(void);
static bool in_batch(uint32_t id);
static bool s_lists_bad;                          /* a table couldn't be read: see mend */

static bool listed(uint32_t id) { return id < s_slots && E(id)->name && !(E(id)->flags & F_DEAD); }
static bool lossless(const entry_t *e) { const int f = e->of->format; return f == MF_FLAC || f == MF_WAV || f == MF_ALAC || f == MF_AIFF; }

static bool apart(const entry_t *e) { return e->of->from == FROM_KARAOKE; }                 /* music and voice */

static void add_name(flow_new_t *x, const char *s)           /* as cmp_str reads it */
{
    char b[LIB_TITLE_MAX];
    size_t n = 0;
    for (s = file_under(s); *s && n + 1 < sizeof b; s++) b[n++] = (char)(*s >= 'A' && *s <= 'Z' ? *s + 32 : *s);
    b[n] = 0;
    flow_add_text(x, b);
}

/* of all that the three rows of a song are made of: a row with another one is of the song as it was */
static uint32_t chk_of(const entry_t *e, uint32_t id, uint32_t title_sum)
{
    uint32_t h = title_sum;
#define MIX(v) h = (h ^ (uint32_t)(v)) * 16777619u, h ^= h >> 15
    MIX(hash_str(e->of->artist)); MIX(hash_str(e->of->album)); MIX(hash_str(e->of->dir)); MIX(e->track_no); MIX(e->song); MIX(e->song >> 32);
    MIX(e->flags & F_PARTIAL); MIX(e->of->format); MIX(id); MIX(hash_str(e->of->genre)); MIX(from_of(id));
#undef MIX
    return h;
}

/* What its deck says of a lent song may be new though its names are not: the file's ID is in files.tbl, so that counts, too */
static uint32_t title_sum(uint32_t id, const char *title, uint64_t file) { return hash_str(title) ^ (lent(E(id)) ? (uint32_t)((file ^ file >> 32) * 0x9E3779B1u) : 0); }
static void list_row(int kind, uint32_t id, const char *title, flow_new_t *x)
{
    const entry_t *e = E(id);
    flow_new(x, 0, id, 0);
    if (kind == BY_TRACK) {                       /* cmp_tracks */
        flow_add_num(x, (e->flags & F_SERVED) != 0);
        flow_add_num(x, apart(e));
        flow_add_num(x, (e->flags & F_PARTIAL) != 0);
        flow_add_num(x, !lossless(e));
        flow_add_num(x, (uint64_t)UINT16_MAX - waiting_kbps(id));
        flow_add_num(x, id);
        x->r.key = e->song;
        return;
    }
    if (kind == BY_FILE) { flow_add_num(x, id); x->r.key = waiting_file(id); return; }       /* only songs that wait get a row made here */
    if (kind == BY_PATH) {                        /* find_path */
        char p[LIB_PATH_MAX];
        path_of(id, p);
        flow_add_num(x, file_tag(file_name(p)));
        flow_add_text(x, file_name(p));
        flow_add_num(x, id);
        x->r.key = dir_key(p);
        return;
    }
    if (kind == BY_ALBUM) {                       /* cmp_item of albums: its name, those without one last; a station's is one, else its folder */
        const bool radio = from_of(id) == FROM_RADIO;
        flow_add_num(x, !*e->of->album);
        add_name(x, e->of->album);
        flow_add_num(x, !radio);
        flow_add_text(x, radio ? "" : e->of->dir);
        flow_add_num(x, e->track_no);
        flow_add_num(x, id);
        flow_by_text(x);
        return;
    }
    if (kind == BY_GENRE || kind == BY_FROM) {    /* then as on the shelf of artists */
        if (kind == BY_FROM) flow_add_num(x, from_of(id));
        else { flow_add_num(x, !*e->of->genre); add_name(x, e->of->genre); }
        add_name(x, e->of->artist);
        add_name(x, e->of->album);
        flow_add_num(x, e->track_no);
        flow_add_text(x, e->of->dir);
        flow_add_num(x, id);
        flow_by_text(x);
        return;
    }
    if (kind == BY_TITLE) { add_name(x, title); x->r.at = chk_of(e, id, title_sum(id, title, lent(e) ? waiting_file(id) : 0)); }
    add_name(x, e->of->artist);
    add_name(x, e->of->album);
    flow_add_num(x, e->track_no);
    if (kind == BY_ORDER) add_name(x, title);
    flow_add_text(x, e->of->dir);
    flow_add_num(x, id);
    if (kind == BY_TITLE) flow_add_text(x, title);
    flow_by_text(x);
}

/* The songs of a list in their order: those of the table and those in memory (x, nx of them, in that order), as one. The lock is
 * held from the first to the last look if x is one of the living lists. */
typedef struct {
    int kind;
    const uint32_t *x;
    uint32_t nx, j, i, rows;
    uint32_t ei, ej;                              /* so many of each are before the one given last */
    enum { SHOWN, MINE, TABLED, ALL } of;         /* SHOWN: without the lent ones that are here as well. MINE: the card's. TABLED: all that the tables have */
    bool hr, hx, bad;                             /* bad: the table can't be read */
    flow_new_t r, e;                              /* the table's next row, and the next of those in memory */
} cur_t;

static bool cur_wants(const cur_t *c, uint32_t id)
{
    return c->of == SHOWN ? !shadow(E(id)) : c->of == MINE ? mine(id) : c->of != TABLED || id < SERVED_ID;
}
static cur_t *cur_new(int kind, const uint32_t *x, uint32_t nx, int of)
{
    cur_t *c = malloc(sizeof *c);
    if (!c) return NULL;
    memset(c, 0, offsetof(cur_t, r));
    c->kind = kind;
    c->x = x;
    c->nx = nx;
    c->of = of;
    many_reads(true);
    TAKE(s_read);
    c->rows = s_lists[kind] ? flow_list_rows(s_lists[kind]) : 0;
    GIVE(s_read);
    return c;
}
static void cur_free(cur_t *c) { if (c) many_reads(false); free(c); }
static bool cur_next(cur_t *c, uint32_t *id, const flow_row_t **row);

/* The one before where it stands, and it stands before that one then: cur_next gives it again. A list that is looked at goes both ways */
static bool cur_prev(cur_t *c, uint32_t *id)
{
    uint32_t i = c->ei, j = c->ej;
    c->hr = c->hx = false;
    {
        bool hr = false, hx = false;
        uint32_t ti = i, tj = j;
        while (!hr && ti) {
            flow_row_t r;
            TAKE(s_read);
            const bool got = s_lists[c->kind] && ti <= c->rows && flow_list_at(s_lists[c->kind], ti - 1, &r) && r.len <= FLOW_TEXT;
            if (got) { c->r.r = r; memcpy(c->r.text, r.text, r.len); c->r.r.text = c->r.text; }
            GIVE(s_read);
            if (!got) { c->bad = s_lists_bad = true; ti = 0; break; }
            hr = listed(c->r.r.n) && (c->kind != BY_TITLE || E(c->r.r.n)->name == ti) && cur_wants(c, c->r.r.n);
            if (!hr) ti--;
        }
        while (!hx && tj) {
            char t[LIB_TITLE_MAX];
            const uint32_t x = c->x[tj - 1];
            if (E(x)->flags & F_DEAD || !cur_wants(c, x)) { tj--; continue; }
            list_row(c->kind, x, c->kind > BY_TITLE ? "" : title_of(x, t), &c->e);
            hx = true;
        }
        if (!hr && !hx) { c->i = c->ei = 0; c->j = c->ej = 0; return false; }
        const bool tbl = hr && (!hx || flow_order(&c->r.r, &c->e.r) > 0);          /* the later one */
        if (tbl) { i = ti - 1; j = tj; } else { i = ti; j = tj - 1; }
        *id = tbl ? c->r.r.n : c->e.r.n;
    }
    c->i = c->ei = i;
    c->j = c->ej = j;
    return true;
}

static bool cur_next(cur_t *c, uint32_t *id, const flow_row_t **row)
{
    while (!c->hr && c->i < c->rows) {
        flow_row_t r;
        TAKE(s_read);
        const bool got = s_lists[c->kind] && flow_list_at(s_lists[c->kind], c->i, &r) && r.len <= FLOW_TEXT;
        if (got) { c->r.r = r; memcpy(c->r.text, r.text, r.len); c->r.r.text = c->r.text; }
        GIVE(s_read);
        if (!got) { c->bad = s_lists_bad = true; c->rows = c->i; break; }
        c->i++;
        c->hr = listed(c->r.r.n) && (c->kind != BY_TITLE || E(c->r.r.n)->name == c->i) && cur_wants(c, c->r.r.n);
    }
    while (!c->hx && c->j < c->nx) {
        char t[LIB_TITLE_MAX];
        const uint32_t x = c->x[c->j++];
        if (E(x)->flags & F_DEAD || !cur_wants(c, x)) continue;
        list_row(c->kind, x, c->kind > BY_TITLE ? "" : title_of(x, t), &c->e);
        c->hx = true;
    }
    if (!c->hr && !c->hx) return false;
    const bool tbl = c->hr && (!c->hx || flow_order(&c->r.r, &c->e.r) <= 0);
    const flow_new_t *o = tbl ? &c->r : &c->e;
    if (tbl) { c->hr = false; c->ei = c->i; } else { c->hx = false; c->ej = c->j; }
    *id = o->r.n;
    if (row) *row = &o->r;
    return true;
}

/* The songs that wait in memory, in the order of one of the later lists: nobody keeps them so, they are sorted when they are needed.
 * Lock held; none of them is dead */
static int s_kind_cmp;
static int cmp_kind(const void *a, const void *b)
{
    static flow_new_t x IN_PSRAM, y IN_PSRAM;
    if (s_kind_cmp == BY_PATH) {                  /* by folder without reading the card: only two of one folder need their names */
        const uint64_t ka = hash_path(E(*(const uint32_t *)a)->of->dir), kb = hash_path(E(*(const uint32_t *)b)->of->dir);
        if (ka != kb) return ka < kb ? -1 : 1;
    }
    list_row(s_kind_cmp, *(const uint32_t *)a, "", &x);
    list_row(s_kind_cmp, *(const uint32_t *)b, "", &y);
    return flow_order(&x.r, &y.r);
}
static void sort_kind(int kind, uint32_t *x, uint32_t n) { if (kind >= BY_ALBUM && n > 1) { s_kind_cmp = kind; qsort(x, n, sizeof *x, cmp_kind); } }

/* Songs that are in no list go into s_sorted and s_titles. Lock held, or nobody else is there yet */
static void fill_extras_with(const uint32_t *ids, uint32_t n)
{
    if (!n) return;
    if (!sorted_room(n)) { s_st.full = true; return; }
    memcpy(s_sorted + s_nx, ids, n * sizeof *ids);
    memcpy(s_titles + s_nx, ids, n * sizeof *ids);
    s_nx += n;
    sort_titles(s_titles, s_nx);
    rank_begin();
    qsort(s_sorted, s_nx, sizeof *s_sorted, cmp_sort);
    rank_end();
    s_twins_old = true;
}
/* Every living song of the tables that they don't have in the lists: none of them is in memory */
static void fill_extras(void)
{
    uint32_t n = 0, k = 0;
    for (uint32_t i = 0; i < s_slots; i++) n += !(E(i)->flags & F_DEAD) && !E(i)->name && !in_batch(i);
    uint32_t *ids = n ? BIG(n * sizeof *ids) : NULL;
    if (!ids) { s_st.full = s_st.full || n; return; }
    for (uint32_t i = 0; i < s_slots; i++) if (!(E(i)->flags & F_DEAD) && !E(i)->name && !in_batch(i)) ids[k++] = i;
    fill_extras_with(ids, k);
    free(ids);
}

/* The tables are of no use any more: all their songs come into memory, as at first. Lock held; the lists in memory have none of the card's */
static void lists_drop(void)
{
    char p[240];
    TAKE(s_read);
    lists_close();
    GIVE(s_read);
    for (int k = 0; k < LISTS; k++) if (table_name(p, sizeof p, s_list_file[k])) remove(p);
    for (uint32_t i = 0; i < s_slots; i++) E(i)->name = 0;
    s_listed = 0;
    paths_rebuild();
}

/* Lent songs that are in no table wait for the next library_lend_done, which has the tables written from the card: putting tens of thousands in order
 * in memory would read each of them again and again. Lock held */
static _Atomic bool s_lent_wait;
static void lent_wait(void)
{
    for (uint32_t i = 0; i < s_slots; i++) if (!E(i)->name && !(E(i)->flags & F_DEAD) && lent(E(i))) { E(i)->seen |= LIMBO; s_lent_wait = true; }
}

/* A table couldn't be read. The songs are still known: they all come into memory and are put in order again, and the tables are
 * written anew from there. Until then a list may have been short. Lock held */
static void mend(void)
{
    for (int k = 0; k < LISTS; k++) if (s_lists[k] && flow_list_bad(s_lists[k])) s_lists_bad = true;
    if (!s_lists_bad) return;
    s_lists_bad = false;
    uint32_t a = 0, b = 0;
    for (uint32_t i = 0; i < s_nx; i++) {
        if (s_sorted[i] >= SERVED_ID) s_sorted[a++] = s_sorted[i];
        if (s_titles[i] >= SERVED_ID) s_titles[b++] = s_titles[i];
    }
    s_nx = a;
    lists_drop();
    lent_wait();
    fill_extras();
}

/* A song that the tables have is no longer what its rows say. Lock held */
static void unlist(uint32_t id)
{
    if (id >= SERVED_ID || !listed(id)) return;
    char p[LIB_PATH_MAX];
    E(id)->name = 0;
    s_listed--;
    if (path_of(id, p)) paths_add(id, p);
    if (sorted_room(1)) sorted_insert(id); else { gone(id); s_st.full = true; }
}

/* Which songs the tables have, when the songs are loaded. sums: title_sum of each, by id */
static void lists_load(const uint32_t *sums)
{
    char p[240];
    uint32_t head[LISTS][2] = { { 0 } }, rows[LISTS] = { 0 };
    bool ok = sums != NULL;
    for (int k = 0; ok && k < LISTS; k++) {
        flow_t *f = table_name(p, sizeof p, s_list_file[k]) ? flow_read(p, head[k], sizeof head[k], k == BY_TITLE ? AT_ONCE : 4096) : NULL;
        flow_row_t r;
        ok = f && head[k][0] == LISTS_HEAD && head[k][1] == head[0][1];
        /* Only the rows of the titles are needed now. Those of the others are looked at when they are asked for, and if they are damaged then, mend() */
        while (ok && k == BY_TITLE && flow_next(f, &r)) {
            rows[k]++;
            if (r.n >= s_slots || E(r.n)->flags & F_DEAD || E(r.n)->name || r.at != chk_of(E(r.n), r.n, sums[r.n])) continue;
            E(r.n)->name = rows[k];
            s_listed++;
        }
        ok = ok && (k != BY_TITLE || flow_ok(f));
        flow_free(f);
        TAKE(s_read);
        ok = ok && (s_lists[k] = flow_list(p)) != NULL;
        GIVE(s_read);
        if (ok && k != BY_TITLE) rows[k] = flow_list_rows(s_lists[k]);
        ok = ok && rows[k] == rows[0] && rows[k] == flow_list_rows(s_lists[k]);
    }
    if (!ok) lists_drop(); else paths_rebuild();
}

/* The rows of songs that are in no table yet, one after the other: each is made once, and the songs are gone through as songs.tbl has them */
typedef struct { const uint32_t *x; uint32_t n, i; int kind; flow_new_t row; } wait_t;
static size_t sort_room(size_t want);
static bool wait_next(void *arg, flow_row_t *r)
{
    wait_t *w = arg;
    char t[LIB_TITLE_MAX];
    while (w->i < w->n) {
        const uint32_t id = w->x[w->i++];
        if (E(id)->flags & F_DEAD) continue;
        list_row(w->kind, id, w->kind > BY_TITLE ? "" : title_of(id, t), &w->row);
        *r = w->row.r;
        return true;
    }
    return false;
}

/* Writes the tables anew, with the songs that waited in memory in their places and without those that are gone: each table is
 * read once from first to last on the way.
 *
 *     the table ─────────────── merge ── the new table          for each kind
 *     songs that wait ── sort ──┘
 *
 * more: others that are in no list yet. Nothing is sorted in memory but for what flow_sort has room for, so it may be all songs of a large library.
 * s_file held. False: they stay as they were */
static bool relist(const uint32_t *more, uint32_t n_more)
{
    char p[LISTS][240], dir[240], tmp[250];
    const uint32_t head[2] = { LISTS_HEAD, (uint32_t)file_id_random() };
    uint32_t rows[LISTS] = { 0 }, n = 0, id;
    flow_out_t *o[LISTS] = { 0 };
    bool ok = s_index[0] != 0 && table_name(tmp, sizeof tmp, "lists.sort"), bad = false;
    wait_t *w = malloc(sizeof *w);
    LOCK();
    uint32_t *x = BIG((s_nx + n_more + 1) * sizeof *x);
    for (uint32_t i = 0; x && i < s_nx; i++) if (s_sorted[i] < SERVED_ID && !(E(s_sorted[i])->flags & F_DEAD)) x[n++] = s_sorted[i];
    UNLOCK();
    ok = ok && x && w;
    if (ok && n_more) memcpy(x + n, more, n_more * sizeof *x);
    if (ok) qsort(x, n += n_more, sizeof *x, cmp_id);
    if (ok && table_name(dir, sizeof dir, "x")) { *strrchr(dir, '/') = 0; mkdir(dir, 0777); }
    const size_t want = (size_t)n * 200, room = want < 16384 ? 16384 : sort_room(want);
    for (int k = 0; ok && k < LISTS; k++) {
        ok = table_name(p[k], sizeof p[k], s_list_file[k]) && (o[k] = flow_out_list(p[k], head, sizeof head)) != NULL;
        cur_t *c = ok ? cur_new(k, NULL, 0, TABLED) : NULL;
        *w = (wait_t){ .x = x, .n = n, .kind = k };
        flow_t *f = c ? flow_sort(flow_calls(wait_next, w), room, tmp) : NULL;
        if (c && !f && room > SORT_ROOM) { w->i = 0; f = flow_sort(flow_calls(wait_next, w), SORT_ROOM, tmp); }
        const flow_row_t *t = NULL;
        flow_row_t new;
        ok = f != NULL;
        bool ht = ok && cur_next(c, &id, &t), hn = ok && flow_next(f, &new);
        while (ok && (ht || hn)) {
            const bool tbl = ht && (!hn || flow_order(t, &new) <= 0);
            ok = flow_put(o[k], tbl ? t : &new);
            rows[k]++;
            if (tbl) ht = cur_next(c, &id, &t); else hn = flow_next(f, &new);
        }
        ok = ok && flow_ok(f);
        flow_free(f);
        if (c && c->bad) ok = false, bad = true;
        cur_free(c);
        ok = ok && rows[k] == rows[0];
    }
    free(w);
    free(x);
    LOCK();
    TAKE(s_read);
    if (ok) {
        lists_close();
        for (int k = 0; k < LISTS; k++) { ok = flow_done(o[k], ok) && ok; o[k] = NULL; }
        for (int k = 0; ok && k < LISTS; k++) ok = (s_lists[k] = flow_list(p[k])) != NULL;
        GIVE(s_read);
        for (uint32_t i = 0; i < s_slots; i++) E(i)->name = 0;
        s_listed = 0;
        many_reads(true);
        for (uint32_t i = 0; ok && i < rows[BY_TITLE]; i++) {
            flow_row_t t;
            TAKE(s_read);
            ok = flow_list_at(s_lists[BY_TITLE], i, &t);
            GIVE(s_read);
            if (ok && t.n < s_slots && !(E(t.n)->flags & F_DEAD)) { entry_t *e = E(t.n); e->name = i + 1; if (lent(e)) e->seen &= (uint8_t)~LIMBO; s_listed++; }
        }
        many_reads(false);
        if (ok) {                                 /* they are in the tables now */
            uint32_t a = 0, b = 0;
            for (uint32_t i = 0; i < s_nx; i++) {
                if (s_sorted[i] >= SERVED_ID || !(listed(s_sorted[i]) || E(s_sorted[i])->flags & F_DEAD)) s_sorted[a++] = s_sorted[i];
                if (s_titles[i] >= SERVED_ID || !(listed(s_titles[i]) || E(s_titles[i])->flags & F_DEAD)) s_titles[b++] = s_titles[i];
            }
            s_nx = a;
            s_twins_old = true;
            wfile_clear();                        /* files.tbl has them now */
            paths_rebuild();
        } else bad = true;
    } else {
        for (int k = 0; k < LISTS; k++) if (o[k]) flow_done(o[k], false);
        GIVE(s_read);
    }
    if (bad) { s_lists_bad = true; mend(); }
    UNLOCK();
    return ok;
}

/* The songs that are called so, any case, and by this artist if one is given: each is shown to fn until it says false. Lock held */
static void called_so(const char *title, const char *artist, bool (*fn)(uint32_t id, void *arg), void *arg)
{
    flow_new_t *x = malloc(sizeof *x);
    char t[LIB_TITLE_MAX];
    if (!x) return;
    mend();
    flow_new(x, 0, 0, 0);
    add_name(x, title);
    if (artist) add_name(x, artist);
    flow_by_text(x);
    many_reads(true);
    uint32_t lo = 0, hi = s_nx, at = 0;
    bool more = true;
    while (lo < hi) {
        const uint32_t mid = (lo + hi) / 2;
        const int c = cmp_str(title_of(s_titles[mid], t), title);
        if (c < 0 || (!c && artist && cmp_str(E(s_titles[mid])->of->artist, artist) < 0)) lo = mid + 1; else hi = mid;
    }
    for (; more && lo < s_nx && !cmp_str(title_of(s_titles[lo], t), title) && (!artist || !cmp_str(E(s_titles[lo])->of->artist, artist)); lo++)
        if (!(E(s_titles[lo])->flags & F_DEAD)) more = fn(s_titles[lo], arg);
    TAKE(s_read);
    const bool has = more && s_lists[BY_TITLE] && flow_list_find(s_lists[BY_TITLE], x->r.key, x->text, x->r.len, &at);
    GIVE(s_read);
    for (; has && more; at++) {
        flow_row_t r;
        TAKE(s_read);
        const bool same = flow_list_at(s_lists[BY_TITLE], at, &r) && r.len >= x->r.len && !memcmp(r.text, x->text, x->r.len);
        const uint32_t id = same ? r.n : LIB_NONE;
        GIVE(s_read);
        if (!same) break;
        if (listed(id) && E(id)->name == at + 1) more = fn(id, arg);
    }
    many_reads(false);
    free(x);
}

/* Takes a new song into the tables and returns its id. Call with the lock held.
 * LATER: it is in neither order yet, and there is room for it. at: its row in songs.tbl, or 0. */
typedef enum { AT_END, IN_ORDER, LATER } take_how_t;
static uint32_t take_as(const lib_track_t *t, take_how_t how, uint32_t at, uint32_t as)       /* as: the id it has, which nothing else took */
{
    char dir[LIB_PATH_MAX];
    const size_t p = strlen(t->path) + 1, n = strlen(t->title) + 1;
    const char *slash = strrchr(t->path, '/');
    snprintf(dir, sizeof dir, "%.*s", slash ? (int)(slash - t->path) : 0, t->path);
    const bool far = t->served && t->mtime > LIB_DECKS;      /* a music server's; else another deck's */
    entry_t e = { .track_no = t->track_no,
                  .flags = (uint8_t)((t->has_art ? F_ART : 0) | (t->partial ? F_PARTIAL : 0) | (t->ours ? F_OURS : 0) | (t->served ? F_SERVED : 0) | (at ? F_CARD : 0)), .seen = far ? s_serve_pass : t->served ? 0 : s_pass };
    shared_t of = { .sample_rate = t->sample_rate, .track_total = t->track_total, .year = t->year, .channels = t->channels, .format = t->format,
                    .from = t->served ? t->format == MF_OPUS && t->album[media_album_len(t->album)] ? FROM_KARAOKE : FROM_SERVER : t->format == MF_SCAPE ? FROM_SCAPE : t->from, .by = t->served && !far ? (uint8_t)t->mtime : 0 };      /* older indexes have them as imported */
    _Atomic uint32_t *slots = far ? &s_served_slots : &s_slots;
    const uint32_t id = as != LIB_NONE ? as : *slots + (far ? SERVED_ID : 0);
    entry_t **b = &s_blk[id / BLOCK % (2 * MAX_BLOCKS)];
    if (!room(*slots) || !sorted_room(1) ||
        (!*b && !(*b = malloc(BLOCK * sizeof **b))) || !(of.dir = intern(dir)) ||
        !(of.artist = intern(t->artist)) || !(of.album = intern(t->album)) || !(of.genre = intern(t->genre)) || !(of.place = intern(t->place)) || !(e.of = share(&of)) ||
        !(at || (e.rest = far ? piece(sizeof(rest_t) + p + n, _Alignof(rest_t)) : BIG(sizeof(rest_t) + p + n)))) {
        if (!t->served) s_st.full = true;
        return LIB_NONE;
    }
    if (at) e.at = at;
    else {
        *e.rest = (rest_t){ .size = t->size, .mtime = t->mtime, .duration_ms = t->duration_ms };
        memcpy(e.rest->text, t->path, p);
        memcpy(e.rest->text + p, t->title, n);
    }
    if (as != LIB_NONE) wfile_drop(id);
    if (as != LIB_NONE && !(E(id)->flags & F_CARD)) free(E(id)->rest);      /* the place of a song that is gone: what that one had kept */
    *E(id) = e;
    if (as == LIB_NONE) ++*slots;
    if (!at && !paths_add(id, t->path)) s_st.full = true;         /* those the card has are put in when it is known which are listed */
    if (how == IN_ORDER) sorted_insert(id);
    else if (how == AT_END) s_sorted[s_nx++] = id;
    changed(id, true);
    return id;
}
static uint32_t take(const lib_track_t *t, take_how_t how, uint32_t at) { return take_as(t, how, at, LIB_NONE); }

/* The next id is taken by nothing: of a song that is gone */
static const shared_t k_nothing = { .artist = "", .album = "", .genre = "", .place = "", .dir = "", .shown = "" };
static bool hole(void)
{
    entry_t **b = &s_blk[s_slots / BLOCK % MAX_BLOCKS];
    if (!room(s_slots) || (!*b && !(*b = malloc(BLOCK * sizeof **b)))) return false;
    *E(s_slots++) = (entry_t){ .of = &k_nothing, .flags = F_DEAD | F_CARD };
    return true;
}

static void drop_dead(void)                      /* lock held */
{
    uint32_t n = 0, m = 0, served = 0;
    for (uint32_t i = 0; i < s_nx; i++) {
        const uint8_t f = E(s_sorted[i])->flags;
        if (!(f & F_DEAD)) { served += s_sorted[i] >= SERVED_ID; s_sorted[n++] = s_sorted[i]; }
        if (!(E(s_titles[i])->flags & F_DEAD)) s_titles[m++] = s_titles[i];
    }
    s_nx = n;
    s_n_served = served;
    s_twins_old = true;
}

/* ---- one song, several files ---- */
static bool named(const entry_t *e, const char *title)        /* not something the recorder made up */
{
    return e->of->artist[0] && title[0] && strcmp(e->of->artist, "Unknown Artist") && strcmp(e->of->artist, "Microphones") &&
           !(!strncmp(title, "Track ", 6) && strspn(title + 6, "0123456789") == strlen(title + 6));
}

static bool same_names(uint32_t a, uint32_t b) { return !cmp_str(E(a)->of->artist, E(b)->of->artist) && !cmp_str(E(a)->of->album, E(b)->of->album) && !cmp_title(a, b); }
static bool as_long(uint32_t ia, uint32_t ib) { const uint32_t a = ms_of(ia), b = ms_of(ib); return a <= b + 3000 && b <= a + 3000; }
static bool no_track(const entry_t *e) { return !e->song; }

/* Its song is that of another file */
static bool join_song(uint32_t id, const more_t *with)
{
    more_t m;
    if (!more_of(id, &m)) return false;
    m.track = with->track;
    m.origin = with->origin;
    return put_more(id, &m);
}
static void set_track(uint32_t id, const song_id_t *track, uint32_t origin)
{
    more_t m;
    if (!more_of(id, &m)) return;
    m.track = *track;
    m.origin = origin;
    put_more(id, &m);
}

/* The album a song is of: a karaoke copy is the same song as the one it was made from */
static const char *album_of(const entry_t *e, char *b)
{
    snprintf(b, LIB_TITLE_MAX, "%.*s", apart(e) ? (int)media_album_len(e->of->album) : LIB_TITLE_MAX, e->of->album);
    return b;
}

/* one of the same names that is the same song: the first such */
typedef struct { uint32_t id; } twin_t;
static bool twin_of(uint32_t other, void *arg)
{
    const twin_t *w = arg;
    const entry_t *e = E(w->id), *b = E(other);
    more_t m;
    char x[LIB_TITLE_MAX], y[LIB_TITLE_MAX];
    if (other == w->id || cmp_str(album_of(b, x), album_of(e, y))) return true;
    if (no_track(b) || b->of->format == MF_SCAPE || (b->flags & F_OURS && b->of->from == FROM_LIVE)) return true;
    if (!(b->song == e->song || (!((b->flags | e->flags) & F_PARTIAL) && as_long(other, w->id)))) return true;
    if (more_of(other, &m)) join_song(w->id, &m);
    return false;
}

/* Which song it is. Those of the same names are looked at. when: as in its tags */
static void give_track(uint32_t id, const char *when)
{
    const entry_t *e = E(id);
    more_t m;
    char al[LIB_TITLE_MAX];
    if (!more_of(id, &m)) return;
    const bool ours = e->flags & F_OURS, name = named(e, m.title);
    if (!ours || (name && e->of->from != FROM_LIVE)) when = "";                    /* two takes of one song by its name are two recordings */
    const bool chance = e->of->format == MF_SCAPE || !(name || when[0] || (ours && m.title[0] == '2' && m.title[4] == '-') || e->flags & F_SERVED);
    if (chance) song_id_random(&m.track);
    else song_id_of(&m.track, m.title, name || !(e->flags & F_SERVED) ? e->of->artist : m.path, album_of(e, al), when, m.duration_ms);
    if (!put_more(id, &m) || chance || !name || when[0]) return;
    /* the length may just have been rounded the other way */
    twin_t w = { .id = id };
    called_so(m.title, e->of->artist, twin_of, &w);
}

static int cmp_tracks(const void *pa, const void *pb)
{
    const uint32_t ia = *(const uint32_t *)pa, ib = *(const uint32_t *)pb;
    const entry_t *a = E(ia), *b = E(ib);
    if (a->song != b->song) return a->song < b->song ? -1 : 1;
    if ((a->flags ^ b->flags) & F_SERVED) return a->flags & F_SERVED ? 1 : -1;
    if (apart(a) != apart(b)) return apart(a) ? 1 : -1;
    if ((a->flags ^ b->flags) & F_PARTIAL) return a->flags & F_PARTIAL ? 1 : -1;
    const bool la = lossless(a), lb = lossless(b);
    if (la != lb) return la ? -1 : 1;
    const uint16_t ka = waiting_kbps(ia), kb = waiting_kbps(ib);
    if (ka != kb) return ka > kb ? -1 : 1;
    return ia < ib ? -1 : 1;
}

static int cmp_spelling(const void *pa, const void *pb)
{
    const char *a = (*(shared_t *const *)pa)->artist, *b = (*(shared_t *const *)pb)->artist;
    const int c = cmp_str(a, b);
    return c ? c : a < b ? -1 : a > b;
}
/* "Cure" and "The Cure" are one artist: all of their songs show the name that most of them have, of two as common the one with The.
 * Lock held */
static void one_spelling(void)
{
    shared_t *const *all = s_shared.slot, **s = BIG((s_shared.n + 1) * sizeof *s);
    uint32_t n = 0;
    if (!s) return;                               /* it stays as it was */
    for (uint32_t i = 0; i < s_shared.cap; i++) if (all[i]) { all[i]->songs = 0; s[n++] = all[i]; }
    for (uint32_t i = 0; i < s_slots; i++) if (!(E(i)->flags & F_DEAD)) ((shared_t *)E(i)->of)->songs++;
    for (uint32_t i = 0; i < s_served_slots; i++) if (!(E(SERVED_ID + i)->flags & F_DEAD)) ((shared_t *)E(SERVED_ID + i)->of)->songs++;
    qsort(s, n, sizeof *s, cmp_spelling);
    for (uint32_t i = 0, j; i < n; i = j) {
        const char *best = s[i]->artist;
        uint32_t most = 0;
        for (j = i; j < n && !cmp_str(s[j]->artist, s[i]->artist);) {
            const char *a = s[j]->artist;
            uint32_t k = 0;
            for (; j < n && s[j]->artist == a; j++) k += s[j]->songs;
            if (k > most || (k == most && file_under(a) != a && file_under(best) == best)) { best = a; most = k; }
        }
        for (uint32_t k = i; k < j; k++) if (s[k]->shown != best) s[k]->shown = best;
    }
    free(s);
}

/* All files of one song, those of the card first: who else has it, and which of them is only in the shadow of another */
static void run_end(const uint32_t *run, uint32_t n, uint32_t *shadows, uint32_t *has)
{
    uint16_t on = 0;
    bool here = false;
    if (!s_nbits) return;                         /* nobody else has anything */
    for (uint32_t i = 0; i < n; i++) { here |= mine(run[i]); if (lent(E(run[i]))) on |= bits_of(run[i]); }
    *has |= (uint32_t)on << 1;
    for (uint32_t i = 0; i < n; i++) {
        entry_t *e = E(run[i]);
        if (mine(run[i])) bits_set(run[i], on);
        if (!lent(e)) continue;
        *shadows += here;
        if (shadow(e) == here) continue;
        const uint32_t ms = ms_of(run[i]);
        if (here) s_lent_ms -= ms; else s_lent_ms += ms;
        e->seen ^= ALSO_HERE;
    }
}
static void find_twins(void)                      /* lock held */
{
    mend();
    if (!s_twins_old) return;
    one_spelling();
    uint32_t *t = realloc(s_tracks, (s_nx + 1) * sizeof *t);
    if (!t) return;
    s_tracks = t;
    s_ntracks = s_nx;
    if (s_nx) memcpy(t, s_sorted, s_nx * sizeof *t);
    qsort(t, s_nx, sizeof *t, cmp_tracks);
    s_twins_old = false;                          /* the table is read with what it says now */
    cur_t *c = cur_new(BY_TRACK, s_tracks, s_ntracks, ALL);
    uint32_t run[RUN_MAX], nr = 0, id, shadows = 0, has = 0;
    uint64_t song = 0;
    while (c && cur_next(c, &id, NULL)) {
        entry_t *e = E(id);
        if (!nr || e->song != song) { run_end(run, nr, &shadows, &has); nr = 0; song = e->song; }
        uint8_t f = !nr ? 0 : apart(e) ? F_TWIN | F_HERE : F_TWIN;      /* a karaoke copy beside the song: on no album of its own */
        for (uint32_t k = 0; k < nr; k++) if (!cmp_str(e->of->album, E(run[k])->of->album)) { f |= F_HERE; break; }
        e->flags = (uint8_t)((e->flags & (uint8_t)~(F_TWIN | F_HERE)) | f);
        if (nr < RUN_MAX) run[nr++] = id;
    }
    run_end(run, c ? nr : 0, &shadows, &has);
    if (c) { s_shadows = shadows; s_decks_on = has; } else s_twins_old = true;
    cur_free(c);
}

/* The files of a song, the best first: into ids, which has room for RUN_MAX. Returns how many; lock held */
static uint32_t run_of(uint64_t song, uint32_t *ids)
{
    find_twins();
    uint32_t lo = 0, hi = s_ntracks, n = 0, at = 0;
    while (lo < hi) { const uint32_t mid = (lo + hi) / 2; if (E(s_tracks[mid])->song < song) lo = mid + 1; else hi = mid; }
    for (; lo < s_ntracks && E(s_tracks[lo])->song == song && n < RUN_MAX; lo++) if (!(E(s_tracks[lo])->flags & F_DEAD)) ids[n++] = s_tracks[lo];
    many_reads(true);
    TAKE(s_read);
    flow_row_t r;
    if (s_lists[BY_TRACK] && flow_list_find(s_lists[BY_TRACK], song, "", 0, &at))
        for (; n < RUN_MAX && flow_list_at(s_lists[BY_TRACK], at, &r) && r.key == song; at++) if (listed(r.n)) ids[n++] = r.n;
    GIVE(s_read);
    many_reads(false);
    if (n > 1) qsort(ids, n, sizeof *ids, cmp_tracks);
    return n;
}

/* ---- writing songs.tbl: new songs and changes are noted beside it at once, and now and then it is written anew, of itself and the notes ---- */
static void songs_flush(void);
static void settle(void);

/* A note for each of these songs: what it is now, or that it is gone */
typedef struct { const uint32_t *ids; uint32_t n, i; bool full; more_t m; flow_new_t row; } noting_t;
static bool note_next(void *arg, flow_row_t *r)
{
    noting_t *w = arg;
    while (w->i < w->n) {
        const uint32_t id = w->ids[w->i++];
        if (!(E(id)->flags & F_DEAD) && !more_of(id, &w->m) && !(E(id)->flags & F_DEAD)) continue;      /* its row can't be read: it stays as it is */
        if (!put_row(&w->row, id, ++s_ver, E(id), &w->m)) { w->full = true; return false; }
        *r = w->row.r;
        return true;
    }
    return false;
}
/* They are brought to the card together: a memory stick that is told to do so after every few rows is busy with its own tables more than with ours,
 * and one that had thousands of those in a minute answered nothing any more. s_file held */
static bool note_songs(const char *notes, const uint32_t *ids, uint32_t n)
{
    noting_t *w = BIG(sizeof *w);
    if (!w) return false;
    memset(w, 0, sizeof *w);
    w->ids = ids;
    w->n = n;
    const bool ok = flow_note_all(notes, flow_calls(note_next, w)) && !w->full;
    free(w);
    return ok;
}
/* What a sort may take: all that is to be sorted, if there is plenty of memory. Nothing goes to the card then but the table itself */
static size_t sort_room(size_t want)
{
#if defined ESP_PLATFORM && !defined TD_APP
    const size_t is = heap_caps_get_free_size(MALLOC_CAP_SPIRAM), one = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM), left = 3 * 1024 * 1024;
    const size_t most = is < left ? 0 : is - left < one / 2 ? is - left : one / 2;
#else
    const size_t most = 4 * 1024 * 1024;
#endif
    if (want > most) want = most;
    return want < SORT_ROOM ? SORT_ROOM : want;
}

/* The table anew: of each song the row that was written last, in the table or in a note.
 *
 *     songs.tbl ─────────────┐
 *     songs.notes ── sort ── merge ── latest ── the new songs.tbl          (flow_now)
 *
 * Both are read once from first to last, and no song has to be in memory for it. If the power goes before the notes are gone, they are
 * merged in once more, which changes nothing. s_file held; n: so many ids there are */
static void compact(const char *tbl, const char *notes, uint32_t n)
{
    char tmp[250];
    uint32_t head = 0, rows = 0;
    const uint32_t mine = SONGS_HEAD;
    snprintf(tmp, sizeof tmp, "%.*s.sort", (int)strlen(tbl) - 4, tbl);
    uint32_t *at = BIG((n + 1) * sizeof *at);
    flow_t *old = flow_table(tbl, &head, sizeof head);
    if (old && head != SONGS_HEAD) { flow_free(old); old = NULL; }
    if (!old && !access(tbl, F_OK)) { free(at); return; }      /* it can't be read: the next start sees to that */
    struct stat st;
    flow_t *f = flow_now(old, notes, sort_room(stat(notes, &st) ? 0 : (size_t)st.st_size + (size_t)st.st_size / 4), tmp);
    flow_out_t *o = f && at ? flow_out_list(tbl, &mine, sizeof mine) : NULL;
    bool ok = o != NULL;
    flow_row_t r;
    if (at) memset(at, 0, (n + 1) * sizeof *at);
    while (ok && flow_next(f, &r)) {
        if (r.key >= n) continue;
        r.n = ++rows;                             /* where it is: by that a row is known to be the table's, and found again */
        r.at = 0;
        at[r.key] = r.len ? rows : 0;
        ok = flow_put(o, &r);
    }
    ok = ok && flow_ok(f);
    flow_free(f);
    LOCK();
    TAKE(s_read);
    if (ok) {                                     /* it takes the place of the one that is open */
        tbl_close();
        ok = flow_done(o, true);
        o = NULL;
    }
    if (ok) {
        if (!remove(notes) || access(notes, F_OK)) s_ver = 0;      /* if they are still there, the next ones must count on */
        s_rewrite = false;
        for (uint32_t i = 0; i < n; i++) {
            entry_t *e = E(i);
            if (e->flags & F_DEAD) {                    /* gone before it was ever written: nothing of it is kept, here or there */
                if (!(e->flags & F_CARD)) { free(e->rest); e->at = 0; e->flags |= F_CARD; }
                continue;
            }
            if (!at[i]) continue;
            if (!(e->flags & F_CARD)) free(e->rest);
            e->at = at[i];
            e->flags |= F_CARD;
        }
        if (s_was_index) {                              /* what was there before the table */
            snprintf(tmp, sizeof tmp, "%s.tmp", s_index);
            remove(tmp);
            remove(s_index);
            s_was_index = false;
        }
    } else if (o) flow_done(o, false);
    GIVE(s_read);
    UNLOCK();
    free(at);
}

static void same_load(void)                       /* lock held */
{
    char p[240];
    flow_row_t r;
    s_nsame = 0;
    flow_t *f = table_name(p, sizeof p, "same.notes") ? flow_notes(p) : NULL;
    while (f && flow_next(f, &r)) {
        same_t x = { .from = r.key, .origin = r.at, .noted = true };
        if (r.len != 2 * sizeof x.was) continue;
        memcpy(&x.was, r.text, sizeof x.was);
        memcpy(&x.to, r.text + sizeof x.was, sizeof x.to);
        if (song_of(&x.was) == x.from) same_put(&x);
    }
    flow_free(f);
}
/* The pairs that aren't on the card yet. s_file held */
static void same_flush(void)
{
    typedef struct { song_id_t was, to; } both_t;
    char p[240], dir[240];
    LOCK();
    uint32_t n = 0, k = 0;
    for (uint32_t i = 0; i < s_nsame; i++) n += !s_same[i].noted;
    flow_row_t *r = n ? malloc(n * sizeof *r) : NULL;
    both_t *b = n ? malloc(n * sizeof *b) : NULL;
    for (uint32_t i = 0; r && b && i < s_nsame; i++) {
        if (s_same[i].noted) continue;
        b[k] = (both_t){ s_same[i].was, s_same[i].to };
        r[k] = (flow_row_t){ .key = s_same[i].from, .n = 1, .at = s_same[i].origin, .len = sizeof *b, .text = (const char *)&b[k] };
        k++;
    }
    UNLOCK();
    if (k && table_name(p, sizeof p, "same.notes")) {
        snprintf(dir, sizeof dir, "%s", p);
        *strrchr(dir, '/') = 0;
        mkdir(dir, 0777);
        if (flow_note(p, r, (int)k)) {
            LOCK();
            for (uint32_t i = 0; i < k; i++) { same_t *x = same_of(r[i].key); if (x && !memcmp(&x->to, &b[i].to, sizeof x->to)) x->noted = true; }
            UNLOCK();
        }
    }
    free(r);
    free(b);
}

/* Brings the card up to date with the songs: a note for each new one and each that changed, which is short. The table itself is
 * written when there are many notes. Entries don't change once made, so the tables needn't be locked for the slow part. */
static void flush_index(void)
{
    char tbl[240], notes[240], dir[240];
    if (!s_index[0] || !table_name(tbl, sizeof tbl, "songs.tbl") || !table_name(notes, sizeof notes, "songs.notes")) return;
    TAKE(s_file);
    settle();
    songs_flush();
    same_flush();
    LOCK();
    const uint32_t n = s_slots, first = s_note_all ? 0 : s_saved, changed = s_note_all ? 0 : s_ndirty;
    uint32_t *ids = BIG((n - first + changed + 1) * sizeof *ids), k = 0;
    if (ids) {
        for (uint32_t i = 0; i < changed; i++) if (s_dirty[i] < first) ids[k++] = s_dirty[i];
        s_ndirty = 0;
        s_note_all = false;
    }
    UNLOCK();
    bool ok = ids != NULL;
    if (ok) {
        qsort(ids, k, sizeof *ids, cmp_id);       /* each once */
        uint32_t w = 0;
        for (uint32_t i = 0; i < k; i++) if (!i || ids[i] != ids[i - 1]) ids[w++] = ids[i];
        k = w;
        for (uint32_t i = first; i < n; i++) ids[k++] = i;
    }
    if (ok && k) {
        snprintf(dir, sizeof dir, "%s", tbl);
        *strrchr(dir, '/') = 0;
        mkdir(dir, 0777);
        ok = note_songs(notes, ids, k);
        LOCK();
        if (ok) s_saved = n; else s_note_all = true;      /* the card is full or can't be written to: they stay in memory, and all of it is tried again */
        UNLOCK();
    }
    free(ids);
    LOCK();                                       /* while the card is read, songs come by the thousand: the table isn't written for every few of them */
    const bool due = ok && (n || s_was_index) && (s_lending ? s_ver > 1024 + n / 4 : s_st.scanning ? s_ver > 1024 + n / 8 : s_rewrite || s_ver > NOTES_MOST(COUNT()));
    UNLOCK();
    if (due) {
        snprintf(dir, sizeof dir, "%s", tbl);
        *strrchr(dir, '/') = 0;
        mkdir(dir, 0777);
        compact(tbl, notes, n);
    }
    LOCK();
    const uint32_t wait = s_nx - s_n_served;
    const bool lists = s_index[0] && wait && !s_lending && (s_st.scanning ? wait > BATCH_MAX : wait > LISTS_MOST(COUNT()));
    UNLOCK();
    if (lists) relist(NULL, 0);
    GIVE(s_file);
}

typedef struct { FILE *f; uint8_t *b; size_t n, p; uint32_t at; } rd_t;      /* at: where b begins in the file */

static bool rd(rd_t *r, void *out, size_t n)
{
    if (r->n - r->p < n) {
        memmove(r->b, r->b + r->p, r->n - r->p);
        r->n -= r->p;
        r->at += (uint32_t)r->p;
        r->p = 0;
        r->n += fread(r->b + r->n, 1, 32768 - r->n, r->f);
        if (r->n < n) return false;
    }
    memcpy(out, r->b + r->p, n);
    r->p += n;
    return true;
}

static bool rd_str(rd_t *r, char *s, size_t cap)
{
    uint8_t l;
    if (!rd(r, &l, 1) || l >= cap || !rd(r, s, l)) return false;
    s[l] = 0;
    return true;
}

static uint32_t *s_sums, s_sums_room;             /* while the songs are loaded: title_sum of each, by id */
static void sum_of(uint32_t id, const char *title, uint64_t file)
{
    if (id >= s_sums_room && s_sums_room != UINT32_MAX) {
        uint32_t *more = realloc(s_sums, (s_sums_room = id + id / 4 + 1024) * sizeof *more);
        if (!more) { free(s_sums); s_sums_room = UINT32_MAX; }
        s_sums = more;
    }
    if (s_sums) s_sums[id] = title_sum(id, title, file);
}

/* index.bin, which held the songs before there was a table: a header, then a record for each id. All of it comes into memory, and
 * goes from there into the table. */
static void load_old(lib_track_t *t)
{
    bool no_ids = false;
    rd_t r = { .f = fopen(s_index, "rb"), .b = malloc(32768) };
    if (!r.f) {                                   /* the power went between remove and rename: the new one is complete */
        char tmp[210];
        snprintf(tmp, sizeof tmp, "%s.tmp", s_index);
        if (rename(tmp, s_index) == 0) r.f = fopen(s_index, "rb");
    }
    uint32_t hdr[2];
    if (r.f && r.b && rd(&r, hdr, sizeof hdr) && hdr[0] == INDEX_MAGIC && hdr[1] >= INDEX_NO_FROM && hdr[1] <= INDEX_VERSION) {
        const bool old = hdr[1] == INDEX_NO_FROM;
        no_ids = hdr[1] < INDEX_VERSION;
        ids_t ids = { 0 };
        const size_t dl = strlen(s_dir);
        for (;;) {
            uint8_t type, flags;
            if (!rd(&r, &type, 1)) break;
            if (type == 0) { if (!hole()) break; continue; }             /* a removed song: its id stays taken */
            if (type != 1 || !rd(&r, &t->size, 8) || !rd(&r, &t->mtime, 8) || !rd(&r, &t->duration_ms, 4) ||
                !rd(&r, &t->sample_rate, 4) || !rd(&r, &t->track_no, 2) || !rd(&r, &t->track_total, 2) ||
                !rd(&r, &t->channels, 1) || !rd(&r, &t->format, 1) || !rd(&r, &flags, 1) || (!old && !rd(&r, &t->from, 1)) ||
                (!no_ids && (!rd(&r, &ids.track, 16) || !rd(&r, &ids.file, 8) || !rd(&r, &ids.origin, 4))) ||
                !rd_str(&r, t->path, sizeof t->path) || !rd_str(&r, t->title, sizeof t->title) ||
                !rd_str(&r, t->artist, sizeof t->artist) || !rd_str(&r, t->album, sizeof t->album) ||
                !rd_str(&r, t->genre, sizeof t->genre) || !rd_str(&r, t->place, sizeof t->place) || strncmp(t->path, s_dir, dl))
                break;
            t->has_art = flags & F_ART;
            t->partial = flags & F_PARTIAL;
            t->ours = flags & F_OURS;
            t->year = YEAR_UNREAD;
            const uint32_t id = take(t, LATER, 0);
            if (id == LIB_NONE) break;
            E(id)->rest->track = ids.track;
            now_is(&ids.track, NULL);
            E(id)->song = song_of(&ids.track);
            E(id)->rest->file = ids.file;
            E(id)->rest->origin = ids.origin;
            sum_of(id, t->title, 0);
        }
    }
    if (r.f) fclose(r.f);
    free(r.b);
    s_note_all = true;
    LOCK();
    lists_drop();                                 /* whatever tables there are, they aren't of these */
    fill_extras();
    for (uint32_t i = 0; no_ids && i < s_nx; i++) { set_file(s_titles[i], file_id_random()); give_track(s_titles[i], ""); }
    UNLOCK();
}

/* A row of the table or a note becomes a song. row: where the table has it, 0: it is a note, and stays in memory. as: the id it has,
 * if that is taken already. 0: done, 1: it isn't one of this library, 2: no room */
static int load_row(const flow_row_t *r, uint32_t as, uint32_t row, lib_track_t *t)
{
    more_t m;
    flow_cols_t c;
    if (!row_more(r, &m, &c) || !row_rest(&c, t)) return 1;
    if (t->served ? m.mtime < 1 || m.mtime > LIB_DECKS || strncmp(m.path, LIB_LENT, sizeof LIB_LENT - 1) : strncmp(m.path, s_dir, strlen(s_dir)) != 0) return 1;
    t->duration_ms = m.duration_ms;
    strcpy(t->path, m.path);
    strcpy(t->title, m.title);
    t->size = m.size;
    t->mtime = m.mtime;
    const uint32_t id = take_as(t, LATER, row, as);
    if (id == LIB_NONE) return 2;
    entry_t *e = E(id);
    if (!row) { e->rest->track = m.track; e->rest->origin = m.origin; e->rest->file = m.file; }
    if (t->served) s_lent_ms += m.duration_ms;    /* what it is called there stays so, whatever became of it here */
    else now_is(&m.track, NULL);
    e->song = song_of(&m.track);
    sum_of(id, t->title, m.file);
    return 0;
}

/* The songs as the card has them: the table from first to last, and of each song that has notes the last one instead of its row.
 * Those are few, and stay in memory until the table is written anew. */
static void load_index(void)
{
    char tbl[240], notes[240], tmp[250];
    s_saved = s_ver = s_ndirty = 0;
    s_note_all = s_was_index = false;
    s_rewrite = true;                             /* until there is a table that proved good */
    if (!s_index[0]) return;
    if (!table_name(tbl, sizeof tbl, "songs.tbl") || !table_name(notes, sizeof notes, "songs.notes")) { s_index[0] = 0; return; }
    snprintf(tmp, sizeof tmp, "%s.tmp", s_index);
    s_was_index = !access(s_index, F_OK) || !access(tmp, F_OK);
    same_load();
    lib_track_t *t = calloc(1, sizeof *t);
    flow_noted_t *late = NULL;
    uint32_t nl = 0, head = 0, rows = 0;
    flow_row_t r;
    bool bad = false, full = !t;
    s_sums = NULL;
    s_sums_room = 0;

    if (!full && !flow_noted(notes, &late, &nl)) full = true;       /* which notes count: of each song the last one */
    for (uint32_t i = 0; i < nl; i++) if (late[i].at > s_ver) s_ver = late[i].at;

    flow_t *f = flow_read(tbl, &head, sizeof head, AT_ONCE);
    const bool has = f != NULL;
    if (f && head != SONGS_HEAD) bad = true;      /* of a kind that isn't known here */
    else if (!f && !access(tbl, F_OK)) bad = true;
    if (!has && !bad && s_was_index) {            /* taking index.bin over was broken off: once more, from the beginning */
        remove(notes);
        nl = s_ver = 0;
    }
    for (uint32_t j = 0; f && !bad && !full && flow_next(f, &r); ) {
        const uint32_t id = (uint32_t)r.key;
        if (r.key < s_slots || r.key >= BLOCK * MAX_BLOCKS || r.n != ++rows) { bad = true; break; }
        while (s_slots < id && !full) full = !hole();
        while (j < nl && late[j].key < id) j++;
        if (full) break;
        if (!r.len || (j < nl && late[j].key == id)) { full = !hole(); continue; }
        const int how = load_row(&r, LIB_NONE, rows, t);
        bad = how == 1;
        full = how == 2;
    }
    if (f && !full && !flow_ok(f)) bad = true;
    flow_free(f);

    if (bad) {                                    /* damaged, which power cuts don't do to it: the card is read again, as if for the first time */
        free_all();
        remove(tbl);
        remove(notes);
        nl = s_ver = 0;
        LOGI("songs.tbl can't be read: the songs are looked for again");
    }
    f = nl && !full ? flow_notes(notes) : NULL;
    while (f && !full && flow_next(f, &r)) {
        flow_noted_t *x = flow_noted_of(late, nl, r.key);
        const uint32_t id = (uint32_t)r.key;
        if (!x || x->at != r.at || r.key >= BLOCK * MAX_BLOCKS) continue;
        x->at = 0;                                /* once */
        while (s_slots < id && !full) full = !hole();
        if (full) break;
        if (!r.len) { if (id == s_slots) full = !hole(); continue; }
        full = load_row(&r, id < s_slots ? id : LIB_NONE, 0, t) == 2;
    }
    flow_free(f);
    free(late);

    if (full) {                                   /* not all of them are here: nothing is written, or the others would be gone */
        LOGI("no room for all songs of songs.tbl: it stays as it is");
        s_index[0] = 0;
    } else if ((!has || bad) && !s_slots && s_was_index) load_old(t);
    else s_rewrite = !has || bad;
    free(t);
    s_saved = s_spares = s_slots;
    heard_open();
    if (!s_nx) {
        LOCK();
        lists_load(s_sums);
        lent_wait();
        fill_extras();
        UNLOCK();
    }
    free(s_sums);
    s_sums = NULL;
}

/* ---- reading the card ---------------------------------------------------------------- */
/* On the device this goes to FatFs directly: a directory entry already holds size and time, where
 * stat() would search the folder again for every file. mtime is whatever the platform has: it is
 * only compared with itself. */
#if defined ESP_PLATFORM && !defined TD_PLAIN_FILES
typedef FF_DIR dir_t;
static const char *ff_path(const char *p, char *buf, size_t cap)
{
    snprintf(buf, cap, "0:%s", p + strlen(BOARD_SD_ROOT));
    return buf;
}
/* at: where a listing found the folder (dir_next), or NULL. FatFs looks for every name of a path from the beginning of its folder, so opening the
 * folders of 1,700 artists by their paths reads the list of artists 1,700 times, and again for each of their albums. From where the listing found
 * it nothing is searched. But what a listing said holds only until a name comes into its folder or leaves it (tools/fatfs_patch): then s_stale
 * says so, here and in dir_next, and whoever was going through the card has to begin again. */
static bool s_stale;
#ifdef CARD_BY_PATHS                              /* the Mac app: its card is a folder, with no such places and no need of them */
typedef int spot_t;
static char s_open_as[1];
static void open_as(const spot_t *at, const char *path) { (void)at; (void)path; }
static bool dir_open(dir_t *d, const char *path, const spot_t *at) { char b[LIB_PATH_MAX]; (void)at; return f_opendir(d, ff_path(path, b, sizeof b)) == FR_OK; }
#else
typedef FF_SPOT spot_t;
static bool dir_open(dir_t *d, const char *path, const spot_t *at)
{
    char b[LIB_PATH_MAX];
    if (!at) return f_opendir(d, ff_path(path, b, sizeof b)) == FR_OK;
    const FRESULT r = f_opendir_spot(d, "0:", at);
    if (r == FR_INVALID_OBJECT) s_stale = true;
    return r == FR_OK;
}
/* A file to be read may be opened where the listing found it, too: in a folder of 2,000 songs its name would be looked for among 2,000. The
 * path that does it (ff.h) ends as the file's name does, for whoever tells the kind of a file by that */
static char s_open_as[100];
static void open_as(const spot_t *at, const char *path)
{
    const char *ext = at ? strrchr(path, '.') : NULL;
    if (at && ext && !strchr(ext, '/') && strlen(ext) < 8) ff_spot_path(s_open_as, sizeof s_open_as, BOARD_SD_ROOT, at, ext);
    else s_open_as[0] = 0;
}
#endif
static void dir_close(dir_t *d) { f_closedir(d); }
/* 1 = an entry, 0 = the end, -1 = the card can't be read */
static int dir_next(dir_t *d, char *name, size_t cap, bool *is_dir, uint64_t *size, int64_t *mtime, spot_t *spot)
{
    static FILINFO fi IN_PSRAM;                            /* one scan at a time */
#ifndef CARD_BY_PATHS
    if (spot) {
        const FRESULT r = f_readdir_spot(d, &fi, spot);
        if (r == FR_INVALID_OBJECT) s_stale = true;
        if (r != FR_OK) return -1;
    } else
#endif
    if (f_readdir(d, &fi) != FR_OK) return -1;
    (void)spot;
    if (!fi.fname[0]) return 0;
    snprintf(name, cap, "%s", fi.fname);
    *is_dir = fi.fattrib & AM_DIR;
    *size = fi.fsize;
    *mtime = (int64_t)fi.fdate << 16 | fi.ftime;
    return 1;
}
static bool file_info(const char *path, uint64_t *size, int64_t *mtime)
{
    char b[LIB_PATH_MAX];
    FILINFO *fi = malloc(sizeof *fi);
    bool ok = fi && f_stat(ff_path(path, b, sizeof b), fi) == FR_OK;
    if (ok) { *size = fi->fsize; *mtime = (int64_t)fi->fdate << 16 | fi->ftime; }
    free(fi);
    return ok;
}
#else
typedef struct { DIR *d; char path[LIB_PATH_MAX]; } dir_t;
typedef int spot_t;                               /* nothing here: a computer finds a folder by its path without reading the one above again */
static bool s_stale;                              /* never: see the other dir_open */
static char s_open_as[1];
static void open_as(const spot_t *at, const char *path) { (void)at; (void)path; }
static bool dir_open(dir_t *d, const char *path, const spot_t *at) { (void)at; snprintf(d->path, sizeof d->path, "%s", path); return (d->d = opendir(path)) != NULL; }
static void dir_close(dir_t *d) { closedir(d->d); }
static bool file_info(const char *path, uint64_t *size, int64_t *mtime)
{
    struct stat st;
    if (stat(path, &st) != 0) return false;
    *size = (uint64_t)st.st_size;
    *mtime = (int64_t)st.st_mtime;
    return true;
}
static int dir_next(dir_t *d, char *name, size_t cap, bool *is_dir, uint64_t *size, int64_t *mtime, spot_t *spot)
{
    if (spot) *spot = 0;
    struct dirent *e = readdir(d->d);
    if (!e) return 0;
    snprintf(name, cap, "%s", e->d_name);
    *is_dir = e->d_type == DT_DIR;
    char p[600];
    snprintf(p, sizeof p, "%s/%s", d->path, name);
    if (!*is_dir) file_info(p, size, mtime);
    return 1;
}
#endif

/* Copies of a music server's songs, a line each: FNV-1a of their paths, sorted. Read when a file has to be looked into and is
 * nobody's recording, and only once a scan. */
static uint32_t *s_copied, s_ncopied;
static bool      s_copied_read;
static char *copied_list(char *p, size_t cap)
{
    const char *slash = strrchr(s_index, '/');
    snprintf(p, cap, "%.*sfrom-server.txt", slash ? (int)(slash + 1 - s_index) : 0, s_index);
    return p;
}
static int cmp_u32(const void *a, const void *b) { const uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b; return x < y ? -1 : x > y; }
static void forget_copied(void) { free(s_copied); s_copied = NULL; s_ncopied = 0; s_copied_read = false; }
static bool was_copied(const char *path)
{
    if (!s_index[0]) return false;
    TAKE(s_file);
    if (!s_copied_read) {
        char p[300];
        uint32_t cap = 0;
        FILE *f = fopen(copied_list(p, sizeof p), "rb");
        while (f && fgets(p, sizeof p, f)) {
            p[strcspn(p, "\r\n")] = 0;
            if (s_ncopied == cap) {
                uint32_t *t = realloc(s_copied, (cap = cap ? cap * 2 : 256) * sizeof *t);
                if (!t) break;
                s_copied = t;
            }
            s_copied[s_ncopied++] = hash_str(p);
        }
        if (f) fclose(f);
        if (s_ncopied) qsort(s_copied, s_ncopied, sizeof *s_copied, cmp_u32);
        s_copied_read = true;
    }
    const uint32_t h = hash_str(path + strlen(s_dir) + 1);
    const bool yes = s_ncopied && bsearch(&h, s_copied, s_ncopied, sizeof h, cmp_u32);
    GIVE(s_file);
    return yes;
}

/* ---- what the tags don't say comes from the file's name and its folders: path_names.h ---- */
static path_folder_t *s_folder;                    /* of the folder looked at last, in s_folder_dir. s_file */
static char           s_folder_dir[LIB_PATH_MAX] IN_PSRAM;
static bool           s_folder_old;                /* the songs that are here were named before there was path_names */

static const char *below(const char *path) { const size_t n = strlen(s_dir); return path[n] ? path + n + 1 : ""; }
static struct { bool is; spot_t at; char dir[LIB_PATH_MAX]; } s_here IN_PSRAM;      /* the folder a scan is in, and where that is on the card: see here_is */
/* s_file held */
static void names_new(const char *dir)
{
    if (!s_folder && !(s_folder = malloc(sizeof *s_folder))) return;
    snprintf(s_folder_dir, sizeof s_folder_dir, "%s", dir);
    path_folder(s_folder, below(dir));
}
static const path_folder_t *names_for(const char *path)
{
    char dir[LIB_PATH_MAX], name[256];
    snprintf(dir, sizeof dir, "%.*s", (int)(file_name(path) - path - 1), path);
    if (s_folder && s_st.scanning && !strcmp(dir, s_folder_dir)) return s_folder;      /* else the folder may have changed since */
    names_new(dir);
    dir_t *d = malloc(sizeof *d);
    if (s_folder && d && dir_open(d, dir, s_here.is && !strcmp(s_here.dir, dir) ? &s_here.at : NULL)) {
        bool is_dir = false;
        uint64_t size;
        int64_t mtime;
        while (dir_next(d, name, sizeof name, &is_dir, &size, &mtime, NULL) > 0) {
            if (!is_dir && name[0] != '.' && media_fmt_from_path(name) != MF_UNKNOWN) path_folder_see(s_folder, name);
            is_dir = false;
        }
        dir_close(d);
    }
    free(d);
    return s_folder;
}
/* Is s the name of one of the folders path is in, or of two of them together: then it may be from there */
static bool from_dir(const char *path, const char *s)
{
    const char *c = below(path), *z;
    for (; (z = strchr(c, '/')); c = z + 1) if (strlen(s) == (size_t)(z - c) && !memcmp(s, c, z - c)) return true;
    return !strcmp(s, s_folder->album) || (s_folder->artist[0] && !strncmp(s, s_folder->artist, strlen(s_folder->artist)));
}
/* The song may be named by its path, and with what is in its folder now that gives other names. s_file held */
static bool other_names(uint32_t id, const char *path)
{
    char title[LIB_TITLE_MAX];
    path_names_t *n = malloc(sizeof *n);
    if (!n || !s_folder) { free(n); return false; }
    LOCK();
    const entry_t *e = E(id);
    const char *artist = e->of->artist, *album = e->of->album;       /* interned: they stay */
    const uint16_t track = e->track_no;
    title_of(id, title);
    const bool ours = e->flags & F_OURS;
    UNLOCK();
    const char *name = file_name(path), *dot = strrchr(name, '.');
    const bool stem = strlen(title) == (size_t)(dot - name) && !memcmp(title, name, dot - name);
    path_names(s_folder, name, stem || path_no_name(title) ? "" : title, n);
    const bool is = !ours && ((!track && n->track) || ((stem || path_no_name(title)) && strcmp(title, n->title)) ||
        (n->artist[0] && strcmp(artist, n->artist) && (path_no_name(artist) || from_dir(path, artist))) ||
        (strcmp(album, n->album) && (path_no_name(album) || from_dir(path, album))));
    free(n);
    return is;
}

/* "1999", "1999-05-31", "31.5.1999" */
static uint16_t year_in(const char *date)
{
    for (const char *p = date; *p;) {
        const size_t n = strspn(p, "0123456789");
        const int y = n == 4 || (n == 8 && p == date) ? (p[0] - '0') * 1000 + (p[1] - '0') * 100 + (p[2] - '0') * 10 + p[3] - '0' : 0;
        if (y >= 1860 && y < 2100) return (uint16_t)y;
        p += n ? n : 1;
    }
    return 0;
}
/* "Night Drive track 03" for song 3: some programs wrote the number into the album's name, and each song had an album of its own. How long the name is
 * without it. With one figure it may be the second volume ("Sound Track 2") */
static size_t album_only(const char *album, uint16_t track)
{
    size_t n = strlen(album), end = n;
    while (n && isdigit((uint8_t)album[n - 1])) n--;
    if (!track || end - n < 2 || end - n > 4 || strtoul(album + n, NULL, 10) != track) return end;
    size_t at = n;
    while (at && album[at - 1] == ' ') at--;
    if (at < 6 || strncasecmp(album + at - 5, "track", 5) || !strchr(" -,", album[at - 6])) return end;
    for (at -= 5; at && strchr(" -,", album[at - 1]); at--) { }
    return at ? at : end;
}
static void fill_from_probe(lib_track_t *t, const media_info_t *mi)
{
    snprintf(t->title, sizeof t->title, "%s", mi->title);
    snprintf(t->artist, sizeof t->artist, "%s", mi->artist);
    snprintf(t->album, sizeof t->album, "%s", mi->album);
    const char *g = mi->genre;                    /* as people type them: trim */
    size_t gl = strlen(g += strspn(g, " "));
    while (gl && g[gl - 1] == ' ') gl--;
    snprintf(t->genre, sizeof t->genre, "%.*s", (int)gl, g);
    t->track_no = mi->track_no;
    path_names_t *n = malloc(sizeof *n);
    if (n && !mi->ours && (path_no_name(t->title) || path_no_name(t->artist) || path_no_name(t->album) || !t->track_no)) {
        TAKE(s_file);
        const path_folder_t *f = names_for(t->path);
        if (f) {
            path_names(f, file_name(t->path), path_no_name(t->title) ? "" : t->title, n);
            if (path_no_name(t->title)) snprintf(t->title, sizeof t->title, "%s", n->title);
            if (path_no_name(t->artist)) snprintf(t->artist, sizeof t->artist, "%s", n->artist);
            if (path_no_name(t->album)) snprintf(t->album, sizeof t->album, "%s", n->album);
            if (!t->track_no) t->track_no = n->track;
        }
        GIVE(s_file);
    }
    free(n);
    if (!mi->ours) t->album[album_only(t->album, t->track_no)] = 0;
    if (!t->title[0]) snprintf(t->title, sizeof t->title, "%s", file_name(t->path));
    if (!t->artist[0]) snprintf(t->artist, sizeof t->artist, "Unknown Artist");
    t->track_total = mi->track_total;
    t->year = mi->ours ? 0 : year_in(mi->date);      /* of a recording it is the day it was made */
    t->duration_ms = mi->duration_ms;
    t->sample_rate = mi->sample_rate;
    t->channels = mi->channels;
    t->format = (uint8_t)mi->fmt;
    t->has_art = mi->has_cover;
    t->partial = mi->partial;
    t->ours = mi->ours;
    t->from = mi->from == FROM_IMPORTED && was_copied(t->path) ? FROM_SERVER : mi->from;
    snprintf(t->place, sizeof t->place, "%s", mi->place);
}

static void (*s_new)(const lib_track_t *t);
static bool s_tell_new;
void library_on_new(void (*fn)(const lib_track_t *t)) { s_new = fn; }

/* ---- songs.tsv: a line for every file that came, only added to. Who it is outlives index.bin with it ----
 * file ID, track ID, length in ms, size, how it came, from what, when, title, artist, album, path below Library */
#define SONGS_LINE 1100
static FILE *s_songs;                             /* s_file held for all of this */
static char  s_dev[240];
typedef struct { uint32_t path, ms, line; song_id_t track; uint64_t size, file; } old_t;
static old_t   *s_old;                            /* its lines, read when a scan finds a file that isn't in the index */
static uint32_t s_nold;
static bool     s_old_read;

static const char *songs_name(char *p, size_t cap)
{
    if (!s_dev[0]) {
        char root[200];
        const char *slash = strrchr(s_index, '/');
        if (!slash) return NULL;
        snprintf(root, sizeof root, "%.*s", (int)(slash - s_index), s_index);
        if (!device_dir(root, s_dev, sizeof s_dev)) { s_dev[0] = 0; return NULL; }
    }
    snprintf(p, cap, "%s/songs.tsv", s_dev);
    return p;
}

/* splits a line in place; false if it was torn off */
static bool split(char *line, char *f[11])
{
    line[strcspn(line, "\r\n")] = 0;
    for (int i = 0; i < 11; i++) {
        f[i] = line;
        if ((line = strchr(line, '\t'))) *line++ = 0;
        if (!line != (i == 10)) return false;
    }
    return true;
}

static void put_text(const char *s) { fputc('\t', s_songs); for (; *s; s++) fputc((uint8_t)*s < ' ' ? ' ' : *s, s_songs); }

/* writes down that this file is here. first: the song has no line yet, and this is how it came */
static void write_song(uint32_t id, const char *from, const char *when)
{
    char p[260], t[SONG_ID_TEXT];
    more_t m;
    if (!s_index[0] || !more_of(id, &m)) return;
    if (!s_songs) {
        if (!songs_name(p, sizeof p)) return;
        if (!(s_songs = fopen(p, "r+b"))) {
            if (!(s_songs = fopen(p, "wb"))) return;
            fputs("#file\ttrack\tms\tsize\thow\tfrom\twhen\ttitle\tartist\talbum\tpath\n", s_songs);
        } else {                                              /* a line torn off by a power cut is closed first */
            const int c = last_of(s_songs);
            if (c != EOF && c != '\n') fputc('\n', s_songs);
        }
    }
    const entry_t *e = E(id);
    const long at = ftell(s_songs);
    song_id_text(&m.track, t);
    fprintf(s_songs, "%08x%08x\t%s\t%u\t%llu\t%s", (unsigned)(m.file >> 32), (unsigned)m.file, t, (unsigned)m.duration_ms, (unsigned long long)m.size, media_from_word(e->of->from));
    put_text(from); put_text(when); put_text(m.title); put_text(e->of->artist); put_text(e->of->album); put_text(m.path + strlen(s_dir) + 1);
    if (fputc('\n', s_songs) == EOF || at <= 0) return;
    if (!m.origin) { m.origin = (uint32_t)at; put_more(id, &m); }
    else if (!(e->flags & F_CARD) && !e->rest->origin) { e->rest->origin = m.origin; touch(id); }       /* its song's line is that of the one it became */
}

static bool s_joined;                             /* the card doesn't have the pairs yet that library_same made */
static void songs_flush_file(void)
{
    if (!s_songs) return;
    fflush(s_songs);
    fsync(fileno(s_songs));
    fclose(s_songs);
    s_songs = NULL;
}

static void songs_flush(void)
{
    LOCK();                                       /* what an older index had is written down now */
    for (uint32_t i = s_rewrite || s_note_all ? 0 : s_saved; i < s_slots; i++) if (!(E(i)->flags & (F_DEAD | F_CARD | F_SERVED)) && !E(i)->rest->origin) write_song(i, "", "");
    UNLOCK();
    songs_flush_file();
}

static int cmp_old(const void *pa, const void *pb)
{
    const old_t *a = pa, *b = pb;
    if (a->path != b->path) return a->path < b->path ? -1 : 1;
    return a->line < b->line ? -1 : a->line > b->line;
}
static void forget_old(void) { free(s_old); s_old = NULL; s_nold = 0; s_old_read = false; }
static void read_old(void)
{
    if (s_old_read) return;
    s_old_read = true;
    char p[260], *line = malloc(SONGS_LINE), *f[11];
    if (s_songs) fflush(s_songs);
    FILE *in = line && s_index[0] && songs_name(p, sizeof p) ? fopen(p, "rb") : NULL;
    if (in) setvbuf(in, NULL, _IOFBF, 16384);
    uint32_t cap = 0;
    for (uint32_t at = 0, next; in && fgets(line, SONGS_LINE, in); at = next) {
        next = at + (uint32_t)strlen(line);
        old_t o = { .line = at };
        if (!split(line, f) || !song_id_read(&o.track, f[1])) continue;
        o.file = strtoull(f[0], NULL, 16);
        o.ms = (uint32_t)strtoul(f[2], NULL, 10);
        o.size = strtoull(f[3], NULL, 10);
        o.path = hash_str(f[10]);
        if (s_nold == cap) {
            old_t *t = realloc(s_old, (cap = cap ? cap * 2 : 256) * sizeof *t);
            if (!t) break;
            s_old = t;
        }
        s_old[s_nold++] = o;
    }
    if (in) fclose(in);
    free(line);
    if (s_nold) qsort(s_old, s_nold, sizeof *s_old, cmp_old);
}

/* the line that begins there. buf: SONGS_LINE */
static bool song_line(uint32_t at, char *buf, char *f[11])
{
    char p[260];
    if (s_songs) fflush(s_songs);
    FILE *in = at && songs_name(p, sizeof p) ? fopen(p, "rb") : NULL;
    const bool ok = in && fseek(in, (long)at, SEEK_SET) == 0 && fgets(buf, SONGS_LINE, in) && split(buf, f);
    if (in) fclose(in);
    return ok;
}

/* The file a line is about has been moved away from there: it isn't at its old place any more */
static bool moved(const old_t *o)
{
    char *b = malloc(SONGS_LINE), *f[11], p[300];
    uint64_t size;
    int64_t mtime;
    const bool ok = b && song_line(o->line, b, f) && snprintf(p, sizeof p, "%s/%s", s_dir, f[10]) < (int)sizeof p && !file_info(p, &size, &mtime);
    free(b);
    return ok;
}

/* Nobody has this file ID any more: all the places it was ever at are empty, and no file taken in since has it. So the one with it
 * was moved here; otherwise this is a copy, and that is another file. */
static void files_each(uint64_t file, bool (*fn)(uint32_t id, void *arg), void *arg);
static bool file_there(uint32_t id, void *arg)            /* a song of the card whose file is still there */
{
    uint64_t size;
    int64_t mtime;
    char p[LIB_PATH_MAX];
    if (!mine(id) || (path_of(id, p) && !file_info(p, &size, &mtime))) return true;
    *(bool *)arg = true;
    return false;
}
static bool free_again(uint64_t file)
{
    for (uint32_t i = 0; i < s_nold; i++) if (s_old[i].file == file && !moved(&s_old[i])) return false;
    bool there = false;
    files_each(file, file_there, &there);
    return !there;
}

/* The living song at a path. Lock held */
static uint32_t find_path(const char *path)
{
    const uint32_t tag = (uint32_t)hash_path(path);
    const pslot_t *t = s_paths.slot;
    for (uint32_t j = tag & (s_paths.cap - 1); s_paths.cap && t[j].id1; j = (j + 1) & (s_paths.cap - 1)) {
        const uint32_t id = t[j].id1 - 1;
        if (t[j].tag != tag || E(id)->flags & F_DEAD || (id < SERVED_ID && listed(id))) continue;
        if (is_path(id, path)) return id;
    }
    uint32_t id = LIB_NONE, at = 0;
    flow_new_t *x = malloc(sizeof *x);
    if (!x) return LIB_NONE;
    const char *name = file_name(path);
    const uint64_t key = dir_key(path);
    flow_new(x, 0, 0, 0);
    flow_add_num(x, file_tag(name));
    flow_add_text(x, name);
    TAKE(s_read);
    if (s_lists[BY_PATH] && flow_list_find(s_lists[BY_PATH], key, x->text, x->r.len, &at))
        for (flow_row_t r; flow_list_at(s_lists[BY_PATH], at, &r) && r.key == key && r.len >= x->r.len && !memcmp(r.text, x->text, x->r.len); at++)
            if (listed(r.n)) { id = r.n; break; }
    const bool bad = s_lists[BY_PATH] && flow_list_bad(s_lists[BY_PATH]);
    rest_files();
    GIVE(s_read);
    free(x);
    if (id == LIB_NONE && bad) { mend(); return find_path(path); }     /* or the song would be taken for a new one: now they are all in memory */
    return id;
}

/* removed since the start, and here again: the workbench does that */
static uint32_t find_gone(const char *path)
{
    const uint64_t h = hash_path(path);
    for (uint32_t i = s_nwas; i--;) if (s_was[i].hash == h && E(s_was[i].id)->flags & F_DEAD) return s_was[i].id;
    return LIB_NONE;
}

typedef struct { uint32_t id; bool found; } other_t;
static bool file_other(uint32_t id, void *arg) { other_t *w = arg; if (id == w->id || !mine(id)) return true; w->found = true; return false; }      /* another song of the card */

/* Gives a file that was just taken in its IDs, and writes them down. was: the entry it had before, or LIB_NONE. Both locks held.
 * Returns whether it was in the library until now, here or somewhere else on the card. One that was deleted and is back is new. */
static bool who_is_it(uint32_t id, uint32_t was, const char *date, const char *source, const char *path)
{
    entry_t *e = E(id);
    const bool ours = e->flags & F_OURS;
    const uint64_t had = was != LIB_NONE ? file_of(was) : 0;
    if (had) {
        const entry_t *o = E(was);
        more_t m;
        set_file(id, had);
        const bool named = same_names(was, id);
        if (more_of(was, &m) && (ours || (named && as_long(was, id)) || same_file(id, m.size, m.mtime, NULL))) {      /* the same file: only its path says something else now */
            join_song(id, &m);
            if (!named) write_song(id, source, "");
            return !(o->flags & F_DEAD);
        }
        give_track(id, date);
        write_song(id, source, "");
        return !(o->flags & F_DEAD);
    }
    give_track(id, date);
    const old_t *o = NULL;
    bool still = false;
    if (s_st.scanning) {
        read_old();
        const uint32_t h = hash_str(path + strlen(s_dir) + 1);
        uint32_t lo = 0, hi = s_nold;
        while (lo < hi) { const uint32_t mid = (lo + hi) / 2; if (s_old[mid].path <= h) lo = mid + 1; else hi = mid; }      /* the last line of its */
        if (lo && s_old[lo - 1].path == h) o = &s_old[lo - 1];
        const bool here = o != NULL, named_now = library_named(id);
        const uint64_t size = e->rest->size;       /* it was just taken in: that is in memory */
        for (uint32_t i = 0; !o && i < s_nold; i++)
            if (s_old[i].size == size && s_old[i].ms == e->rest->duration_ms && (!named_now || !memcmp(&s_old[i].track, &e->rest->track, sizeof(song_id_t))) && free_again(s_old[i].file)) o = &s_old[i];
        if (o) {
            other_t w = { id, false };
            files_each(o->file, file_other, &w);
            still = w.found;
            set_file(id, o->file);
            const song_id_t track = ours || !here || o->size == size ? o->track : e->rest->track;
            uint32_t origin = 0;                  /* the first line there is of the song */
            for (uint32_t i = 0; i < s_nold; i++) if ((!origin || s_old[i].line < origin) && !memcmp(&s_old[i].track, &track, sizeof track)) origin = s_old[i].line;
            set_track(id, &track, origin);
            if (here && origin && o->size == size) return still;
        }
    }
    if (!o) set_file(id, file_id_random());
    char when[24] = "";
    if (ours && strlen(date) >= 16) snprintf(when, sizeof when, "%s", date);
    else if (!o && (s_tell_new || !s_st.scanning)) {          /* not at the first look at a card: who knows when all that came */
        const time_t now = time(NULL);
        struct tm tm;
        if (now >= 1735689600 && localtime_r(&now, &tm)) strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%S", &tm);
    }
    write_song(id, source, when);
    return still;
}

uint32_t library_files(uint32_t id, uint32_t **ids)
{
    uint32_t run[RUN_MAX], n = 0;
    LOCK();
    *ids = NULL;
    if (alive(id) && (n = run_of(E(id)->song, run))) {
        uint32_t k = 0;
        for (uint32_t i = 0; i < n; i++) if (!shadow(E(run[i]))) run[k++] = run[i];
        n = k;
        if ((*ids = malloc(n * sizeof **ids))) memcpy(*ids, run, n * sizeof **ids);
        else n = 0;
    }
    UNLOCK();
    return n;
}

uint32_t library_karaoke(uint32_t id)
{
    uint32_t run[RUN_MAX], n, is = LIB_NONE;
    LOCK();
    if (alive(id) && (n = run_of(E(id)->song, run)))
        for (uint32_t i = 0; i < n && is == LIB_NONE; i++) if (apart(E(run[i])) && !lent(E(run[i]))) is = run[i];
    UNLOCK();
    return is;
}
static bool aside(const entry_t *e) { return apart(e) && e->flags & F_TWIN; }
bool library_aside(uint32_t id)
{
    LOCK();
    const bool is = alive(id) && apart(E(id)) && (find_twins(), aside(E(id)));
    UNLOCK();
    return is;
}

uint32_t library_elsewhere(uint32_t id)
{
    uint32_t run[RUN_MAX], n, is = LIB_NONE;
    LOCK();
    find_twins();
    /* lent, and nobody but other decks has it: that is known without the card, which a shuffle of them all would read once a song */
    const bool none = alive(id) && lent(E(id)) && !shadow(E(id)) && !s_served_slots;
    if (!none && alive(id) && (n = run_of(E(id)->song, run)))
        for (uint32_t i = 0; i < n; i++) {
            const entry_t *e = E(run[i]);
            if (!lent(e) && (is == LIB_NONE || !(e->flags & F_SERVED))) is = run[i];
        }
    UNLOCK();
    return is;
}

void library_ids(const char *path, char *track, char *file)
{
    track[0] = file[0] = 0;
    LOCK();
    const uint32_t id = *path ? find_path(path) : LIB_NONE;
    if (id != LIB_NONE) {
        const entry_t *e = E(id);
        more_t m;
        if (!no_track(e) && more_of(id, &m)) song_id_text(&m.track, track);
        const uint64_t f = file_of(id);
        if (f) snprintf(file, FILE_ID_TEXT, "%08x%08x", (unsigned)(f >> 32), (unsigned)f);
    }
    UNLOCK();
}

uint32_t library_find_track(const char *track)
{
    song_id_t t;
    uint32_t run[RUN_MAX], id = LIB_NONE;
    if (!song_id_read(&t, track)) return LIB_NONE;
    LOCK();
    if (run_of(song_of(&t), run)) id = run[0];
    UNLOCK();
    return id;
}

void library_made_from(const char *dst, const char *src, bool same)
{
    TAKE(s_file);
    settle();
    LOCK();
    const uint32_t d = find_path(dst);
    uint32_t s = find_path(src);
    if (s == LIB_NONE) s = find_gone(src);
    if (d != LIB_NONE && s != LIB_NONE && d != s && same == (E(d)->song != E(s)->song)) {
        more_t m;
        if (same) { if (more_of(s, &m)) join_song(d, &m); }
        else {
            song_id_random(&m.track);
            set_track(d, &m.track, 0);
        }
        write_song(d, "", "");
        s_twins_old = true;
    }
    const bool scanning = s_st.scanning;
    UNLOCK();
    GIVE(s_file);
    if (!scanning) flush_index();
}

uint32_t library_next_file(uint32_t from, uint64_t *file, uint32_t *ms)
{
    uint32_t id = LIB_NONE;
    LOCK();
    for (uint32_t i = from; i < s_slots; i++) {
        const entry_t *e = E(i);
        if (e->flags & (F_DEAD | F_SERVED) || e->of->format == MF_SCAPE) continue;
        nums_of(i, file, ms);                     /* in the order of the ids the table is read from first to last */
        if (!*file) continue;
        id = i;
        break;
    }
    UNLOCK();
    return id;
}

uint32_t library_files_between(uint32_t from, uint32_t to)
{
    uint32_t n = 0;
    LOCK();
    /* every song of the card gets a file ID as it is taken in: counted without reading each from the card */
    for (uint32_t i = from; i < s_slots && i < to; i++) n += !(E(i)->flags & (F_DEAD | F_SERVED)) && E(i)->of->format != MF_SCAPE;
    UNLOCK();
    return n;
}

/* Songs that a scan has read, but that are in no list yet: see batch_add */
typedef struct { uint32_t id, was; bool fresh; char date[24], source[64]; } batch_t;
static batch_t  *s_batch;
static uint32_t  s_nbatch, s_batch_cap;

/* The living songs with this file ID: each is shown to fn until it says false. Those that wait in memory, then those of files.tbl.
 * Lock held */
static void files_each(uint64_t file, bool (*fn)(uint32_t id, void *arg), void *arg)
{
    if (!file) return;
    for (uint32_t i = 0; i < s_nx; i++) {
        const uint32_t id = s_sorted[i];
        if (!(E(id)->flags & F_DEAD) && waits_as(id) == file && !fn(id, arg)) return;
    }
    for (uint32_t i = 0; i < s_nbatch; i++) {     /* read by the scan, in no list yet */
        const uint32_t id = s_batch[i].id;
        if (!(E(id)->flags & F_DEAD) && waits_as(id) == file && !fn(id, arg)) return;
    }
    uint32_t ids[RUN_MAX], n = 0, at = 0;
    flow_row_t r;
    many_reads(true);
    TAKE(s_read);
    if (s_lists[BY_FILE] && flow_list_find(s_lists[BY_FILE], file, "", 0, &at))
        for (; n < RUN_MAX && flow_list_at(s_lists[BY_FILE], at, &r) && r.key == file; at++) if (listed(r.n)) ids[n++] = r.n;
    GIVE(s_read);
    many_reads(false);
    for (uint32_t i = 0; i < n; i++) if (!fn(ids[i], arg)) return;
}
typedef struct { uint32_t card, served; } found_t;
static bool file_found(uint32_t id, void *arg)
{
    found_t *f = arg;
    if (mine(id)) { f->card = id; return false; }       /* one of the card before a server's */
    if (f->served == LIB_NONE) f->served = id;
    return true;
}
static uint32_t find_file(uint64_t file)                      /* lock held */
{
    found_t f = { LIB_NONE, LIB_NONE };
    files_each(file, file_found, &f);
    return f.card != LIB_NONE ? f.card : f.served;
}
uint16_t library_year(uint32_t id) { LOCK(); const uint16_t y = alive(id) ? E(id)->of->year : 0; UNLOCK(); return y == YEAR_UNREAD ? 0 : y; }
uint64_t library_song_key(uint32_t id) { LOCK(); const uint64_t k = alive(id) ? E(id)->song : 0; UNLOCK(); return k; }
uint64_t library_file_key(uint32_t id) { LOCK(); const bool ok = alive(id); UNLOCK(); return ok ? file_of(id) : 0; }
uint32_t library_of_song(uint64_t key)
{
    uint32_t run[RUN_MAX], id = LIB_NONE;
    if (!key) return LIB_NONE;
    LOCK();
    if (run_of(key, run)) id = run[0];
    UNLOCK();
    return id;
}
uint64_t library_song_now(uint64_t key) { LOCK(); const same_t *x = same_of(key); if (x) key = song_of(&x->to); UNLOCK(); return key; }
uint32_t library_of_file(uint64_t file) { LOCK(); const uint32_t id = file ? find_file(file) : LIB_NONE; UNLOCK(); return id; }
static void file_waits(uint32_t id, const uint64_t *file, uint32_t n, uint32_t *ids)
{
    const uint64_t f = E(id)->flags & F_DEAD ? 0 : waits_as(id);
    uint32_t lo = 0, hi = n;
    if (!f) return;
    while (lo < hi) { const uint32_t mid = (lo + hi) / 2; if (file[mid] < f) lo = mid + 1; else hi = mid; }
    for (; lo < n && file[lo] == f; lo++) if (ids[lo] == LIB_NONE || (mine(id) && !mine(ids[lo]))) ids[lo] = id;
}
void library_of_files(const uint64_t *file, uint32_t n, uint32_t *ids)
{
    many_reads(true);
    for (uint32_t from = 0, k; from < n; from += k) {        /* a few at a time: others want the lock too */
        k = n - from < 256 ? n - from : 256;
        const uint64_t *f = file + from;
        uint32_t *id = ids + from, at = 0;
        LOCK();
        for (uint32_t i = 0; i < k; i++) id[i] = LIB_NONE;
        for (uint32_t i = 0; i < s_nx; i++) file_waits(s_sorted[i], f, k, id);
        for (uint32_t i = 0; i < s_nbatch; i++) file_waits(s_batch[i].id, f, k, id);
        TAKE(s_read);
        flow_row_t r;
        for (uint32_t i = 0; s_lists[BY_FILE] && i < k; i++) {
            if (!f[i] || mine(id[i]) || !flow_list_find(s_lists[BY_FILE], f[i], "", 0, &at)) continue;
            for (; flow_list_at(s_lists[BY_FILE], at, &r) && r.key == f[i]; at++) if (listed(r.n)) { if (id[i] == LIB_NONE || mine(r.n)) id[i] = r.n; break; }
        }
        GIVE(s_read);
        UNLOCK();
    }
    many_reads(false);
}
typedef struct { uint64_t file; uint32_t at; } came_t;
static int came_first(const void *pa, const void *pb)
{
    const came_t *a = pa, *b = pb;
    return a->file != b->file ? (a->file < b->file ? -1 : 1) : a->at < b->at ? -1 : a->at > b->at;
}
uint32_t library_came(uint64_t **file, uint32_t **at)
{
    *file = NULL;
    *at = NULL;
    char p[260], *line = malloc(SONGS_LINE), *f[11];
    TAKE(s_file);
    if (s_songs) fflush(s_songs);
    FILE *in = line && s_index[0] && songs_name(p, sizeof p) ? fopen(p, "rb") : NULL;
    GIVE(s_file);                                 /* it is only added to: the rest needs no lock */
    if (in) setvbuf(in, NULL, _IOFBF, 16384);
    came_t *c = NULL;
    uint32_t n = 0, cap = 0, m = 0, latest = 0;
    while (in && fgets(line, SONGS_LINE, in)) {
        unsigned y, mo, d, h, mi;
        if (!split(line, f)) continue;
        /* One that came while the deck didn't know the time (a board without a clock, and no answer from the network yet)
         * has no date that can be used. The file is only added to, so it came after all that stand before it: it counts as
         * one minute later than the latest of those. */
        const bool dated = sscanf(f[6], "%4u-%2u-%2uT%2u:%2u", &y, &mo, &d, &h, &mi) == 5 && y >= 2000 && y <= 4000 && mo >= 1 && mo <= 12 && d >= 1 && d <= 31 && h <= 23 && mi <= 59;
        const uint32_t when = dated ? (((y - 2000) * 12 + mo - 1) * 31 + d - 1) * 1440 + h * 60 + mi + 1 : latest + 1;
        if (when > latest) latest = when;
        if (n == cap) {
            came_t *t = realloc(c, (cap = cap ? cap * 2 : 256) * sizeof *t);
            if (!t) break;
            c = t;
        }
        c[n++] = (came_t){ strtoull(f[0], NULL, 16), when };
    }
    if (in) fclose(in);
    free(line);
    if (n) qsort(c, n, sizeof *c, came_first);
    *file = malloc((n + 1) * sizeof **file);
    *at = malloc((n + 1) * sizeof **at);
    for (uint32_t i = 0; *file && *at && i < n; i++) if (!i || c[i].file != c[i - 1].file) { (*file)[m] = c[i].file; (*at)[m++] = c[i].at; }      /* one that was moved has several lines: it came with the first */
    free(c);
    return m;
}
bool library_one_song(uint64_t fa, uint64_t fb)
{
    LOCK();
    const uint32_t a = find_file(fa), b = find_file(fb);
    const bool is = a != LIB_NONE && b != LIB_NONE && E(a)->song == E(b)->song;
    UNLOCK();
    return is;
}

static bool own_song(uint32_t id)                             /* it stays one, whatever it sounds like */
{
    char t[LIB_TITLE_MAX];
    const entry_t *e = E(id);
    if (!(e->flags & F_OURS)) return false;
    const size_t n = strlen(title_of(id, t));
    return e->of->from == FROM_LIVE || (n > 9 && (!strcmp(t + n - 9, " (edited)") || !strcmp(t + n - 9, " (speech)")));
}

bool library_same(uint64_t fa, uint64_t fb)
{
    TAKE(s_file);
    settle();
    LOCK();
    const uint32_t a = find_file(fa), b = find_file(fb);
    bool ok = mine(a) && mine(b) && a != b;            /* another deck decides that for its own */
    more_t ma, mb;
    if (ok && E(a)->song != E(b)->song && (ok = !own_song(a) && !own_song(b) && more_of(a, &ma) && more_of(b, &mb))) {
        /* the one whose first line in songs.tsv is further up was here first */
        const bool a_first = ma.origin && (!mb.origin || ma.origin < mb.origin);
        const more_t *with = a_first ? &ma : &mb, *other = a_first ? &mb : &ma;
        const uint64_t songs[2] = { E(a_first ? a : b)->song, E(a_first ? b : a)->song };
        const hot_t ha = heard_of(E(a)->song), hb = heard_of(E(b)->song);
        const same_t pair = { .from = songs[1], .was = other->track, .to = with->track, .origin = with->origin };
        ok = same_put(&pair);                     /* that is all that is kept of it: the files' rows stay as they are */
        for (int k = 0; ok && k < 2; k++) {
            uint32_t run[RUN_MAX];
            const uint32_t n = run_of(songs[k], run);
            for (uint32_t i = 0; i < n; i++) {
                entry_t *e = E(run[i]);
                if (!k || lent(e)) continue;
                e->song = songs[0];
                unlist(run[i]);
                if (!(e->flags & F_SERVED)) write_song(run[i], "", "");
            }
        }
        if (ok) heard_put(songs[0], ha.plays + hb.plays, ha.heard > hb.heard ? ha.heard : hb.heard);
        s_twins_old = true;
        s_joined = true;
    }
    UNLOCK();
    GIVE(s_file);
    return ok;
}

void library_keep(void)
{
    LOCK();
    const bool now = s_joined && !s_st.scanning;
    if (now) s_joined = false;
    UNLOCK();
    if (now) flush_index();
}

bool library_origin(uint32_t id, lib_origin_t *out)
{
    memset(out, 0, sizeof *out);
    TAKE(s_file);
    LOCK();
    const bool here = alive(id) && !(E(id)->flags & F_SERVED);
    UNLOCK();
    more_t m;
    const uint32_t at = here && more_of(id, &m) ? m.origin : 0;
    char *b = malloc(SONGS_LINE), *f[11];
    song_id_t t;
    const bool ok = at && b && song_line(at, b, f) && song_id_read(&t, f[1]) && !memcmp(&t, &m.track, sizeof t);
    if (ok) {
        for (int i = 1; i < FROM_KINDS; i++) if (!strcmp(f[4], media_from_word(i))) out->what = (uint8_t)i;
        snprintf(out->from, sizeof out->from, "%s", f[5]);
        snprintf(out->when, sizeof out->when, "%s", f[6]);
        snprintf(out->device, sizeof out->device, "%s", device_name(s_dev));
    }
    free(b);
    GIVE(s_file);
    return ok;
}

/* Songs that a scan has read, but that are in no list yet, nor known by a track ID. s_file held for all of it */
static uint32_t *s_told, s_ntold;                 /* those of them that s_new is to hear of */
static time_t    s_settled;

static bool in_batch(uint32_t id)
{
    if (lent(E(id))) return E(id)->seen & LIMBO;
    for (uint32_t i = 0; i < s_nbatch; i++) if (s_batch[i].id == id) return true;
    return false;
}

static bool batch_add(uint32_t id, uint32_t was, bool fresh, const media_info_t *mi)
{
    if (s_nbatch == s_batch_cap) {
        batch_t *b = realloc(s_batch, (s_batch_cap + BATCH_MIN) * sizeof *b);
        if (!b) return false;
        s_batch = b;
        s_batch_cap += BATCH_MIN;
    }
    batch_t *b = &s_batch[s_nbatch++];
    *b = (batch_t){ .id = id, .was = was, .fresh = fresh };
    snprintf(b->date, sizeof b->date, "%s", mi->date);
    snprintf(b->source, sizeof b->source, "%s", mi->source);
    return true;
}
static bool batch_due(void)
{
    return s_nbatch >= BATCH_MAX || (s_nbatch >= COUNT() / 4 && s_nbatch && (s_nbatch >= BATCH_MIN || llabs((long long)(time(NULL) - s_settled)) >= BATCH_S));
}

/* Puts the batch in its places. Sorting it reads nothing from the card, and then the table of titles is read and written once:
 * each song for itself would mean some 16 looks at the card, all over it. Then it is seen which songs they are */
static void settle(void)
{
    TAKE(s_file);
    const uint32_t n = s_nbatch;
    if (!n) { GIVE(s_file); return; }
    batch_t *b = s_batch;
    s_batch = NULL;
    s_nbatch = s_batch_cap = 0;
    uint32_t *ids = malloc(n * sizeof *ids), *told = realloc(s_told, (s_ntold + n) * sizeof *told), k = 0;
    if (told) s_told = told;
    LOCK();
    const bool ok = ids && sorted_room(n);
    for (uint32_t i = 0; i < n; i++) {
        if (E(b[i].id)->flags & F_DEAD) continue;                     /* removed meanwhile */
        if (ok) ids[k++] = b[i].id; else { gone(b[i].id); s_st.full = true; }
    }
    UNLOCK();
    if (k) {
        sort_titles(ids, k);
        LOCK();
        uint32_t w = 0;
        for (uint32_t i = 0; i < k; i++) if (!(E(ids[i])->flags & F_DEAD)) ids[w++] = ids[i];
        k = w;
        sorted_room(k);                           /* a server's songs may have come; what was there stays, whatever this says */
        if (s_nx + k <= s_sorted_cap) {
            merge(s_titles, s_nx, ids, k, cmp_titles);
            qsort(ids, k, sizeof *ids, cmp_sort);
            merge(s_sorted, s_nx, ids, k, cmp_ids);
            s_nx += k;
        } else for (uint32_t i = 0; i < k; i++) { gone(ids[i]); s_st.full = true; }
        s_twins_old = true;
        UNLOCK();
        char *path = malloc(LIB_PATH_MAX);
        for (uint32_t i = 0; path && i < n; i++) {
            LOCK();
            if (!(E(b[i].id)->flags & F_DEAD)) {
                path_of(b[i].id, path);
                if (!who_is_it(b[i].id, b[i].was, b[i].date, b[i].source, path) && b[i].fresh && told) s_told[s_ntold++] = b[i].id;
            }
            UNLOCK();
        }
        free(path);
    }
    free(ids);
    free(b);
    s_settled = time(NULL);
    GIVE(s_file);
}

static void tell_new(void)                        /* no lock held: who hears of it may ask for others */
{
    TAKE(s_file);
    uint32_t *ids = s_told, n = s_ntold;
    s_told = NULL;
    s_ntold = 0;
    GIVE(s_file);
    lib_track_t *t = n ? malloc(sizeof *t) : NULL;
    for (uint32_t i = 0; t && s_new && i < n; i++) if (library_get(ids[i], t)) s_new(t);
    free(t);
    free(ids);
}

/* The song at path: known already, or read and taken in. LIB_NONE if it isn't playable. later: with the batch. anew: read it, known or not */
static uint32_t see_file(const char *path, uint64_t size, int64_t mtime, bool later, bool anew)
{
    bool is = false;                              /* here already; only the year is missing */
    LOCK();
    uint32_t id = find_path(path);
    if (id != LIB_NONE && !(E(id)->flags & F_OURS) && E(id)->of->album[album_only(E(id)->of->album, E(id)->track_no)]) anew = true;     /* from before that was known */
    if (id != LIB_NONE && !anew) {
        entry_t *e = E(id);
        if (e->of->from && same_file(id, size, mtime, &s_seen_ms)) { e->seen = s_pass; is = true; if (e->of->year != YEAR_UNREAD) { UNLOCK(); return id; } }
    }
    UNLOCK();

    /* new or changed: reading it is the slow part, so not under the lock */
    media_info_t *mi = malloc(sizeof *mi);
    lib_track_t *t = calloc(1, sizeof *t);
    uint32_t got = LIB_NONE;
    bool fresh = false;
    s_probes++;
    bool read = false;
    if (mi && t) {
        if (s_open_as[0]) {                       /* where the listing found it; if that holds no more, by its path, and the look begins anew */
            errno = 0;
            read = media_probe(s_open_as, mi) == 0;
            if (!read && errno == EBADF) s_stale = true;
            s_open_as[0] = 0;
        }
        read = read || media_probe(path, mi) == 0;
    }
    if (read) {
        snprintf(t->path, sizeof t->path, "%s", path);
        fill_from_probe(t, mi);
        t->size = size;
        t->mtime = mtime;
        TAKE(s_file);
        LOCK();
        id = find_path(path);                     /* the recorder may have added it meanwhile */
        if (id != LIB_NONE && !anew && same_file(id, size, mtime, &s_seen_ms)) {
            E(id)->seen = s_pass;
            if (!E(id)->of->from) now_from(id, t->from);
            if (E(id)->of->year == YEAR_UNREAD) now_year(id, t->year);
            got = id;
        } else {
            const uint32_t was = id != LIB_NONE ? id : find_gone(path);
            fresh = id == LIB_NONE;
            if (id != LIB_NONE) { gone(id); drop_dead(); }
            s_seen_ms = t->duration_ms;
            got = take(t, later ? LATER : IN_ORDER, 0);
            if (got != LIB_NONE) {
                s_st.added++;
                if (!later && fresh && t->format != MF_SCAPE) s_all_ms += t->duration_ms;
                if (!later) fresh = !who_is_it(got, was, mi->date, mi->source, path) && fresh;
                else {
                    if (!batch_add(got, was, fresh && s_tell_new && !t->ours, mi)) { gone(got); s_st.full = true; got = LIB_NONE; }
                    fresh = false;
                }
            }
        }
        UNLOCK();
        GIVE(s_file);
        if (fresh && got != LIB_NONE && s_tell_new && s_new && !t->ours) s_new(t);
    } else if (is) {
        LOCK();
        if (alive(id) && same_file(id, size, mtime, &s_seen_ms)) { now_year(id, 0); got = id; }
        UNLOCK();
    } else {
        s_st.unreadable++;
    }
    free(mi);
    free(t);
    return got;
}

static char s_walk[512] IN_PSRAM;                          /* the path being looked at */

/* The card is gone through in the order in which its folders have their items: a file is looked at as it is listed, and nothing is sorted. The
 * folders in a folder are looked into after that, FOLDERS_MOST at a time, so that a listing isn't left for another one at each of them. That
 * is all that is kept in memory of a folder, however much there is in it */
#define FOLDERS_MOST 256
typedef struct { uint32_t name; spot_t at; } in_t;     /* name: where in the text it is. at: where on the card */
typedef struct { in_t *e; char *text; uint32_t n, cap, len, room; } folder_t;
static bool folder_add(folder_t *f, const char *name, const spot_t *at)
{
    const uint32_t n = (uint32_t)strlen(name) + 1;
    if (f->n == f->cap) { in_t *e = realloc(f->e, (f->cap + 32) * sizeof *e); if (!e) return false; f->e = e; f->cap += 32; }
    if (f->len + n > f->room) { char *t = realloc(f->text, f->room + n + 1024); if (!t) return false; f->text = t; f->room += n + 1024; }
    memcpy(f->text + f->len, name, n);
    f->e[f->n++] = (in_t){ f->len, *at };
    f->len += n;
    return true;
}
/* A song in s_walk's folder, the next in the listing? */
static bool is_song(size_t len, bool is_dir) { return !is_dir && s_walk[len + 1] != '.' && media_fmt_from_path(s_walk) != MF_UNKNOWN && strlen(s_walk) < LIB_PATH_MAX; }

/* More songs came into the folder, and with them it may say other things about those that were there. The new ones are in the batch */
static bool name_again(size_t len, void (*tick)(void), const spot_t *at)
{
    dir_t d;
    s_walk[len] = 0;
    if (!dir_open(&d, s_walk, at)) return false;
    bool is_dir = false;
    uint64_t size = 0;
    int64_t mtime = 0;
    spot_t spot;
    memset(&spot, 0, sizeof spot);
    int r;
    while (!s_st.full && !s_stale && (s_walk[len] = '/', r = dir_next(&d, s_walk + len + 1, sizeof s_walk - len - 1, &is_dir, &size, &mtime, at ? &spot : NULL)) > 0) {
        const bool song = is_song(len, is_dir);
        is_dir = false;
        if (!song) continue;
        TAKE(s_file);
        LOCK();
        const uint32_t id = find_path(s_walk);
        UNLOCK();
        const bool is = id != LIB_NONE && !in_batch(id) && (names_for(s_walk), other_names(id, s_walk));
        GIVE(s_file);
        if (!is) continue;
        if (tick) tick();
        see_file(s_walk, size, mtime, true, true);
    }
    dir_close(&d);
    s_walk[len] = 0;
    return !s_st.full && !s_stale;
}

/* ---- the last look ----
 * Tables/walk.tbl: every folder and file with its size and date, in the order in which the walk came to them, which is the card's own. The walk
 * makes it and the next one is held against it, row by row: a file that is as it was costs no look into the other tables, which have it somewhere
 * else each time. It is a short cut and nothing more: whatever isn't exactly so goes through see_file, and without the table everything does.
 *
 * Where a folder has something else than its next row, that may be new, or the row's may be gone, or they changed places: the card has no order
 * that would tell. So rows are set aside until one fits, and those are asked first from then on; what is left of them at the end of the folder
 * is gone. No more than ASIDE_MOST are, whatever became of the card: what isn't found among them is looked up as if there were no table.
 * Nothing is written while nothing differs. From the first difference on the rows go to a new table, with those before it copied. */
enum { ROW_FILE = 0x314B4C57, ROW_IN = 0x324B4C57, ROW_OUT = 0x334B4C57 };      /* "WLK1"...: each row's key. IN: a folder, with all rows up to its OUT */
#define ASIDE_MOST 256
typedef struct { uint32_t kind, id, ms; uint64_t size, song; int64_t mtime; char name[LIB_PATH_MAX]; } was_here_t;     /* song: whose id that was */
typedef struct { uint32_t row, tag; } aside_t;
typedef struct { bool is; uint32_t next, n, from; aside_t *aside; } level_t;     /* a folder's rows. is: there are some. from: where among those aside the last one was */
static struct {
    flow_list_t *old;
    flow_out_t  *out;
    bool         bad;                             /* no table can be made this time */
    was_here_t   row;                             /* the one last_find found */
} *s_last;

static bool last_read(uint32_t i, was_here_t *to)
{
    flow_row_t r;
    to->kind = ROW_OUT;                           /* the folder all are in has no row; it ends where the table does */
    to->name[0] = 0;
    if (!s_last->old || i > flow_list_rows(s_last->old)) return false;
    if (i == flow_list_rows(s_last->old)) return true;
    if (!flow_list_at(s_last->old, i, &r) || (r.key != ROW_FILE && r.key != ROW_IN && r.key != ROW_OUT)) return false;
    flow_cols_t c = flow_cols(&r);
    to->kind = (uint32_t)r.key;
    to->id = r.n;
    if (to->kind == ROW_OUT) return true;
    snprintf(to->name, sizeof to->name, "%s", flow_text(&c));
    if (to->kind == ROW_IN) return !c.bad;
    to->size = flow_num(&c);
    to->mtime = (int64_t)flow_num(&c);
    to->ms = (uint32_t)flow_num(&c);
    to->song = flow_num(&c);
    return !c.bad;
}
static void last_give_up(void) { if (s_last->out) flow_done(s_last->out, false); s_last->out = NULL; s_last->bad = true; }
static void last_put(const was_here_t *w)
{
    static flow_new_t x IN_PSRAM;                          /* one scan at a time */
    if (!s_last || !s_last->out) return;
    flow_new(&x, w->kind, w->kind == ROW_FILE ? w->id : 0, 0);
    if (w->kind != ROW_OUT) flow_add_text(&x, w->name);
    if (w->kind == ROW_FILE) { flow_add_num(&x, w->size); flow_add_num(&x, (uint64_t)w->mtime); flow_add_num(&x, w->ms); flow_add_num(&x, w->song); }
    if (x.full || !flow_put(s_last->out, &x.r)) last_give_up();
}
/* The first difference: a new table, which begins with so many rows of the old one. All of them were met one after the other */
static void last_out(uint32_t rows)
{
    char p[300], dir[300];
    was_here_t *w;
    if (s_last->out || s_last->bad) return;
    if (!table_name(p, sizeof p, "walk.tbl") || !(w = malloc(sizeof *w))) { s_last->bad = true; return; }
    snprintf(dir, sizeof dir, "%s", p);
    *strrchr(dir, '/') = 0;
    mkdir(dir, 0777);
    s_last->bad = !(s_last->out = flow_out_list(p, NULL, 0));
    for (uint32_t i = 0; s_last->out && i < rows; i++) if (last_read(i, w)) last_put(w); else last_give_up();
    free(w);
}
static void last_drop(void)
{
    if (!s_last) return;
    if (s_last->out) flow_done(s_last->out, false);
    flow_list_free(s_last->old);
    free(s_last);
    s_last = NULL;
}
static bool any_mine(void) { for (uint32_t i = 0; i < s_slots; i++) if (!(E(i)->flags & (F_DEAD | F_SERVED))) return true; return false; }
static void last_begin(level_t *top)
{
    char p[300];
    last_drop();
    *top = (level_t){ 0 };
    if (!s_index[0] || !table_name(p, sizeof p, "walk.tbl") || !(s_last = calloc(1, sizeof *s_last))) return;
    LOCK();
    const bool any = any_mine();                  /* else the ids are given out anew */
    UNLOCK();
    if (any) s_last->old = flow_list(p);
    top->is = s_last->old != NULL;
    if (!top->is) last_out(0);
}
/* The row after this one, or after the OUT of the folder that begins there. false: the table can't be read */
static bool last_skip(uint32_t *row, was_here_t *w)
{
    uint32_t deep = 0;
    do {
        if (!last_read(*row, w) || (w->kind == ROW_OUT && !deep)) return false;
        deep += w->kind == ROW_IN;
        deep -= w->kind == ROW_OUT;
        ++*row;
    } while (deep);
    return true;
}
static uint32_t last_tag(uint32_t kind, const char *name) { return hash_str(name) ^ kind; }
/* The row of what the walk came to: in s_last->row, and its place. false: there is none, or none is known */
static bool last_find(level_t *l, uint32_t kind, const char *name, uint32_t *at)
{
    was_here_t *w = s_last ? &s_last->row : NULL;
    if (!w || !l->is) return false;
    if (!last_read(l->next, w)) { last_out(l->next); l->is = false; return false; }
    if (w->kind == kind && !strcmp(w->name, name)) { *at = l->next; return true; }
    last_out(l->next);
    if (!l->aside && !(l->aside = malloc(ASIDE_MOST * sizeof *l->aside))) { l->is = false; return false; }
    const uint32_t tag = last_tag(kind, name);
    for (uint32_t k = 0; k < l->n; k++) {
        const uint32_t i = (l->from + k) % l->n;
        if (l->aside[i].tag != tag || !last_read(l->aside[i].row, w) || w->kind != kind || strcmp(w->name, name)) continue;
        *at = l->aside[i].row;
        memmove(l->aside + i, l->aside + i + 1, (--l->n - i) * sizeof *l->aside);
        l->from = i < l->n ? i : 0;
        return true;
    }
    while (l->n < ASIDE_MOST) {
        const uint32_t row = l->next;
        if (!last_read(row, w)) { l->is = false; return false; }
        if (w->kind == ROW_OUT) return false;
        if (w->kind == kind && !strcmp(w->name, name)) { *at = row; return true; }
        l->aside[l->n++] = (aside_t){ row, last_tag(w->kind, w->name) };
        if (!last_skip(&l->next, w)) { l->is = false; return false; }
    }
    return false;
}
/* The folder is through. Rows that are left are of what is gone. next: behind its OUT then */
static void last_leave(level_t *l)
{
    free(l->aside);
    l->aside = NULL;
    if (!s_last || !l->is) return;
    was_here_t *w = &s_last->row;
    if (last_read(l->next, w) && w->kind != ROW_OUT) {
        last_out(l->next);
        while (last_skip(&l->next, w)) { }
    }
    if (!last_read(l->next, w)) { last_out(l->next); l->is = false; return; }
    l->next++;
}
/* The song of a row whose file is as it was, seen now; LIB_NONE: see_file has to look. dir: so much of s_walk is its folder */
static uint32_t last_same(const was_here_t *w, size_t dir, uint64_t size, int64_t mtime)
{
    uint32_t id = LIB_NONE;
    if (w->size != size || w->mtime != mtime) return LIB_NONE;
    LOCK();
    if (mine(w->id) && alive(w->id)) {
        entry_t *e = E(w->id);
        const shared_t *of = e->of;
        if (e->song == w->song && of->from && of->year != YEAR_UNREAD && !strncmp(of->dir, s_walk, dir) && !of->dir[dir] &&
            (e->flags & F_OURS || !of->album[album_only(of->album, e->track_no)])) { e->seen = s_pass; s_seen_ms = w->ms; s_st.same++; id = w->id; }
    }
    UNLOCK();
    return id;
}
/* The song of the file in s_walk, by the last look or by see_file, and its row for the next one. One that can't be read has a row, too */
static uint32_t last_or_look(level_t *l, size_t dir, uint64_t size, int64_t mtime)
{
    static was_here_t now IN_PSRAM;
    uint32_t at = 0;
    const bool is = last_find(l, ROW_FILE, s_walk + dir + 1, &at);
    uint32_t id = is ? last_same(&s_last->row, dir, size, mtime) : LIB_NONE;
    if (id == LIB_NONE) id = see_file(s_walk, size, mtime, true, false);
    if (!s_last) return id;
    now = (was_here_t){ .kind = ROW_FILE, .id = id, .ms = id == LIB_NONE ? 0 : s_seen_ms, .size = size, .mtime = mtime };
    snprintf(now.name, sizeof now.name, "%s", s_walk + dir + 1);
    LOCK();
    if (id != LIB_NONE) now.song = E(id)->song;
    UNLOCK();
    const was_here_t *w = &s_last->row;
    if (is && (w->id != id || w->ms != now.ms || w->size != size || w->mtime != mtime || w->song != now.song)) last_out(at);
    last_put(&now);
    if (is && at == l->next) l->next++;
    return id;
}
/* All of it was looked at, and the new songs are in their places: their numbers may be others now than when they were met */
static void last_done(void)
{
    char p[300];
    if (!s_last || !s_last->out || !table_name(p, sizeof p, "walk.tbl")) { last_drop(); return; }
    flow_list_free(s_last->old);
    s_last->old = NULL;
    const bool ok = flow_done(s_last->out, true);
    s_last->out = NULL;
    if (ok && s_st.added && (s_last->old = flow_list(p))) {
        const uint32_t n = flow_list_rows(s_last->old);
        was_here_t *w = &s_last->row;
        uint32_t i = 0;
        for (; i < n && !s_last->bad && last_read(i, w); i++) {
            LOCK();
            const uint64_t song = w->kind == ROW_FILE && alive(w->id) ? E(w->id)->song : w->song;
            UNLOCK();
            if (w->kind == ROW_FILE && song != w->song) last_out(i);
            w->song = song;
            last_put(w);
        }
        if (i == n && s_last->out) { flow_list_free(s_last->old); s_last->old = NULL; flow_done(s_last->out, true); s_last->out = NULL; }
    }
    last_drop();
}

static bool s_spots;                              /* folders are opened from where they were listed: until that went wrong too often in one pass */
/* Where names_for finds the folder that is being looked at. s_file */
static void here_is(size_t len, const spot_t *at)
{
    TAKE(s_file);
    s_here.is = at != NULL;
    if (at) { s_here.at = *at; snprintf(s_here.dir, sizeof s_here.dir, "%.*s", (int)len, s_walk); }
    GIVE(s_file);
}
/* One file that was listed. false: memory is full */
static bool walk_file(level_t *l, size_t len, uint64_t size, int64_t mtime, const spot_t *spot, void (*tick)(void))
{
    if (tick) tick();
    open_as(spot, s_walk);
    const uint32_t id = last_or_look(l, len, size, mtime);
    open_as(NULL, s_walk);
    if (id != LIB_NONE) { LOCK(); s_st.bytes += size; if (!(E(id)->flags & F_TWIN) && E(id)->of->format != MF_SCAPE) s_sum_ms += s_seen_ms; UNLOCK(); }
    if (s_st.full) return false;
    TAKE(s_file);
    LOCK();
    const bool years = s_ndirty >= BATCH_MAX;                         /* written down now and then: a pass through all files takes a while */
    UNLOCK();
    const bool due = batch_due() || years;
    GIVE(s_file);
    if (due && s_last) flow_list_rest(s_last->old);                   /* that needs many files at once */
    if (due) { if (s_index[0]) flush_index(); else settle(); tell_new(); }
    return true;
}
/* s_walk's folder, len long, and those in it. at: where it is, if known. l: its rows of the last look. false: the card failed, or memory is full */
static bool walk(size_t len, int depth, void (*tick)(void), const spot_t *at, level_t *l)
{
    dir_t d;
    folder_t f = { 0 };
    if (!s_spots) at = NULL;
    if (!dir_open(&d, s_walk, at)) return false;
    here_is(len, at);
    bool ok = true, more = true, news = false;
    uint32_t listed = 0;                          /* so many items */
    for (int again = 2; ok && more;) {
        bool is_dir = false;
        uint64_t size = 0;
        int64_t mtime = 0;
        spot_t spot;
        memset(&spot, 0, sizeof spot);
        s_walk[len] = '/';
        int r = dir_next(&d, s_walk + len + 1, sizeof s_walk - len - 1, &is_dir, &size, &mtime, s_spots ? &spot : NULL);
        if (!s_stale && r < 0 && again-- > 0) {   /* exFAT: a folder that grew meanwhile can't be read on from here. From the top, to where this was */
            s_walk[len] = 0;
            dir_close(&d);
            if (!dir_open(&d, s_walk, at)) { free(f.e); free(f.text); return false; }
            s_walk[len] = '/';
            for (uint32_t i = 0; i < listed && (r = dir_next(&d, s_walk + len + 1, sizeof s_walk - len - 1, &is_dir, &size, &mtime, s_spots ? &spot : NULL)) > 0; i++) { }
            continue;
        }
        if (s_stale || r < 0) { ok = false; break; }
        more = r > 0;
        listed += more;
        const size_t n = strlen(s_walk);
        if (!more) {
            if (s_folder_old || news) ok = name_again(len, tick, at);
        } else if (s_walk[len + 1] == '.') continue;                  /* hidden, and macOS "._" files */
        else if (is_dir) {
            if (depth < MAX_DEPTH && n < LIB_PATH_MAX) ok = folder_add(&f, s_walk + len + 1, &spot);
        } else if (media_fmt_from_path(s_walk) != MF_UNKNOWN) {
            const uint32_t added = s_st.added;
            if (n >= LIB_PATH_MAX) s_st.too_long++;
            else ok = walk_file(l, len, size, mtime, s_spots ? &spot : NULL, tick) && !s_stale;
            news = news || s_st.added != added;
        }
        if (!ok || !f.n || (more && f.n < FOLDERS_MOST)) continue;
        for (uint32_t i = 0; ok && i < f.n; i++) {                    /* the folders in it so far */
            static was_here_t w IN_PSRAM;                                      /* no longer needed when the next folder's is made */
            level_t in = { 0 };
            uint32_t row = 0;
            in.is = last_find(l, ROW_IN, f.text + f.e[i].name, &row);
            const bool next = in.is && row == l->next;
            in.next = row + 1;
            w = (was_here_t){ .kind = ROW_IN };
            snprintf(w.name, sizeof w.name, "%s", f.text + f.e[i].name);
            last_put(&w);
            snprintf(s_walk + len, sizeof s_walk - len, "/%s", w.name);
            ok = walk(strlen(s_walk), depth + 1, tick, &f.e[i].at, &in);
            if (!ok) { free(in.aside); break; }
            last_leave(&in);
            w = (was_here_t){ .kind = ROW_OUT };
            last_put(&w);
            if (next) { if (in.is) l->next = in.next; else l->is = false; }
        }
        f.n = f.len = 0;
        s_walk[len] = 0;
        here_is(len, at);
    }
    dir_close(&d);
    s_walk[len] = 0;
    free(f.e);
    free(f.text);
    return ok;
}

int library_scan(void (*tick)(void))
{
    LOCK();
    if (s_st.scanning) { UNLOCK(); return -1; }
    s_st = (lib_status_t){ .scanning = true };
    s_pass++;
    s_sum_ms = 0;
    s_tell_new = any_mine();
    UNLOCK();
    TAKE(s_file);
    s_settled = time(NULL);
    forget_copied();
    forget_old();
    GIVE(s_file);
    snprintf(s_walk, sizeof s_walk, "%s", s_dir);
    char mark[300];
    const bool marks = s_index[0] && table_name(mark, sizeof mark, "names.2");
    s_folder_old = marks && s_tell_new && access(mark, F_OK);
    many_reads(true);                             /* each file is held against its row: a folder's rows are beside each other, a piece has 32 */
    /* Something else may write to the card meanwhile: a recording, a song that is sent. Then what was listed of that folder is no more to be
     * trusted, and the card is gone through again from the beginning, which is quick for what was seen already. After three such times in a pass
     * by paths alone, which nothing can make stale, so that it ends. */
    bool ok;
    for (int again = 0;; again++) {
        s_stale = false;
        s_spots = again < 3;
        level_t top;
        last_begin(&top);
        ok = walk(strlen(s_walk), 1, tick, NULL, &top);
        if (ok) last_leave(&top); else free(top.aside);
        if (!s_stale) break;
        TAKE(s_file);
        s_folder_dir[0] = 0;                      /* what was seen of a folder may be no longer so */
        GIVE(s_file);
        LOGI("the card changed while it was looked through: once more from the beginning");
        snprintf(s_walk, sizeof s_walk, "%s", s_dir);
        LOCK();
        s_sum_ms = 0;
        s_st.bytes = 0;
        s_st.same = 0;
        s_st.again++;
        UNLOCK();
    }
    many_reads(false);
    settle();
    if (ok) last_done(); else last_drop();
    LOCK();
    if (ok) {                                     /* only a complete look can tell what is gone */
        for (uint32_t i = 0; i < s_slots; i++) {
            entry_t *e = E(i);
            if (!(e->flags & (F_DEAD | F_SERVED)) && e->seen != s_pass) { gone(i); s_st.removed++; }
        }
        if (s_st.removed) drop_dead();
        s_all_ms = s_sum_ms;
        s_summed = true;
    }
    s_st.whole = ok;
    s_st.scanning = false;
    s_tell_new = false;
    UNLOCK();
    TAKE(s_file);
    forget_old();
    GIVE(s_file);
    flush_index();
    if (ok && marks && access(mark, F_OK)) { FILE *f = fopen(mark, "wb"); if (f) fclose(f); }
    TAKE(s_file);
    s_here.is = false;
    free(s_folder);
    s_folder = NULL;
    s_folder_dir[0] = 0;
    s_folder_old = false;
    GIVE(s_file);
    tell_new();
    LOGI("%u songs (%u read, %u removed, %u unreadable, %u paths too long)%s", (unsigned)COUNT(), (unsigned)s_st.added,
         (unsigned)s_st.removed, (unsigned)s_st.unreadable, (unsigned)s_st.too_long,
         s_st.full ? ": library full" : ok ? "" : ": card not read to the end");
    return ok ? 0 : -1;
}

static void lent_load(void);
static void init_tables(const char *lib_dir, const char *index_path)
{
#ifndef ESP_PLATFORM
    static bool made;
    if (!made) {
        pthread_mutexattr_t a;
        pthread_mutexattr_init(&a);
        pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
        pthread_mutex_init(&s_lock, &a);
        pthread_mutex_init(&s_file, &a);
        pthread_mutex_init(&s_read, &a);
        pthread_mutex_init(&s_way, &a);
        pthread_mutex_init(&s_brief, &a);
        made = true;
    }
#endif
#if defined(ESP_PLATFORM) && !defined(LIB_SPINLOCKS)
    if (!s_lock) s_lock = xSemaphoreCreateRecursiveMutex();
    if (!s_file) s_file = xSemaphoreCreateRecursiveMutex();
    if (!s_read) s_read = xSemaphoreCreateRecursiveMutex();
    if (!s_way) s_way = xSemaphoreCreateRecursiveMutex();
    if (!s_brief) s_brief = xSemaphoreCreateRecursiveMutex();
#endif
    snprintf(s_dir, sizeof s_dir, "%s", lib_dir);
    snprintf(s_index, sizeof s_index, "%s", index_path ? index_path : "");
    s_probes = 0;
    s_dev[0] = 0;
    LOCK();
    s_st.whole = false;
    s_all_ms = 0;
    s_summed = false;
    free_all();
    load_index();
    lent_load();
    one_spelling();
    UNLOCK();
}

int library_init_at(const char *lib_dir, const char *index_path)
{
    init_tables(lib_dir, index_path);
    return library_scan(NULL);
}

#ifdef ESP_PLATFORM
int library_init(void)
{
    init_tables(TD_LIB_DIR, TD_ROOT "/index.bin");
    LOGI("%u songs in the index", (unsigned)COUNT());
    return 0;
}
#endif

void library_status(lib_status_t *out) { LOCK(); *out = s_st; UNLOCK(); }
uint32_t library_count(void)
{
    if (!s_shadows) return COUNT();
    LOCK();
    find_twins();                                 /* which of the others' songs are here as well */
    const uint32_t n = COUNT() - s_shadows;
    UNLOCK();
    return n;
}
uint64_t library_ms(void)
{
    LOCK();
    uint64_t ms = s_summed ? s_all_ms + s_lent_ms : 0;
    for (uint32_t i = 0; s_summed && i < s_served_slots; i++) { const entry_t *e = E(SERVED_ID + i); if (!(e->flags & (F_DEAD | F_TWIN))) ms += e->rest->duration_ms; }
    UNLOCK();
    return ms;
}
uint32_t library_probe_count(void) { return s_probes; }

/* ---- reading the tables ------------------------------------------------------------------ */
static void copy_out(uint32_t id, lib_track_t *o)
{
    const entry_t *e = E(id);
    o->id = id;
    o->path[0] = o->title[0] = 0;
    snprintf(o->artist, sizeof o->artist, "%s", e->of->shown);
    snprintf(o->album, sizeof o->album, "%s", e->of->album);
    snprintf(o->genre, sizeof o->genre, "%s", e->of->genre);
    o->track_no = e->track_no;
    o->track_total = e->of->track_total;
    o->duration_ms = 0;                           /* copy_more */
    o->sample_rate = e->of->sample_rate;
    o->channels = e->of->channels;
    o->format = e->of->format;
    o->has_art = e->flags & F_ART;
    o->partial = e->flags & F_PARTIAL;
    o->ours = e->flags & F_OURS;
    o->from = e->of->from;
    o->year = e->of->year;
    o->served = e->flags & F_SERVED;
    snprintf(o->place, sizeof o->place, "%s", e->of->place);
    o->size = 0;
    o->mtime = lent(e) ? e->of->by : e->flags & F_SERVED ? e->rest->mtime : 0;
}

static void copy_more(lib_track_t *o)             /* no lock held: this waits for the card */
{
    more_t m;
    more_of(o->id, &m);
    snprintf(o->path, sizeof o->path, "%s", m.path);
    snprintf(o->title, sizeof o->title, "%s", m.title);
    o->size = m.size;
    o->duration_ms = m.duration_ms;
    if (!o->served) o->mtime = m.mtime;
    LOCK();
    const uint64_t song = known(o->id) ? E(o->id)->song : 0;
    UNLOCK();
    o->plays = song ? heard_of(song).plays : 0;
}

/* All of the songs in browse order, into ids (room for cap); lock held. Returns how many */
static uint32_t all_in(int kind, uint32_t *ids, uint32_t cap)
{
    uint32_t n = 0, id;
    mend();
    cur_t *c = cur_new(kind, kind == BY_TITLE ? s_titles : s_sorted, s_nx, SHOWN);
    while (c && n < cap && cur_next(c, &id, NULL)) ids[n++] = id;
    cur_free(c);
    return n;
}

bool library_at(uint32_t pos, lib_track_t *out)
{
    LOCK();
    uint32_t id = LIB_NONE;
    mend();
    cur_t *c = pos < COUNT() ? cur_new(BY_ORDER, s_sorted, s_nx, SHOWN) : NULL;
    bool ok = c != NULL;
    for (uint32_t k = 0; ok && k <= pos; k++) ok = cur_next(c, &id, NULL);
    cur_free(c);
    if (ok) copy_out(id, out);
    UNLOCK();
    if (ok) copy_more(out);
    return ok;
}

bool library_get(uint32_t id, lib_track_t *out)
{
    LOCK();
    bool ok = alive(id);
    if (ok) copy_out(id, out);
    UNLOCK();
    if (ok) copy_more(out);
    return ok;
}

static bool in_lists(uint32_t id)             /* lock held */
{
    if (!alive(id)) return false;
    if (listed(id)) return true;
    const uint32_t p = place(s_sorted, id, cmp_ids);
    return p < s_nx && s_sorted[p] == id;
}

bool library_in(uint32_t id) { LOCK(); const bool in = in_lists(id); UNLOCK(); return in; }

uint32_t library_pos_of(uint32_t id)
{
    LOCK();
    uint32_t r = LIB_NONE, k = 0, x;
    cur_t *c = in_lists(id) ? cur_new(BY_ORDER, s_sorted, s_nx, SHOWN) : NULL;
    for (; c && r == LIB_NONE && cur_next(c, &x, NULL); k++) if (x == id) r = k;
    cur_free(c);
    UNLOCK();
    return r;
}

int library_order(uint32_t a, uint32_t b)
{
    char t[LIB_TITLE_MAX];
    flow_new_t *x = malloc(2 * sizeof *x);
    int c = a < b ? -1 : a > b;
    LOCK();
    if (x && alive(a) && alive(b)) {
        list_row(BY_ORDER, a, title_of(a, t), &x[0]);
        list_row(BY_ORDER, b, title_of(b, t), &x[1]);
        c = flow_order(&x[0].r, &x[1].r);
    }
    UNLOCK();
    free(x);
    return c;
}

uint32_t library_add(const char *path)
{
    uint64_t size;
    int64_t mtime;
    if (!s_dir[0] || strlen(path) >= sizeof ((lib_track_t *)0)->path || !file_info(path, &size, &mtime)) return LIB_NONE;
    settle();                                     /* it may be among those a scan has just read */
    uint32_t id = see_file(path, size, mtime, false, false);
    if (id != LIB_NONE && !s_st.scanning) flush_index();      /* a running scan writes it soon anyway */
    return id;
}

uint32_t library_add_copied(const char *path)
{
    if (s_index[0]) {
        char p[220];
        TAKE(s_file);
        FILE *f = fopen(copied_list(p, sizeof p), "ab");
        if (f) { fprintf(f, "%s\n", path + strlen(s_dir) + 1); fclose(f); }
        GIVE(s_file);
    }
    const uint32_t id = library_add(path);
    LOCK();
    if (alive(id) && E(id)->of->from != FROM_SERVER && !apart(E(id))) now_from(id, FROM_SERVER);
    UNLOCK();
    if (id != LIB_NONE && !s_st.scanning) flush_index();
    return id;
}

uint32_t library_remove_all(char *const *paths, uint32_t n)
{
    uint32_t known = 0;
    settle();
    LOCK();
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t id = find_path(paths[i]);
        if (id != LIB_NONE) { gone(id); known++; }
    }
    if (known) drop_dead();
    bool scanning = s_st.scanning;
    UNLOCK();
    if (known && !scanning) flush_index();
    return known;
}

bool library_remove(const char *path) { char *p = (char *)path; return library_remove_all(&p, 1) != 0; }

bool library_label(const char *path, const char *title, const char *place, bool written)
{
    uint64_t size = 0;
    int64_t mtime = 0;
    if (!title[0] || (written && !file_info(path, &size, &mtime))) return false;
    TAKE(s_file);                                 /* the index is written without s_lock */
    settle();
    LOCK();
    const uint32_t id = find_path(path);
    more_t m;
    const shared_t *now = NULL;
    if (id != LIB_NONE && more_of(id, &m)) {
        shared_t of = *E(id)->of;
        now = (of.place = intern(place)) ? share(&of) : NULL;
        snprintf(m.title, sizeof m.title, "%s", title);
        if (written) { m.size = size; m.mtime = mtime; }
    }
    const bool ok = now && put_more(id, &m);
    if (ok) {
        uint32_t a = 0, b = 0;                    /* out of its place in both orders, and back in by its new name */
        for (uint32_t i = 0; i < s_nx; i++) {
            if (s_sorted[i] != id) s_sorted[a++] = s_sorted[i];
            if (s_titles[i] != id) s_titles[b++] = s_titles[i];
        }
        s_nx = a;
        E(id)->of = now;
        sorted_insert(id);
        changed(id, false);                       /* it is another song to whoever asked what it is */
    }
    const bool scanning = s_st.scanning;
    UNLOCK();
    GIVE(s_file);
    if (ok && !scanning) flush_index();
    return ok;
}

uint32_t library_of_format(uint8_t format, bool lent, uint32_t **ids)
{
    LOCK();
    uint32_t n = 0;
    uint32_t id;
    mend();
    cur_t *c = cur_new(BY_ORDER, s_sorted, s_nx, lent ? SHOWN : MINE);
    *ids = malloc((COUNT() + 1) * sizeof **ids);
    while (*ids && c && cur_next(c, &id, NULL)) if (E(id)->of->format == format && (!(E(id)->flags & F_SERVED) || (lent && library_lent(id)))) (*ids)[n++] = id;
    cur_free(c);
    UNLOCK();
    return n;
}

uint32_t library_served_ids(uint32_t **ids)
{
    LOCK();
    uint32_t n = 0;
    *ids = malloc((s_n_served ? s_n_served : 1) * sizeof **ids);
    for (uint32_t i = 0; *ids && i < s_nx && n < s_n_served; i++) if (s_sorted[i] >= SERVED_ID && !(E(s_sorted[i])->flags & F_DEAD)) (*ids)[n++] = s_sorted[i];
    UNLOCK();
    return n;
}

bool library_has(uint32_t id) { return alive(id); }
uint32_t library_find(const char *path) { LOCK(); uint32_t id = find_path(path); UNLOCK(); return id; }

uint32_t library_find_any(const char *path)
{
    static const char *const ends[] = { "m4a", "opus", "flac", "wav" };
    uint32_t id = library_find(path);
    const char *dot = strrchr(path, '.');
    char p[sizeof ((lib_track_t *)0)->path];
    for (int i = 0; id == LIB_NONE && dot && i < 4; i++)
        if ((size_t)snprintf(p, sizeof p, "%.*s.%s", (int)(dot - path), path, ends[i]) < sizeof p) id = library_find(p);
    return id;
}

typedef struct { const char *artist, *title; uint32_t id; } named_t;
static bool song_named(uint32_t i, void *arg)
{
    named_t *w = arg;
    char t[LIB_TITLE_MAX];
    const entry_t *e = E(i);
    if (!cmp_str(e->of->artist, w->artist) && !strcasecmp(title_of(i, t), w->title) && (w->id == LIB_NONE || !(e->flags & F_SERVED))) w->id = i;
    return !mine(w->id);       /* rather the one on the card */
}
static bool first_named(uint32_t i, void *arg) { *(uint32_t *)arg = i; return false; }

uint32_t library_find_song(const char *artist, const char *title)
{
    named_t w = { artist, title, LIB_NONE };
    LOCK();
    called_so(title, NULL, song_named, &w);
    UNLOCK();
    return w.id;
}

/* ---- the same recording twice ---- */
bool library_named(uint32_t id)
{
    char t[LIB_TITLE_MAX];
    if (!alive(id)) return false;
    title_of(id, t);
    LOCK();
    const bool ok = alive(id) && named(E(id), t);
    UNLOCK();
    return ok;
}
static bool better(const entry_t *a, uint64_t size_a, const entry_t *b, uint64_t size_b)
{
    const bool pa = a->flags & F_PARTIAL, pb = b->flags & F_PARTIAL;
    if (pa != pb) return pb;
    if (a->of->format != b->of->format) return a->of->format == MF_M4A;
    return size_a > size_b;
}
static bool same_sound(const entry_t *best, uint32_t best_ms, const entry_t *e, uint32_t ms)
{
    if (ms > best_ms + 3000) return false;
    /* two that are cut short may be of different ends */
    if (e->flags & F_PARTIAL) return !(best->flags & F_PARTIAL);
    return ms + 3000 >= best_ms;
}

/* s_titles goes by title and artist, so those that may be alike are beside each other. The titles are read once, from first to last */
uint32_t library_doubles(lib_double_t **out)
{
    LOCK();
    uint32_t n = 0, k = 0, cap = 0;
    lib_double_t *d = malloc((COUNT() + 1) * sizeof *d);
    mend();
    cur_t *c = cur_new(BY_TITLE, s_titles, s_nx, SHOWN);
    uint32_t sid = LIB_NONE;
    typedef struct { uint32_t id, ms; uint64_t size; char title[LIB_TITLE_MAX]; } same_t;
    more_t m;
    same_t *g = NULL;                             /* those with one title, but for "The", and by one artist */
    many_reads(true);
    while (d && c) {
        char t[LIB_TITLE_MAX] = "";
        const entry_t *e = NULL;
        if (cur_next(c, &sid, NULL)) {
            e = E(sid);
            if ((e->of->format != MF_M4A && e->of->format != MF_OPUS) || e->flags & F_SERVED || apart(e) || !named(e, title_of(sid, t))) continue;
        }
        if (k && (!e || cmp_str(g[0].title, t) || cmp_str(E(g[0].id)->of->artist, e->of->artist))) {
            for (uint32_t a = 0; a < k && k > 1; a++) { const bool got = more_of(g[a].id, &m); g[a].size = got ? m.size : 0; g[a].ms = got ? m.duration_ms : 0; }
            for (uint32_t a = 0; a < k; a++)
                while (g[a].id != LIB_NONE) {
#define ALIKE(x, y) (g[y].id != LIB_NONE && !strcasecmp(g[y].title, g[x].title))
                    uint32_t best = a;
                    for (uint32_t b = a + 1; b < k; b++) if (ALIKE(a, b) && better(E(g[b].id), g[b].size, E(g[best].id), g[best].size)) best = b;
                    const uint32_t keep = g[best].id, keep_ms = g[best].ms;
                    g[best].id = LIB_NONE;
                    for (uint32_t b = a; b < k; b++) if (ALIKE(a, b) && same_sound(E(keep), keep_ms, E(g[b].id), g[b].ms)) {
                        d[n++] = (lib_double_t){ g[b].id, keep };
                        g[b].id = LIB_NONE;
                    }
#undef ALIKE
                }
            k = 0;
        }
        if (!e) break;
        if (k == cap) {
            same_t *more = realloc(g, (cap = cap ? cap * 2 : 16) * sizeof *g);
            if (!more) break;
            g = more;
        }
        g[k].id = sid;
        memcpy(g[k++].title, t, sizeof t);
    }
    cur_free(c);
    many_reads(false);
    UNLOCK();
    free(g);
    *out = d;
    return n;
}

/* ---- a music server's songs ---- */
static bool same_song(const entry_t *e, const lib_track_t *t)
{
    return !strcmp(e->rest->text, t->path) && !strcmp(e->rest->text + strlen(e->rest->text) + 1, t->title) && !strcmp(e->of->artist, t->artist) && !strcmp(e->of->album, t->album) && !strcmp(e->of->genre, t->genre) &&
           !strcmp(e->of->place, t->place) && e->track_no == t->track_no && e->rest->duration_ms == t->duration_ms && e->rest->size == t->size && e->of->format == t->format &&
           (e->of->year == YEAR_UNREAD ? 0 : e->of->year) == t->year;
}

/* as it was served once, also if it is gone now */
static uint32_t find_served(const lib_track_t *t)
{
    if (!s_paths.cap) return LIB_NONE;
    const pslot_t *h = s_paths.slot;
    const uint32_t tag = (uint32_t)hash_path(t->path);
    for (uint32_t j = tag & (s_paths.cap - 1); h[j].id1; j = (j + 1) & (s_paths.cap - 1))
        if (h[j].tag == tag && h[j].id1 - 1 >= SERVED_ID && same_song(E(h[j].id1 - 1), t)) return h[j].id1 - 1;
    return LIB_NONE;
}

void library_serve_begin(void) { LOCK(); s_serve_pass++; UNLOCK(); }
uint32_t library_decks(void) { LOCK(); find_twins(); const uint32_t has = s_decks_on; UNLOCK(); return has; }
uint32_t library_on(uint32_t id)
{
    TAKE(s_brief);
    const uint32_t is = alive(id) && id < SERVED_ID ? (uint32_t)bits_of(id) << 1 | (!lent(E(id)) || shadow(E(id))) : 0;
    GIVE(s_brief);
    return is;
}
void library_lend_name(uint32_t place, const char *name)
{
    if (place > LIB_DECKS) return;
    LOCK();
    if (strcmp(s_deck[place], name)) { TAKE(s_brief); snprintf(s_deck[place], sizeof s_deck[place], "%s", name); GIVE(s_brief); }
    UNLOCK();
}
bool library_deck(uint32_t place, char name[LIB_DECK_NAME])
{
    *name = 0;
    if (place > LIB_DECKS) return false;
    TAKE(s_brief);
    strcpy(name, s_deck[place]);
    GIVE(s_brief);
    return *name != 0;
}

uint32_t library_serve(const lib_track_t *t, uint32_t n)
{
    uint32_t *in = malloc((n + 1) * sizeof *in), k = 0, took = 0;
    LOCK();
    bool ok = in && sorted_room(n);
    for (uint32_t i = 0; ok && i < n; i++) {
        const uint32_t now = find_path(t[i].path);
        uint32_t id = find_served(&t[i]);
        if (id == LIB_NONE) {
            lib_track_t *s = malloc(sizeof *s);
            if (s) { *s = t[i]; s->served = true; s->ours = s->has_art = s->partial = false; id = take(s, LATER, 0); }
            free(s);
            if (!(ok = id != LIB_NONE)) break;
            in[k++] = id;
        } else if (E(id)->flags & F_DEAD) {
            E(id)->flags &= (uint8_t)~F_DEAD;
            in[k++] = id;
        }
        E(id)->seen = s_serve_pass;
        E(id)->rest->mtime = t[i].mtime;
        if (now != LIB_NONE && now != id && now >= SERVED_ID) E(now)->seen = (uint8_t)(s_serve_pass - 1);      /* it has another title now, or so */
        took++;
    }
    if (k) {                                      /* one by one would move thousands of others each time */
        qsort(in, k, sizeof *in, cmp_sort);
        merge(s_sorted, s_nx, in, k, cmp_ids);
        qsort(in, k, sizeof *in, cmp_sort_titles);
        merge(s_titles, s_nx, in, k, cmp_titles);
        s_nx += k;
        s_n_served += k;
        for (uint32_t i = 0; i < k; i++) give_track(in[i], "");
        s_twins_old = true;
    }
    UNLOCK();
    free(in);
    return took;
}

uint32_t library_serve_has(const char *path)
{
    LOCK();
    uint32_t id = find_path(path);
    if (id != LIB_NONE && (id < SERVED_ID || E(id)->seen != s_serve_pass)) id = LIB_NONE;
    UNLOCK();
    return id;
}

static void serve_end(bool all)
{
    LOCK();
    bool gone = false;
    for (uint32_t i = 0; i < s_served_slots; i++) {
        entry_t *e = E(SERVED_ID + i);
        if (!(e->flags & F_DEAD) && (all || e->seen != s_serve_pass)) { e->flags |= F_DEAD; gone = true; }
    }
    if (gone) drop_dead();
    UNLOCK();
}
void library_serve_end(void) { serve_end(false); }
void library_unserve(void)   { serve_end(true); }

/* ---- the songs of the group's other decks ----
 * They are rows of songs.tbl and of the lists, as the card's own songs are, so there may be as many: in memory there is no more of each than its
 * entry, and who has it. What comes in is only what is new in the others' lists (server/decks.c): a song that somebody else has as well just gets
 * another bit. It stays when this card has the song, too: then it is passed over (shadow), and is there again at once when the card's is deleted.
 *
 * Tables/lent.tbl: at its head how far each list was read; then the bits of 512 songs a row. It is written after the songs, and the sum says of which
 * songs it is. If the power goes between the two, or it is lost, nobody knows whose the songs are, and all lists are read from their beginning:
 * who still has them gets his bit again, and nothing is written for a song that is as it was. */
#define LENT_HEAD  0x3154454Cu                    /* "LET1" */
#define LENT_ROW   512
#ifndef LEND_BATCH
#define LEND_BATCH 1500                           /* new songs that are in memory as a whole before they are written down */
#endif
typedef struct { uint32_t magic, ids; uint64_t sum; lib_lender_t of[LIB_DECKS]; } lent_head_t;
typedef struct { uint64_t song; uint32_t id; } at_t;
static struct { bool on, whole; uint32_t place, n, wait; at_t *at; uint8_t *met; } s_lend;      /* at: those that no table has yet, by song. met: the ones a whole list had */
static uint32_t s_lend_gone;

static uint64_t lent_sum(uint32_t *n)             /* lock held */
{
    uint64_t sum = 0;
    *n = 0;
    for (uint32_t i = 0; i < s_slots; i++) {
        const entry_t *e = E(i);
        if (e->flags & F_DEAD || !lent(e)) continue;
        uint64_t h = (e->song ^ ((uint64_t)i << 8 | e->of->by)) * 0x9E3779B97F4A7C15ull;
        sum += h ^ h >> 29;
        ++*n;
    }
    return sum;
}
static void lent_load(void)
{
    char p[240];
    lent_head_t *h = calloc(1, sizeof *h);
    uint32_t n;
    const uint64_t sum = lent_sum(&n);
    flow_t *f = h && s_index[0] && table_name(p, sizeof p, "lent.tbl") ? flow_table(p, h, sizeof *h) : NULL;
    flow_row_t r;
    bool ok = f && h->magic == LENT_HEAD && h->ids == n && h->sum == sum;
    while (ok && flow_next(f, &r)) {
        uint16_t b[LENT_ROW];
        ok = r.len == sizeof b && r.key * LENT_ROW < s_slots;
        if (ok) memcpy(b, r.text, sizeof b);
        for (uint32_t i = 0; ok && i < LENT_ROW; i++) if (b[i]) { const uint32_t id = (uint32_t)r.key * LENT_ROW + i; ok = alive(id) && lent(E(id)) && bits_set(id, b[i]); }
    }
    ok = ok && flow_ok(f);
    flow_free(f);
    if (ok) {
        memcpy(s_lender, h->of, sizeof s_lender);
        TAKE(s_brief);
        for (int i = 0; i < LIB_DECKS; i++) if (s_lender[i].name[0]) snprintf(s_deck[i + 1], sizeof s_deck[i + 1], "%.*s", LIB_DECK_NAME - 1, s_lender[i].name);
        GIVE(s_brief);
    } else if (s_nbits) { TAKE(s_brief); memset(s_bits, 0, s_nbits * sizeof *s_bits); GIVE(s_brief); }
    s_lent_new = !ok && n;
    free(h);
}
static void lent_save(void)                       /* s_file held */
{
    char p[240];
    uint16_t b[LENT_ROW];
    lent_head_t *h = calloc(1, sizeof *h);
    flow_out_t *o = NULL;
    if (h && s_index[0] && table_name(p, sizeof p, "lent.tbl")) {
        LOCK();
        h->magic = LENT_HEAD;
        h->sum = lent_sum(&h->ids);
        memcpy(h->of, s_lender, sizeof h->of);
        const uint32_t n = s_slots;
        UNLOCK();
        o = flow_out(p, h, sizeof *h);
        bool ok = o != NULL;
        for (uint32_t i = 0; ok && i < n; i += LENT_ROW) {
            bool any = false;
            LOCK();
            for (uint32_t k = 0; k < LENT_ROW; k++) { b[k] = alive(i + k) && lent(E(i + k)) ? bits_of(i + k) : 0; any |= b[k] != 0; }
            UNLOCK();
            const flow_row_t r = { .key = i / LENT_ROW, .n = 1, .len = sizeof b, .text = (const char *)b };
            if (any) ok = flow_put(o, &r);
        }
        if (o) ok = flow_done(o, ok);
        if (ok) s_lent_new = false;
    }
    free(h);
}

void library_lender(uint32_t place, lib_lender_t *out)
{
    memset(out, 0, sizeof *out);
    LOCK();
    if (place && place <= LIB_DECKS) *out = s_lender[place - 1];
    UNLOCK();
}
void library_lender_set(uint32_t place, const lib_lender_t *to)
{
    if (!place || place > LIB_DECKS) return;
    LOCK();
    lib_lender_t *l = &s_lender[place - 1];
    if (strcmp(l->name, to->name) || l->at != to->at || l->mark != to->mark) {
        memset(l, 0, sizeof *l);
        snprintf(l->name, sizeof l->name, "%s", to->name);
        l->at = to->at;
        l->mark = to->mark;
        s_lent_new = true;
    }
    UNLOCK();
}

static int by_song(const void *pa, const void *pb) { const at_t *a = pa, *b = pb; return a->song < b->song ? -1 : a->song > b->song; }
static bool lend_open(void)                       /* lock held. What no table has: few, but for the lists of a first time */
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < s_slots; i++) n += !(E(i)->flags & F_DEAD) && lent(E(i)) && !E(i)->name;
    free(s_lend.at);
    s_lend.n = 0;
    if (!(s_lend.at = BIG((n + 1) * sizeof *s_lend.at))) return false;
    for (uint32_t i = 0; i < s_slots; i++) if (!(E(i)->flags & F_DEAD) && lent(E(i)) && !E(i)->name) s_lend.at[s_lend.n++] = (at_t){ E(i)->song, i };
    if (n > 1) qsort(s_lend.at, n, sizeof *s_lend.at, by_song);
    return true;
}
static uint32_t lent_of(uint64_t song)            /* lock held */
{
    bool bad;
    uint32_t lo = 0, hi = s_lend.n, at = 0, id = LIB_NONE;
    while (lo < hi) { const uint32_t mid = (lo + hi) / 2; if (s_lend.at[mid].song < song) lo = mid + 1; else hi = mid; }
    for (; lo < s_lend.n && s_lend.at[lo].song == song; lo++) { const uint32_t i = s_lend.at[lo].id; if (alive(i) && lent(E(i)) && E(i)->song == song) return i; }
    flow_row_t r;
    TAKE(s_read);
    if (s_lists[BY_TRACK] && flow_list_find(s_lists[BY_TRACK], song, "", 0, &at))
        for (; id == LIB_NONE && flow_list_at(s_lists[BY_TRACK], at, &r) && r.key == song; at++) if (listed(r.n) && lent(E(r.n))) id = r.n;
    bad = s_lists[BY_TRACK] && flow_list_bad(s_lists[BY_TRACK]);
    GIVE(s_read);
    if (id == LIB_NONE && bad) { mend(); return lend_open() ? lent_of(song) : LIB_NONE; }      /* or it would be taken for a new one: now they are all in memory */
    return id;
}
static void now_by(uint32_t id, uint32_t place)
{
    entry_t *e = E(id);
    shared_t s = *e->of;
    s.by = (uint8_t)place;
    const shared_t *n = share(&s);
    if (!n) return;
    e->of = n;
    if (!(e->flags & F_CARD)) e->rest->mtime = place;
    touch(id);
}
static void lend_drop(uint32_t id, uint32_t place)            /* that deck has it no more. Both locks held */
{
    const uint16_t left = bits_of(id) & (uint16_t)~(1u << (place - 1));
    s_lent_new = true;
    bits_set(id, left);
    if (!left) { if (!shadow(E(id))) s_lent_ms -= ms_of(id); gone(id); s_lend_gone++; }
    else if (E(id)->of->by == place) { uint32_t to = 1; while (!(left >> (to - 1) & 1)) to++; now_by(id, to); }
    s_twins_old = true;
}
static bool lent_same(uint32_t id, const lib_track_t *t, uint64_t file)
{
    const entry_t *e = E(id);
    const shared_t *o = e->of;
    more_t m;
    return more_of(id, &m) && m.file == file && m.size == t->size && m.duration_ms == t->duration_ms && e->track_no == t->track_no && o->format == t->format &&
           (o->year == YEAR_UNREAD ? 0 : o->year) == t->year && !strcmp(m.title, t->title) && !strcmp(o->artist, t->artist) && !strcmp(o->album, t->album) && !strcmp(o->genre, t->genre);
}
/* as: its id, if it was here with other names. It is in no list from here on, until library_lend_done */
static bool lend_take(const lib_track_t *t, uint64_t file, const song_id_t *track, uint32_t as)
{
    lib_track_t *s = malloc(sizeof *s);
    if (!s) return false;
    *s = *t;
    s->served = true;
    s->ours = s->has_art = s->partial = false;
    s->mtime = s_lend.place;
    s->place[0] = 0;
    uint8_t shade = 0;
    if (as != LIB_NONE) {
        entry_t *e = E(as);
        shade = e->seen & ALSO_HERE;
        if (!shade) s_lent_ms -= ms_of(as);
        if (e->name) s_listed--;
        else {
            uint32_t a = 0, b = 0;
            for (uint32_t i = 0; i < s_nx; i++) { if (s_sorted[i] != as) s_sorted[a++] = s_sorted[i]; if (s_titles[i] != as) s_titles[b++] = s_titles[i]; }
            s_nx = a;
        }
        e->name = 0;
        s_twins_old = true;
    } else while (s_spare < s_spares && as == LIB_NONE) { if (E(s_spare)->of == &k_nothing) as = s_spare; s_spare++; }
    const uint32_t id = take_as(s, LATER, 0, as);
    free(s);
    if (id == LIB_NONE) {                         /* no room. One that was here waits as it is */
        if (as != LIB_NONE && lent(E(as))) { E(as)->seen |= LIMBO; if (!shade) s_lent_ms += ms_of(as); }
        return false;
    }
    entry_t *e = E(id);
    e->rest->track = *track;
    e->rest->file = file;
    e->song = song_of(track);
    e->seen = LIMBO | shade;
    if (!shade) s_lent_ms += t->duration_ms;
    touch(id);
    if (!bits_set(id, bits_of(id) | (uint16_t)(1u << (s_lend.place - 1)))) { gone(id); return false; }
    if (s_lend.met) s_lend.met[id / 8] |= (uint8_t)(1u << id % 8);
    s_lend.wait++;
    s_lent_new = true;
    return true;
}

bool library_lend_begin(uint32_t place, bool whole)
{
    TAKE(s_file);
    settle();
    LOCK();
    s_lend.place = place;
    s_lend.whole = whole;
    s_lend.met = whole ? calloc(1, SERVED_ID / 8) : NULL;
    s_lend.on = place && place <= LIB_DECKS && lend_open() && (!whole || s_lend.met);
    s_lending = true;
    UNLOCK();
    GIVE(s_file);
    many_reads(true);
    return s_lend.on;
}
bool library_lend(const lib_track_t *t, uint64_t file)
{
    song_id_t track;
    if (!s_lend.on || strncmp(t->path, LIB_LENT, sizeof LIB_LENT - 1) || !song_id_read(&track, t->path + sizeof LIB_LENT - 1)) return s_lend.on;
    TAKE(s_file);
    LOCK();
    const uint16_t bit = (uint16_t)(1u << (s_lend.place - 1));
    const uint32_t id = lent_of(song_of(&track));
    bool ok = true;
    if (id == LIB_NONE) ok = lend_take(t, file, &track, LIB_NONE);
    else {
        const uint16_t was = bits_of(id);
        if (s_lend.met) s_lend.met[id / 8] |= (uint8_t)(1u << id % 8);
        if (!was && E(id)->of->by != s_lend.place) now_by(id, s_lend.place);         /* nobody knew whose it is */
        if (!(was & bit)) { ok = bits_set(id, was | bit); s_lent_new = s_twins_old = true; }
        if (E(id)->of->by == s_lend.place && !lent_same(id, t, file)) ok = lend_take(t, file, &track, id) && ok;
    }
    const bool full = s_lend.wait >= LEND_BATCH;
    UNLOCK();
    if (full) { s_lend.wait = 0; flush_index(); }
    GIVE(s_file);
    return ok;
}
void library_lend_not(const char *name)
{
    song_id_t track;
    if (!s_lend.on || !song_id_read(&track, name)) return;
    TAKE(s_file);
    LOCK();
    const uint32_t id = lent_of(song_of(&track));
    if (id != LIB_NONE && bits_of(id) >> (s_lend.place - 1) & 1) lend_drop(id, s_lend.place);
    UNLOCK();
    GIVE(s_file);
}
void library_lend_end(bool ok)
{
    TAKE(s_file);
    for (uint32_t i = 0, n = s_slots; ok && s_lend.on && s_lend.met && i < n;) {
        LOCK();                                   /* some at a time: the screen may want it */
        for (const uint32_t to = i + 256 < n ? i + 256 : n; i < to; i++)
            if (!(E(i)->flags & F_DEAD) && lent(E(i)) && bits_of(i) >> (s_lend.place - 1) & 1 && !(s_lend.met[i / 8] >> i % 8 & 1)) lend_drop(i, s_lend.place);
        UNLOCK();
    }
    free(s_lend.at);
    free(s_lend.met);
    s_lend.at = NULL;
    s_lend.met = NULL;
    s_lend.on = false;
    s_lend.n = 0;
    GIVE(s_file);
    many_reads(false);
}
void library_lend_done(bool all)
{
    uint32_t n = 0, most;
    TAKE(s_file);
    LOCK();
    s_lending = s_lent_wait = false;
    s_lend.wait = 0;
    uint32_t *ids = NULL;
    for (uint32_t i = 0; i < s_slots; i++) {
        entry_t *e = E(i);
        if (e->flags & F_DEAD || !lent(e)) continue;
        if (all && !bits_of(i)) { if (!shadow(e)) s_lent_ms -= ms_of(i); gone(i); s_lend_gone++; s_lent_new = true; }      /* nobody has said that it has it */
        else n += (e->seen & LIMBO) != 0;
    }
    if (s_lend_gone) drop_dead();
    most = LISTS_MOST(COUNT() + n);
    if (n && (ids = BIG(n * sizeof *ids))) {
        n = 0;
        for (uint32_t i = 0; i < s_slots; i++) if (!(E(i)->flags & F_DEAD) && lent(E(i)) && E(i)->seen & LIMBO) ids[n++] = i;
    }
    UNLOCK();
    if (n || s_lend_gone || s_lent_new) flush_index();
    /* Many go straight into the tables. Few wait in memory as any new song does, and all if there is no card to have tables on */
    if ((ids && n > most) || s_lend_gone > most) relist(ids, ids ? n : 0);
    LOCK();
    if (n || s_lend_gone) s_on_pass++;            /* they are shown from here on, and weren't when they came */
    s_lend_gone = 0;
    uint32_t left = 0;
    for (uint32_t i = 0; ids && i < n; i++) if (E(ids[i])->seen & LIMBO) { E(ids[i])->seen &= (uint8_t)~LIMBO; ids[left++] = ids[i]; }
    if (left > 64) fill_extras_with(ids, left);
    else for (uint32_t i = 0; i < left && sorted_room(1); i++) sorted_insert(ids[i]);
    if (s_twins_old) find_twins();
    UNLOCK();
    if (s_lent_new) lent_save();
    free(ids);
    GIVE(s_file);
}
bool library_lend_waits(void) { return s_lent_wait; }
bool library_lent(uint32_t id) { return known(id) && lent(E(id)); }
uint32_t library_lent_count(void)
{
    uint32_t n = 0;
    LOCK();
    for (uint32_t i = 0; i < s_slots; i++) n += !(E(i)->flags & F_DEAD) && lent(E(i)) && !(E(i)->seen & (ALSO_HERE | LIMBO));
    UNLOCK();
    return n;
}
uint32_t library_lent_after(uint32_t from)
{
    uint32_t id = LIB_NONE;
    LOCK();
    for (uint32_t i = from; i < s_slots && id == LIB_NONE; i++) if (!(E(i)->flags & F_DEAD) && lent(E(i)) && !(E(i)->seen & (ALSO_HERE | LIMBO))) id = i;
    UNLOCK();
    return id;
}
uint32_t library_lent_next(uint32_t from, uint64_t *file, uint32_t *ms)
{
    const uint32_t id = library_lent_after(from);
    *file = 0;
    *ms = 0;
    if (id != LIB_NONE) nums_of(id, file, ms);    /* no lock held: this reads the card */
    return id;
}


static uint32_t card_songs(uint32_t **ids, bool all)
{
    LOCK();
    find_twins();
    uint32_t n = 0;
    uint32_t id;
    mend();
    cur_t *c = cur_new(BY_ORDER, s_sorted, s_nx, MINE);
    *ids = malloc((COUNT() + 1) * sizeof **ids);
    while (*ids && c && cur_next(c, &id, NULL)) if (!(E(id)->flags & F_TWIN) || (all && aside(E(id)))) (*ids)[n++] = id;
    cur_free(c);
    UNLOCK();
    return n;
}
uint32_t library_card_songs(uint32_t **ids) { return card_songs(ids, false); }
uint32_t library_card_files(uint32_t **ids) { return card_songs(ids, true); }

bool library_track(uint32_t id, char *track)
{
    more_t m;
    const bool ok = alive(id) && more_of(id, &m);
    if (ok && library_lent(id)) snprintf(track, SONG_ID_TEXT, "%s", m.path + sizeof LIB_LENT - 1);      /* as its deck calls it */
    else if (ok) song_id_text(&m.track, track);
    return ok;
}

uint32_t   library_served_by(uint32_t id)  { return !known(id) ? 0 : id < SERVED_ID ? E(id)->of->by : (uint32_t)E(id)->rest->mtime; }
bool       library_served(uint32_t id)     { return id != LIB_NONE && (id >= SERVED_ID || (known(id) && E(id)->flags & F_SERVED)); }
uint32_t library_served_count(void)
{
    LOCK();
    uint32_t n = 0;
    for (uint32_t i = 0; s_n_served && i < s_served_slots; i++) n += !(E(SERVED_ID + i)->flags & F_DEAD);
    UNLOCK();
    return n;
}
void       library_show(lib_from_t from)   { s_from = from; }
lib_from_t library_shown(void)             { return s_from; }

uint8_t library_format(uint32_t id) { return known(id) ? E(id)->of->format : 0; }
bool library_scape(uint32_t id) { return known(id) && E(id)->of->format == MF_SCAPE; }
const char *library_text(uint32_t id, lib_text_t what)
{
    if (!known(id)) return "";
    const entry_t *e = E(id);
    switch (what) {
    case LIB_ARTIST: return e->of->shown;
    case LIB_ALBUM:  return e->of->album;
    case LIB_GENRE:  return e->of->genre;
    case LIB_PLACE:  return e->flags & F_SERVED ? "" : e->of->place;
    case LIB_COVER:  return e->flags & F_SERVED ? e->of->place : "";
    default:         return e->of->dir;
    }
}

/* ---- shelves ------------------------------------------------------------------------------ */
static uint8_t from_of(uint32_t id) { const uint8_t f = known(id) ? E(id)->of->from : 0; return f && f < FROM_KINDS ? f : FROM_IMPORTED; }
static const char *label(lib_by_t by, uint32_t id)          /* not of songs */
{
    static const char *const from[FROM_KINDS] = { "", "Radio", "Music server", "Bluetooth", "Imported", "Live", "Soundscapes", "Karaoke" };
    if (by == LIB_BY_ORIGIN) return from[from_of(id)];
    return library_text(id, by == LIB_BY_ARTIST ? LIB_ARTIST : by == LIB_BY_ALBUM ? LIB_ALBUM : LIB_GENRE);
}
const char *library_from_name(uint32_t id) { return label(LIB_BY_ORIGIN, id); }

/* An album's name without which disc it is: "Live (Disc 2)", "Live [CD 1]", "Live - CD2". 0: it has none */
static size_t album_core(const char *a)
{
    if (!strcasecmp(a, "Unknown Album")) return 0;
    const size_t all = media_album_len(a);
    size_t n = all;
    while (n && strchr(" )]", a[n - 1])) n--;
    size_t d = n;
    while (d && a[d - 1] >= '0' && a[d - 1] <= '9') d--;
    if (d == n) return all;
    while (d && a[d - 1] == ' ') d--;
    const size_t w = d >= 4 && (!strncasecmp(a + d - 4, "disc", 4) || !strncasecmp(a + d - 4, "disk", 4)) ? 4 : d >= 2 && !strncasecmp(a + d - 2, "cd", 2) ? 2 : 0;
    if (!w || d == w || !strchr(" ([-,", a[d - w - 1])) return all;
    d -= w;
    while (d && strchr(" ([-,:", a[d - 1])) d--;
    return d ? d : all;
}
static bool same_album(const char *a, const char *b)
{
    if (a == b) return true;
    const size_t n = album_core(a);
    return n == album_core(b) && !strncasecmp(a, b, n);
}

uint32_t library_album_next(uint32_t id, uint32_t from)
{
    uint32_t next = LIB_NONE;
    if (!alive(id)) return next;
    LOCK();
    const entry_t *me = E(id);
    for (uint32_t i = from; i < s_slots && next == LIB_NONE; i++) {
        const entry_t *e = E(i);
        if (!(e->flags & (F_DEAD | F_SERVED)) && e->of->dir == me->of->dir && same_album(e->of->album, me->of->album) && !cmp_str(e->of->artist, me->of->artist)) next = i;
    }
    UNLOCK();
    return next;
}

bool library_own_folder(uint32_t id, bool *artists)
{
    if (artists) *artists = false;
    if (!alive(id) || library_served(id)) return false;
    path_folder_t *f = malloc(sizeof *f);
    if (!f) return false;
    path_folder(f, below(library_text(id, LIB_FOLDER)));          /* a song without an album has its folder's name for one */
    LOCK();
    const entry_t *me = E(id);
#define SAYS(e) (album_core((e)->of->album) && strcmp((e)->of->album, f->album))
    const char *album = SAYS(me) ? me->of->album : NULL;          /* of the first that has one: those without can be of any */
    bool own = true;
    for (uint32_t i = 0; own && i < s_slots; i++) {
        const entry_t *e = E(i);
        if ((e->flags & F_DEAD) || e->of->dir != me->of->dir) continue;
        if (!SAYS(e)) { if (artists) *artists |= cmp_str(e->of->artist, me->of->artist) != 0; continue; }
        if (!album) album = e->of->album;
        own = same_album(e->of->album, album);
        if (artists) *artists |= cmp_str(e->of->artist, me->of->artist) != 0;
    }
#undef SAYS
    UNLOCK();
    free(f);
    return own;
}

static int cmp_item(lib_by_t by, uint32_t a, uint32_t b)
{
    if (by == LIB_BY_ORIGIN) return (int)from_of(a) - (int)from_of(b);
    const char *la = label(by, a), *lb = label(by, b);
    if (!*la != !*lb) return *la ? -1 : 1;                    /* no name: at the end */
    int c = cmp_str(la, lb);
    if (c || by != LIB_BY_ALBUM || !*la) return c;            /* songs of no album: together, whatever folder they are in */
    /* what was recorded from a station is one album, though each song is in its artist's folder */
    const bool ra = from_of(a) == FROM_RADIO, rb = from_of(b) == FROM_RADIO;
    if (ra || rb) return (int)rb - (int)ra;
    return E(a)->of->dir == E(b)->of->dir ? 0 : strcmp(E(a)->of->dir, E(b)->of->dir);
}

static const uint32_t *s_cmp_ids;                 /* for the comparators below; used with the lock held */
static lib_by_t s_cmp_by;
static int cmp_runs(const void *pa, const void *pb)
{
    const lib_group_t *a = pa, *b = pb;
    int c = cmp_item(s_cmp_by, s_cmp_ids[a->first], s_cmp_ids[b->first]);
    return c ? c : a->first < b->first ? -1 : 1;              /* keeps the order they came in */
}
static int cmp_in_album(const void *pa, const void *pb)
{
    const uint32_t ia = *(const uint32_t *)pa, ib = *(const uint32_t *)pb;
    const entry_t *a = E(ia), *b = E(ib);
    if (a->track_no != b->track_no) return a->track_no < b->track_no ? -1 : 1;
    int c = cmp_title(ia, ib);
    return c ? c : ia < ib ? -1 : ia > ib;
}

#define LIB_FILES ((lib_from_t)8)                 /* every file on the card */
/* twin: F_TWIN, each song once; F_HERE, once on each album. Lock held; may be in place */
static uint32_t only(uint32_t *ids, const uint32_t *from, uint32_t n, lib_from_t want, uint8_t twin, bool all)
{
    if (want != LIB_FILES) find_twins();
    uint32_t k = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint8_t f = E(from[i])->flags;
        if (all && aside(E(from[i]))) f &= (uint8_t)~twin;
        if (f & F_SERVED ? want == LIB_SERVER || (want == LIB_BOTH && !(f & twin)) : want == LIB_FILES || (want != LIB_SERVER && !(f & twin))) ids[k++] = from[i];
    }
    return k;
}

typedef struct { uint32_t id, plays, heard; } played_t;
static int cmp_plays(const void *pa, const void *pb)
{
    const played_t *a = pa, *b = pb;
    if (a->plays != b->plays) return a->plays > b->plays ? -1 : 1;
    if (a->heard != b->heard) return a->heard > b->heard ? -1 : 1;      /* the one played last */
    return cmp_titles(a->id, b->id);
}

/* whose an album is: who has more than half of its songs, or "" */
static const char *album_of_whom(const uint32_t *ids, uint32_t n)
{
    const char *who = "";
    uint32_t lead = 0, his = 0;
    for (uint32_t i = 0; i < n; i++) {                        /* if anybody has the half, this one does */
        const char *a = E(ids[i])->of->artist;
        if (!lead) who = a;
        lead += library_same_name(a, who) ? 1u : -1u;
    }
    for (uint32_t i = 0; i < n; i++) his += library_same_name(E(ids[i])->of->artist, who);
    return his * 2 > n ? who : "";
}
/* a track number that both have */
static bool clash(const uint32_t *a, uint32_t na, const uint32_t *b, uint32_t nb)
{
    for (uint32_t i = 0; i < na; i++) for (uint32_t k = 0; E(a[i])->track_no && k < nb; k++) if (E(a[i])->track_no == E(b[k])->track_no) return true;
    return false;
}
/* A library sorted by artist takes a compilation apart: "Ada/The Album/x", "Finch/The Album/y". It is one album again where three folders or more, side by
 * side like that, are called what the album is, and most have no more than three songs; with what else of it lies beside the artists. Not
 * "Greatest Hits": many have such an album each */
enum { FEW = 3 };
static bool every_ones(const char *plain)                    /* a name that many albums have */
{
    static const char *const no[] = { "greatest hits", "the greatest hits", "best of", "the best of", "the very best of", "the best", "the hits", "hits", "live", "single", "singles", "the singles", "remixes", "the remixes", "demo", "demos",
        "promo", "ep", "unreleased", "unreleased tracks", "b sides", "rarities", "collection", "the collection", "anthology", "the anthology", "gold", "essential", "the essential", "unplugged", "mtv unplugged", "self titled", "untitled",
        "unknown album", "unknown", "none", "no album", "title", "album", "music", "misc", "various", "various artists", "other", "soundtrack", "ost", "original soundtrack", "bootleg", "christmas", NULL };
    for (const char *const *n = no; *n; n++) if (!strcmp(plain, *n)) return true;
    size_t w = strcspn(plain, "0123456789");                 /* "CD 2", "Vol 5" */
    if (plain[w + strspn(plain + w, "0123456789 ")]) return false;
    while (w && plain[w - 1] == ' ') w--;
    static const char *const nr[] = { "", "cd", "disc", "disk", "vol", "volume", "part", NULL };
    for (const char *const *n = nr; *n; n++) if (strlen(*n) == w && !strncmp(plain, *n, w)) return true;
    return false;
}
/* how much of the folder's path is before the artist's, if the last one is called what the album is; 0: it isn't */
static size_t beside(const char *dir, const char *album)
{
    char name[LIB_TITLE_MAX];
    const char *last = strrchr(dir, '/');
    if (!last || last == dir) return 0;
    text_plain(name, sizeof name, last + 1);
    const size_t n = strlen(name), a = strlen(album), both = n < a ? n : a;
    if (!both || strncmp(name, album, both) || (n != a && both < 16)) return 0;       /* a long name may have been cut */
    do last--; while (last > dir && *last != '/');
    return last > dir ? (size_t)(last - dir) : 0;
}
static bool move_to(uint32_t *ids, lib_group_t *g, uint32_t a, uint32_t b)            /* the songs of group b to the end of a, which is before it */
{
    uint32_t *hold = malloc((g[b].count + 1) * sizeof *hold);
    if (!hold) return false;
    const uint32_t to = g[a].first + g[a].count, n = g[b].count;
    memcpy(hold, ids + g[b].first, n * sizeof *ids);
    memmove(ids + to + n, ids + to, (g[b].first - to) * sizeof *ids);
    memcpy(ids + to, hold, n * sizeof *ids);
    free(hold);
    for (uint32_t k = a + 1; k < b; k++) g[k].first += n;
    g[a].count += n;
    g[b].count = 0;
    return true;
}
/* g[from] up to g[to] have the same album name. Lock held */
static void join_scattered(uint32_t *ids, lib_group_t *g, uint32_t from, uint32_t to)
{
    #define DIR(i) (E(ids[g[i].first])->of->dir)
    #define THERE(i) (g[i].count && from_of(ids[g[i].first]) != FROM_RADIO)
    char album[LIB_TITLE_MAX];
    text_plain(album, sizeof album, E(ids[g[from].first])->of->album);
    if (every_ones(album)) return;
    for (uint32_t a = from; a < to; a++) {
        const size_t base = THERE(a) ? beside(DIR(a), album) : 0;
        uint32_t all = 0, small = 0, first = LIB_NONE;
        if (!base) continue;
        char at[LIB_PATH_MAX];
        snprintf(at, sizeof at, "%.*s", (int)base, DIR(a));
        #define SAME(i) (THERE(i) && ((!strncmp(DIR(i), at, base) && beside(DIR(i), album) == base) || !strcmp(DIR(i), at)))
        for (uint32_t i = from; i < to; i++) if (SAME(i) && DIR(i)[base]) { all++; small += g[i].count <= FEW; }
        if (small < 3 || small * 4 < all * 3) continue;
        for (uint32_t i = from; i < to; i++) if (SAME(i)) { if (first == LIB_NONE) first = i; else if (!move_to(ids, g, first, i)) return; }
        qsort(ids + g[first].first, g[first].count, sizeof *ids, cmp_in_album);
    }
    #undef SAME
    #undef THERE
    #undef DIR
}
/* An album whose songs lie in several folders is one: when songs are there twice, the better file of one may be here and that of the
 * next there. In the order of the tracks, but one folder after the other if both have a track 1: discs. files: of every file on the
 * card, where such are copies, and stay apart. Lock held */
static uint32_t join_folders(uint32_t *ids, lib_group_t *g, uint32_t ng, bool files)
{
    for (uint32_t a = 0, b; a < ng; a = b) {
        for (b = a + 1; b < ng && !cmp_str(E(ids[g[a].first])->of->album, E(ids[g[b].first])->of->album); b++) { }
        if (b - a >= 3 && *E(ids[g[a].first])->of->album) join_scattered(ids, g, a, b);
    }
    for (uint32_t a = 0; a < ng; a++) {
        const uint32_t rep = ids[g[a].first];
        if (!g[a].count || !*E(rep)->of->album || from_of(rep) == FROM_RADIO) continue;
        const char *whose = NULL;
        bool discs = false;
        for (uint32_t b = a + 1; b < ng && (!g[b].count || !cmp_str(E(rep)->of->album, E(ids[g[b].first])->of->album)); b++) {
            if (!g[b].count || from_of(ids[g[b].first]) == FROM_RADIO) continue;
            if (!whose) whose = album_of_whom(ids + g[a].first, g[a].count);
            if (!library_same_name(whose, album_of_whom(ids + g[b].first, g[b].count))) continue;
            const bool both = clash(ids + g[a].first, g[a].count, ids + g[b].first, g[b].count);
            if (both && files) continue;
            if (!move_to(ids, g, a, b)) break;
            discs |= both;
            if (!discs) qsort(ids + g[a].first, g[a].count, sizeof *ids, cmp_in_album);
        }
    }
    uint32_t n = 0;
    for (uint32_t i = 0; i < ng; i++) if (g[i].count) g[n++] = g[i];
    return n;
}

static bool shelf_of(lib_by_t by, const uint32_t *within, uint32_t n_in, lib_from_t want, lib_shelf_t *out)
{
    memset(out, 0, sizeof *out);
    out->by = by;
    LOCK();
    if (s_twins_old) one_spelling();              /* songs came or went since */
    if (by == LIB_BY_ALBUM || by == LIB_BY_PLAYS) rank_begin();
    uint32_t total = within ? n_in : COUNT(), n = 0, nr = 0, cap = 0;
    uint32_t *in = malloc((total + 1) * sizeof *in), *ids = NULL;
    lib_group_t *run = NULL;
    bool ok = in != NULL;
    for (uint32_t i = 0; ok && within && i < total; i++) if (alive(within[i])) in[n++] = within[i];
    if (ok && !within) n = all_in(by == LIB_BY_SONG || by == LIB_BY_PLAYS ? BY_TITLE : BY_ORDER, in, total);
    if (!ok) goto done;
    if (!within) n = only(in, in, n, want, by == LIB_BY_SONG || by == LIB_BY_PLAYS ? F_TWIN : F_HERE, by == LIB_BY_ORIGIN);
    if (by == LIB_BY_PLAYS) {
        uint32_t k = 0, nt = 0;
        hot_t *all = n > 64 ? heard_table(&nt) : NULL;
        played_t *pl = malloc((n + 1) * sizeof *pl);
        for (uint32_t i = 0; pl && i < n; i++) {
            const hot_t h = heard_in(all, nt, E(in[i])->song);
            if (h.plays) pl[k++] = (played_t){ in[i], h.plays, h.heard };
        }
        if (k > 1) qsort(pl, k, sizeof *pl, cmp_plays);
        for (uint32_t i = 0; i < k; i++) in[i] = pl[i].id;
        n = k;
        free(pl);
        free(all);
    }
    out->n = n;
    if (by == LIB_BY_SONG || by == LIB_BY_PLAYS) { out->ids = in; out->ng = n; in = NULL; goto done; }

    /* Songs come in runs that belong together (one artist's album, ...): sort the runs, not the songs. */
    for (uint32_t i = 0; i < n; i++) {
        if (!i || cmp_item(by, in[i - 1], in[i])) {
            if (nr == cap) {
                cap = cap ? cap * 2 : 256;
                lib_group_t *t = realloc(run, cap * sizeof *run);
                if (!t) { ok = false; goto done; }
                run = t;
            }
            run[nr++] = (lib_group_t){ i, 0 };
        }
        run[nr - 1].count++;
    }
    if (!(ids = malloc((n + 1) * sizeof *ids))) { ok = false; goto done; }
    s_cmp_ids = in;
    s_cmp_by = by;
    if (nr > 1) qsort(run, nr, sizeof *run, cmp_runs);
    uint32_t w = 0, ng = 0;
    for (uint32_t i = 0; i < nr;) {
        uint32_t j = i, first = w, rep = in[run[i].first];
        for (; j < nr && (j == i || !cmp_item(by, rep, in[run[j].first])); j++) {
            memcpy(ids + w, in + run[j].first, run[j].count * sizeof *ids);
            w += run[j].count;
        }
        if (by == LIB_BY_ALBUM && j - i > 1 && *label(by, rep)) qsort(ids + first, w - first, sizeof *ids, cmp_in_album);   /* a compilation */
        run[ng++] = (lib_group_t){ first, w - first };        /* ng <= i: run[] is read before it is reused */
        i = j;
    }
    if (by == LIB_BY_ALBUM) ng = join_folders(ids, run, ng, want == LIB_FILES);
    out->ids = ids;
    out->g = run;
    out->ng = ng;
    ids = NULL;
    run = NULL;
done:
    rank_end();
    UNLOCK();
    free(in);
    free(ids);
    free(run);
    if (!ok) memset(out, 0, sizeof *out);
    return ok;
}

bool library_shelf(lib_by_t by, const uint32_t *within, uint32_t n, lib_shelf_t *out) { return shelf_of(by, within, n, LIB_FILES, out); }
bool library_shelf_shown(lib_by_t by, lib_shelf_t *out) { return shelf_of(by, NULL, 0, s_from, out); }
static uint64_t mix(uint64_t h, uint64_t v) { h = (h ^ v) * 0x9e3779b97f4a7c15ull; return h ^ h >> 32; }
void library_news(uint32_t of[2]) { LOCK(); of[0] = s_nchg; of[1] = s_on_pass; UNLOCK(); }
uint64_t library_mark(void)
{
    uint64_t h = mix(1, s_from);
    LOCK();
    find_twins();
    h = mix(h, s_on_pass);
    h = mix(h, s_nchg);                                      /* also if only a title is another one: that is on the card */
    UNLOCK();
    for (int served = 0; served < 2; served++) for (uint32_t i = 0;; ) {
        LOCK();                                              /* a block at a time: the screen may want it */
        const uint32_t all = served ? s_served_slots : s_slots, to = i + BLOCK < all ? i + BLOCK : all;
        for (; i < to; i++) {
            const entry_t *e = E(served ? SERVED_ID + i : i);
            if (e->flags & F_DEAD) continue;
            const shared_t *o = e->of;
            h = mix(h, (uint64_t)i << 32 | (uint32_t)e->track_no << 8 | (uint8_t)(e->flags & ~F_CARD));
            h = mix(h, e->song);
            h = mix(h, (uintptr_t)o->artist); h = mix(h, (uintptr_t)o->shown); h = mix(h, (uintptr_t)o->album);      /* interned */
            h = mix(h, (uintptr_t)o->genre); h = mix(h, (uintptr_t)o->place); h = mix(h, (uintptr_t)o->dir);
            h = mix(h, (uint64_t)o->year << 8 | o->format);
            if (served) for (const char *t = e->rest->text + strlen(e->rest->text) + 1; *t; t++) h = (h ^ (uint8_t)*t) * 1099511628211ull;
        }
        UNLOCK();
        if (i >= all) break;
    }
    return h;
}

void library_shelf_free(lib_shelf_t *s)
{
    free(s->ids);
    free(s->g);
    memset(s, 0, sizeof *s);
}

const uint32_t *library_shelf_songs(const lib_shelf_t *s, uint32_t i, uint32_t *n)
{
    *n = 0;
    if (i >= s->ng) return NULL;
    *n = s->g ? s->g[i].count : 1;
    return s->ids + (s->g ? s->g[i].first : i);
}

const char *library_shelf_name(const lib_shelf_t *s, uint32_t i, char *out)
{
    uint32_t n;
    const uint32_t *ids = library_shelf_songs(s, i, &n);
    if (ids && (s->by == LIB_BY_SONG || s->by == LIB_BY_PLAYS)) return title_of(ids[0], out);
    snprintf(out, LIB_TITLE_MAX, "%s", ids ? label(s->by, ids[0]) : "");
    return out;
}

uint32_t library_shelf_letter(const lib_shelf_t *s, char letter)
{
    if (letter < 'A' || letter > 'Z' || !s->ng) return 0;
    const char key[2] = { letter, 0 };
    char l[LIB_TITLE_MAX];
    uint32_t lo = 0, hi = s->ng;
    many_reads(true);
    while (lo < hi) {
        uint32_t mid = (lo + hi) / 2;
        library_shelf_name(s, mid, l);
        if (*l && strcasecmp(file_under(l), key) < 0) lo = mid + 1; else hi = mid;
    }
    many_reads(false);
    return lo < s->ng ? lo : s->ng - 1;
}

/* ---- queues ------------------------------------------------------------------------------------ */
/* xorshift32: deterministic for a seed, so a shuffle can be reproduced */
static uint32_t rnd(uint32_t *s) { *s ^= *s << 13; *s ^= *s >> 17; *s ^= *s << 5; return *s; }


/* by its names, when that is all that is known; any case. lock held */
static uint32_t find_names(const char *artist, const char *title)
{
    uint32_t id = LIB_NONE;
    called_so(title, artist, first_named, &id);
    return id;
}

/* lock held. Nothing is written as long as there is room in memory */
static void heard_add(uint64_t song, uint32_t n, uint32_t at)
{
    if (!s_heard_in && s_nheard < HEARD_ROOM) { s_heard_rows[s_nheard++] = (hot_t){ song, n, at }; return; }
    bool ok = true;
    if (!s_heard_in) {
        char p[240];
        const uint32_t head = HEARD_HEAD;
        s_heard_in = table_name(p, sizeof p, "heard.in") ? flow_out(p, &head, sizeof head) : NULL;
        ok = s_heard_in != NULL;
        for (uint32_t i = 0; ok && i < s_nheard; i++) ok = flow_put(s_heard_in, &(flow_row_t){ .key = s_heard_rows[i].song, .n = s_heard_rows[i].plays, .at = s_heard_rows[i].heard });
        free(s_heard_rows);
        s_heard_rows = NULL;
        s_nheard = 0;
    }
    if (!ok || !flow_put(s_heard_in, &(flow_row_t){ .key = song, .n = n, .at = at })) hearing_ends();
}

void library_played(const char *path, const char *track, const char *artist, const char *title, uint32_t order, uint32_t times)
{
    if (!*path || !times) return;                           /* the radio: no song of the library's */
    LOCK();
    if (!order) order = s_heard_last + 1;
    if (order > s_heard_last) s_heard_last = order;
    song_id_t t;
    uint64_t song = 0;
    uint32_t id = find_path(path);
    if (id != LIB_NONE) song = E(id)->song;
    else if (song_id_read(&t, track)) { now_is(&t, NULL); song = song_of(&t); }
    else if (*title && (id = find_names(artist, title)) != LIB_NONE && named(E(id), title)) song = E(id)->song;
    if (song) {
        if (s_heard_in || s_heard_rows) heard_add(song, times, order);      /* all of the history comes by: summed up when that is over */
        else {
            const hot_t h = heard_of(song);
            heard_put(song, h.plays + times - (order > 1 && order == h.heard), order > h.heard ? order : h.heard);     /* 1: without a date. A song that ends while the history is read comes twice */
        }
    }
    UNLOCK();
}

void library_heard(const char *path, const char *track, const char *artist, const char *title, uint32_t order) { library_played(path, track, artist, title, order, 1); }

void library_unheard(void)
{
    LOCK();
    hearing_ends();
    s_heard_rows = s_index[0] ? BIG(HEARD_ROOM * sizeof *s_heard_rows) : NULL;
    if (!s_heard_rows) {                          /* no card to put it on: all of it is kept in memory */
        TAKE(s_read);
        flow_list_free(s_heard_tbl);
        s_heard_tbl = NULL;
        GIVE(s_read);
        s_nhot = 0;
    }
    s_heard_last = 0;
    UNLOCK();
}

typedef struct { hot_t *a; uint32_t n, i; } heard_rows_t;
static bool heard_row(void *arg, flow_row_t *r)
{
    heard_rows_t *w = arg;
    if (w->i == w->n) return false;
    const hot_t *h = &w->a[w->i++];
    *r = (flow_row_t){ .key = h->song, .n = h->plays, .at = h->heard, .text = "" };
    return true;
}
static int by_song_heard(const void *x, const void *y)
{
    const hot_t *a = x, *b = y;
    return a->song != b->song ? (a->song > b->song) - (a->song < b->song) : (a->heard > b->heard) - (a->heard < b->heard);
}
/* Rows by song: one for each. The same moment twice counts once */
typedef struct { flow_t *f; flow_row_t next; bool begun, has; } heard_sum_t;
static bool heard_sum(heard_sum_t *s, flow_row_t *sum)
{
    if (!s->begun) { s->begun = true; s->has = flow_next(s->f, &s->next); }
    if (!s->has) return false;
    *sum = (flow_row_t){ .key = s->next.key, .text = "" };
    do {
        sum->n += s->next.n - (s->next.at > 1 && s->next.at == sum->at && sum->n);
        if (s->next.at > sum->at) sum->at = s->next.at;
    } while ((s->has = flow_next(s->f, &s->next)) && s->next.key == sum->key);
    return true;
}
static bool heard_same(heard_rows_t *w, const char *tbl)      /* the table says just that */
{
    uint32_t head = 0;
    flow_t *t = flow_table(tbl, &head, sizeof head), *f = t ? flow_calls(heard_row, w) : NULL;
    heard_sum_t s = { .f = f };
    flow_row_t is, was;
    bool same = f && head == HEARD_HEAD;
    w->i = 0;
    while (same && heard_sum(&s, &is)) same = flow_next(t, &was) && was.key == is.key && was.n == is.n && was.at == is.at;
    same = same && !flow_next(t, &was) && flow_ok(t);
    flow_free(f);
    flow_free(t);
    w->i = 0;
    return same;
}

void library_heard_done(void)
{
    char in[240], tbl[240], tmp[240], made[240];
    uint32_t head = HEARD_HEAD;
    LOCK();
    flow_out_t *was = s_heard_in;
    heard_rows_t w = { s_heard_rows, s_nheard, 0 };
    s_heard_in = NULL;
    s_heard_rows = NULL;
    s_nheard = 0;
    UNLOCK();
    if (!was && !w.a) return;
    if (!table_name(in, sizeof in, "heard.in") || !table_name(tbl, sizeof tbl, "heard.tbl") || !table_name(tmp, sizeof tmp, "heard.sort") || !table_name(made, sizeof made, "heard.new")) {
        if (was) flow_done(was, false);
        free(w.a);
        return;
    }
    if (w.a) qsort(w.a, w.n, sizeof *w.a, by_song_heard);
    const bool same = w.a && heard_same(&w, tbl);
    bool ok = same;
    if (!same) {                                  /* written and closed before anybody is waited for */
        flow_t *f = w.a ? flow_calls(heard_row, &w) : flow_done(was, true) ? flow_sort(flow_table(in, &head, sizeof head), SORT_ROOM, tmp) : NULL;
        head = HEARD_HEAD;
        flow_out_t *o = f ? flow_out_list(made, &head, sizeof head) : NULL;
        heard_sum_t s = { .f = f };
        flow_row_t sum;
        ok = o != NULL;
        while (ok && heard_sum(&s, &sum)) ok = flow_put(o, &sum);
        ok = ok && flow_ok(f);
        flow_free(f);
        if (o) ok = flow_done(o, ok) && ok;
        if (!w.a) remove(in);
    }
    free(w.a);
    LOCK();
    TAKE(s_read);
    if (!same || !s_heard_tbl) {
        flow_list_free(s_heard_tbl);
        s_heard_tbl = NULL;
        if (!same) { remove(tbl); ok = ok && rename(made, tbl) == 0; }        /* if not: nobody knows, better than what was */
        if (ok) s_heard_tbl = flow_list(tbl);
    }
    GIVE(s_read);
    s_nhot = 0;
    UNLOCK();
}

/* Already mixed: puts the never heard first and then the longest ago, and loosens that up again.
 * Linear: the player does this between two packets. */
static void by_heard(uint32_t *ids, uint32_t n, uint32_t *seed)
{
    typedef struct { uint32_t id, heard; } it_t;
    it_t *a = malloc(n * sizeof *a), *b = malloc(n * sizeof *b);
    uint32_t m = 0, k = 0, nt = 0;
    hot_t *all = n > 64 ? heard_table(&nt) : NULL;
    if (a && b) {
        for (uint32_t i = 0; i < n; i++) {
            uint32_t h = heard_in(all, nt, E(ids[i])->song).heard;
            if (h) a[m++] = (it_t){ ids[i], h };
            else ids[k++] = ids[i];
        }
        for (int s = 0; m > 1 && s < 32; s += 8) {             /* radix sort */
            uint32_t at[257] = { 0 };
            for (uint32_t i = 0; i < m; i++) at[(a[i].heard >> s & 255) + 1]++;
            for (int i = 0; i < 256; i++) at[i + 1] += at[i];
            for (uint32_t i = 0; i < m; i++) b[at[a[i].heard >> s & 255]++] = a[i];
            it_t *t = a; a = b; b = t;
        }
        for (uint32_t i = 0; i < m; i++) ids[k + i] = a[i].id;
        for (uint32_t i = 0; m && i + 1 < n; i++) {
            uint32_t w = n / 4 + 1, j = i + rnd(seed) % (w < n - i ? w : n - i), t = ids[i];
            ids[i] = ids[j];
            ids[j] = t;
        }
    }
    free(a);
    free(b);
    free(all);
}

/* ---- for the tape that plays (play/play_queue.h): the songs one after another, and a place for each when they are shuffled ---- */
struct lib_all { cur_t *c; uint32_t *x, first; lib_from_t from; uint8_t twin; bool swap, shuffle, aside; };

lib_all_t *library_all(bool shuffle, uint32_t first)
{
    lib_all_t *a = calloc(1, sizeof *a);
    if (!a) return NULL;
    LOCK();
    mend();
    find_twins();
    const uint32_t n = s_nx;
    a->twin = shuffle ? F_TWIN : F_HERE;          /* in order: one album after another, and all of each */
    a->shuffle = shuffle;
    a->from = s_from;
    a->first = first;
    a->swap = first != LIB_NONE && alive(first) && E(first)->flags & a->twin;      /* this very file was asked for: it plays instead of the best */
    if ((a->x = malloc((n + 1) * sizeof *a->x))) { memcpy(a->x, s_sorted, n * sizeof *a->x); a->c = cur_new(BY_ORDER, a->x, n, SHOWN); }
    UNLOCK();
    if (!a->c) { free(a->x); free(a); return NULL; }
    return a;
}

/* The songs that are shown, in the order of a shelf: for a list that is gone through, forwards and backwards (lib/pick.h) */
lib_all_t *library_by(lib_by_t by)
{
    static const int kinds[] = { [LIB_BY_ARTIST] = BY_ORDER, [LIB_BY_ALBUM] = BY_ALBUM, [LIB_BY_GENRE] = BY_GENRE, [LIB_BY_SONG] = BY_TITLE, [LIB_BY_PLAYS] = BY_TITLE, [LIB_BY_ORIGIN] = BY_FROM };
    lib_all_t *a = calloc(1, sizeof *a);
    if (!a) return NULL;
    const int kind = kinds[by <= LIB_BY_ORIGIN ? by : LIB_BY_ARTIST];
    LOCK();
    mend();
    find_twins();
    uint32_t n = 0;
    a->twin = kind == BY_TITLE ? F_TWIN : F_HERE;      /* songs: each once. Else each once on every album */
    a->from = s_from;
    a->first = LIB_NONE;
    a->aside = by == LIB_BY_ORIGIN;
    if ((a->x = malloc((s_nx + 1) * sizeof *a->x))) {
        const uint32_t *src = kind == BY_TITLE ? s_titles : s_sorted;
        for (uint32_t i = 0; i < s_nx; i++) if (!(E(src[i])->flags & F_DEAD)) a->x[n++] = src[i];
        sort_kind(kind, a->x, n);
        a->c = cur_new(kind, a->x, n, SHOWN);
    }
    UNLOCK();
    if (!a->c) { free(a->x); free(a); return NULL; }
    return a;
}
void library_all_aside(lib_all_t *a) { if (a) a->aside = true; }
/* Where it stands, to come back to: good as long as the list is open */
lib_at_t library_all_tell(const lib_all_t *a) { return (lib_at_t){ a->c->ei, a->c->ej }; }
void library_all_seek(lib_all_t *a, lib_at_t at)
{
    cur_t *c = a->c;
    c->i = c->ei = at.i < c->rows ? at.i : c->rows;
    c->j = c->ej = at.j < c->nx ? at.j : c->nx;
    c->hr = c->hx = false;
}

/* before the first row that doesn't come before this one: the table is searched, not read through */
static void cur_seek(cur_t *c, const flow_new_t *want)
{
    uint32_t at = c->rows, lo = 0, hi = c->nx;
    TAKE(s_read);
    if (s_lists[c->kind] && c->rows && !flow_list_find(s_lists[c->kind], want->r.key, want->text, want->r.len, &at)) at = c->rows;
    GIVE(s_read);
    while (lo < hi) {
        char t[LIB_TITLE_MAX];
        uint32_t m = lo + (hi - lo) / 2, k = m;
        while (k < hi && (E(c->x[k])->flags & F_DEAD)) k++;       /* the dead say nothing */
        if (k == hi) { hi = m; continue; }
        list_row(c->kind, c->x[k], c->kind > BY_TITLE ? "" : title_of(c->x[k], t), &c->e);
        if (flow_order(&c->e.r, &want->r) < 0) lo = k + 1; else hi = m;
    }
    library_all_seek(&(lib_all_t){ .c = c }, (lib_at_t){ at, lo });
}

/* before the first item filed under this letter or a later one; 0: before the first of all */
void library_all_letter(lib_all_t *a, char letter)
{
    if (letter < 'A' || a->c->kind == BY_FROM) { library_all_seek(a, (lib_at_t){ 0, 0 }); return; }
    const char name[2] = { letter, 0 };
    flow_new_t *x = malloc(sizeof *x);
    if (!x) return;
    flow_new(x, 0, 0, 0);
    if (a->c->kind == BY_ALBUM || a->c->kind == BY_GENRE) flow_add_num(x, 0);
    add_name(x, name);
    flow_by_text(x);
    cur_seek(a->c, x);
    free(x);
}

/* before this song. false: it isn't among them */
bool library_all_song(lib_all_t *a, uint32_t id)
{
    char t[LIB_TITLE_MAX];
    flow_new_t *x = malloc(sizeof *x);
    LOCK();
    const bool ok = x && in_lists(id);
    if (ok) list_row(a->c->kind, id, a->c->kind > BY_TITLE ? "" : title_of(id, t), x);
    UNLOCK();
    if (ok) {
        uint32_t next;
        cur_seek(a->c, x);
        const lib_at_t at = library_all_tell(a);
        const bool there = library_all_next(a, &next) && next == id;
        library_all_seek(a, at);
        free(x);
        return there;
    }
    free(x);
    return false;
}

/* on that shelf the two are on one item: the same artist, the same album, … */
bool library_together(lib_by_t by, uint32_t a, uint32_t b)
{
    if (by == LIB_BY_SONG || by == LIB_BY_PLAYS) return a == b;
    LOCK();
    const bool same = alive(a) && alive(b) && !cmp_item(by, a, b);
    UNLOCK();
    return same;
}
/* what the item with this song is filed under: library_shelf_name of a shelf that has it. out: LIB_TITLE_MAX */
const char *library_item_name(lib_by_t by, uint32_t id, char *out)
{
    if (by == LIB_BY_SONG || by == LIB_BY_PLAYS) return library_title(id, out);
    LOCK();
    snprintf(out, LIB_TITLE_MAX, "%s", alive(id) ? label(by, id) : "");
    UNLOCK();
    return out;
}

static bool all_step(lib_all_t *a, uint32_t *id, bool back)
{
    uint32_t x;
    while (back ? cur_prev(a->c, &x) : cur_next(a->c, &x, NULL)) {
        const entry_t *e = E(x);
        const uint8_t f = a->aside && aside(e) ? (uint8_t)(e->flags & ~a->twin) : e->flags;
        if (!(f & F_SERVED ? a->from == LIB_SERVER || (a->from == LIB_BOTH && !(f & a->twin)) : a->from != LIB_SERVER && !(f & a->twin))) continue;
        if (a->swap && e->song == E(a->first)->song && (a->shuffle || !cmp_str(e->of->album, E(a->first)->of->album))) { x = a->first; a->swap = false; }
        *id = x;
        return true;
    }
    return false;
}

bool library_all_next(void *all, uint32_t *id) { return all_step(all, id, false); }
bool library_all_prev(void *all, uint32_t *id) { return all_step(all, id, true); }

uint32_t library_changes(uint32_t *since, lib_change_t *out, uint32_t cap)
{
    LOCK();
    const uint32_t now = s_nchg, n = now - *since;
    const bool all = n <= 64 && n <= cap;
    for (uint32_t i = 0; all && i < n; i++) out[i] = s_chg[(*since + i) % 64];
    *since = now;
    UNLOCK();
    return all ? n : LIB_NONE;
}

void library_all_end(lib_all_t *a)                 /* behind the last one: library_all_prev gives that */
{
    cur_t *c = a->c;
    c->i = c->ei = c->rows;
    c->j = c->ej = c->nx;
    c->hr = c->hx = false;
}

void library_all_free(lib_all_t *a) { if (a) { cur_free(a->c); free(a->x); } free(a); }

struct lib_shuffle { uint32_t seed, last, nt; bool often; hot_t *all; };

lib_shuffle_t *library_shuffle(uint32_t seed, bool often)
{
    lib_shuffle_t *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->seed = seed ? seed : 0x9E3779B9u;
    s->often = often;
    LOCK();
    s->last = s_heard_last;
    UNLOCK();
    s->all = heard_table(&s->nt);
    /* by what the table has, which stays as it is until the next start: so a song's place is the same each time it is asked for */
    s->last = 0;
    for (uint32_t i = 0; i < s->nt; i++) if (s->all[i].heard > s->last) s->last = s->all[i].heard;
    return s;
}

/* Never heard: somewhere in the first three eighths. Heard: later the more lately it was, and up to three eighths of the tape before that */
uint32_t library_shuffle_pos(void *shuffle, uint32_t id)
{
    const lib_shuffle_t *s = shuffle;
    if (!known(id)) return UINT32_MAX;
    const uint64_t song = E(id)->song ? E(id)->song : id;
    uint64_t h = (song ^ s->seed) * 0x9E3779B97F4A7C15ull;
    h ^= h >> 29; h *= 0xBF58476D1CE4E5B9ull; h ^= h >> 32;
    uint32_t lo = 0, hi = s->nt;
    while (lo < hi) { const uint32_t mid = (lo + hi) / 2; if (s->all[mid].song < E(id)->song) lo = mid + 1; else hi = mid; }
    const bool was = lo < s->nt && s->all[lo].song == E(id)->song;
    if (s->often) {                         /* the smallest of as many throws as it has plays: 1 - (1 - h)^(1 / plays) */
        const double one = ((double)(uint32_t)h + 0.5) / 4294967296.0;
        return (uint32_t)(-expm1(log1p(-one) / (was && s->all[lo].plays ? s->all[lo].plays : 1)) * 4294967295.0);
    }
    const uint32_t heard = was ? s->all[lo].heard : 0, last = s->last ? s->last : 1;
    const uint64_t when = heard ? (uint64_t)heard * 0xA0000000ull / last : 0;
    return (uint32_t)(when + (((h & UINT32_MAX) * 0x60000000ull) >> 32));
}

void library_shuffle_free(lib_shuffle_t *s) { if (s) free(s->all); free(s); }

uint32_t library_queue(uint32_t *ids, uint32_t cap, bool shuffle, uint32_t seed, uint32_t first)
{
    LOCK();
    uint32_t n = all_in(BY_ORDER, ids, cap);
    const uint8_t twin = shuffle ? F_TWIN : F_HERE;                                  /* in order: one album after another, and all of each */
    n = only(ids, ids, n, s_from, twin, false);
    if (first != LIB_NONE && alive(first) && E(first)->flags & twin)                /* this very file was asked for: it plays instead of the best */
        for (uint32_t i = 0; i < n; i++)
            if (E(ids[i])->song == E(first)->song && (shuffle || !cmp_str(E(ids[i])->of->album, E(first)->of->album))) { ids[i] = first; break; }
    n = library_arrange(ids, n, shuffle, seed, first);
    UNLOCK();
    return n;
}

uint32_t library_arrange(uint32_t *ids, uint32_t total, bool shuffle, uint32_t seed, uint32_t first)
{
    LOCK();
    uint32_t n = 0;
    for (uint32_t i = 0; i < total; i++) if (alive(ids[i])) ids[n++] = ids[i];
    if (shuffle && n > 1) {
        uint32_t s = seed ? seed : 0x9E3779B9u;
        for (uint32_t i = n - 1; i > 0; i--) {
            uint32_t j = rnd(&s) % (i + 1), t = ids[i];
            ids[i] = ids[j];
            ids[j] = t;
        }
        by_heard(ids, n, &s);
        /* Avoid the same artist twice in a row where a later swap can fix it. */
        for (uint32_t i = 1; i + 1 < n; i++) {
            if (E(ids[i])->of->shown != E(ids[i - 1])->of->shown) continue;
            /* not far: it would bring back what was just heard, and a huge one-artist tail takes long */
            const uint32_t far = n / 8 < 500 ? n / 8 + 2 : 500;
            for (uint32_t k = i + 1; k < n && k < i + far; k++) {
                if (E(ids[k])->of->shown != E(ids[i - 1])->of->shown) {
                    uint32_t t = ids[i]; ids[i] = ids[k]; ids[k] = t;
                    break;
                }
            }
        }
    }
    if (shuffle && first != LIB_NONE) {
        uint32_t i = 0;
        while (i < n && ids[i] != first) i++;
        if (i < n) { memmove(ids + 1, ids, i * sizeof *ids); ids[0] = first; }
    }
    UNLOCK();
    return n;
}
