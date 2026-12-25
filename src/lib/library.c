#include "library.h"
#include "lib/device.h"
#include "audiofiles/bigfile.h"
#include "streamdb/flow.h"
#include "lib/song_id.h"
#include "audiofiles/media_read.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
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
/* s_lock: the tables; held only briefly, so the UI never waits. s_file: writing index.bin and titles.tbl. s_read: reading from them.
 * Taken in this order: s_file, s_lock, s_read. */
static SemaphoreHandle_t s_lock, s_file, s_read;
#define BIG(n)   heap_caps_malloc(n, MALLOC_CAP_SPIRAM)
#define TAKE(m)  do { if (m) xSemaphoreTakeRecursive(m, portMAX_DELAY); } while (0)
#define GIVE(m)  do { if (m) xSemaphoreGiveRecursive(m); } while (0)
#define LOGI(...) ESP_LOGI(TAG, __VA_ARGS__)
#define MEM_RESERVE (3u * 1024 * 1024)       /* PSRAM left for covers, audio buffers and the screen */
#else
#include <dirent.h>
#include <pthread.h>
#define BIG(n)   malloc(n)
static pthread_mutex_t s_lock, s_file, s_read;       /* real ones here too: the tests look for races */
#define TAKE(m)  pthread_mutex_lock(&(m))
#define GIVE(m)  pthread_mutex_unlock(&(m))
#define LOGI(...) do { printf(__VA_ARGS__); putchar('\n'); } while (0)
#endif
#include <time.h>
#include <unistd.h>
#define LOCK()   TAKE(s_lock)
#define UNLOCK() GIVE(s_lock)

#define INDEX_MAGIC   0x584C4454u   /* "TDLX" */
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

#define SERVED_ID     (BLOCK * MAX_BLOCKS)      /* a server's songs have ids from here: the index is numbered without them */

enum { F_ART = 1, F_PARTIAL = 2, F_DEAD = 4, F_OURS = 8, F_SERVED = 16, F_TWIN = 32, F_HERE = 64, F_CARD = 128 };      /* TWIN: there is a better file of the same song; HERE: and on the same album. CARD: its path is in index.bin */

/* What the songs of an album have in common, once for all of them. Never changed: a song that differs gets another one */
typedef struct {
    const char *artist, *album, *genre, *place, *dir;        /* dir: the folder. All interned: equal text is the same pointer */
    uint32_t sample_rate;
    uint16_t track_total;
    uint8_t  channels, format, from;
} shared_t;

/* What is rarely asked for. It is in index.bin, with the path and the title; in memory only until it is there. Served: always in memory */
typedef struct {
    song_id_t track;               /* the song: the same for all its files */
    uint64_t  size;
    int64_t   mtime;
    uint32_t  origin;              /* where in songs.tsv the song's first line is; 0: not written yet */
    char      text[];              /* the path, and behind its 0 the title */
} rest_t;
typedef struct { song_id_t track; uint64_t size; int64_t mtime; uint32_t origin; char path[LIB_PATH_MAX], title[LIB_TITLE_MAX]; } more_t;      /* the same, brought here */

/* A song. Changed only with s_lock, and what index.bin has of it with s_file, too. With 50,000 of them each byte in here is 50 KB */
typedef struct {
    uint64_t hash;                 /* of the path: it stands for it wherever two are compared. Among 50,000 the chance that two are the same is one in 10^10 */
    uint64_t file;                 /* this file, by chance; served: 0 */
    uint64_t song;                 /* made of all of the track ID: by this songs are compared. Two that are the same by chance are as rare as with hash */
    union { rest_t *rest; uint32_t at; };      /* F_CARD: where its path is in index.bin, 0: nowhere */
    const shared_t *of;
    uint32_t name;                 /* its row in titles.tbl, from 1; 0: it has none yet */
    uint32_t mark;                 /* of size and mtime: has the file changed? Served: its mtime, whose it is */
    uint32_t heard;                /* see library_heard; 0 = never */
    uint32_t duration_ms;
    uint16_t plays;                /* of the song. Like heard, the same in all its files */
    uint16_t kbps, track_no;
    uint8_t  flags, seen;
} entry_t;
#ifdef ESP_PLATFORM
#if UINTPTR_MAX == UINT32_MAX
_Static_assert(sizeof(entry_t) == 56, "docs/SYNC.md counts on it");
#endif
#endif

static entry_t  *s_blk[2 * MAX_BLOCKS];
static _Atomic uint32_t s_slots, s_served_slots;   /* ids given out */
static uint32_t *s_sorted, *s_titles, s_sorted_cap;   /* living songs in browse order; by title */
static uint32_t *s_tracks, s_ntracks;          /* by track ID, the best file first: as of the last find_twins */
static _Atomic uint32_t s_count, s_n_served;   /* of s_sorted; and how many of them are served */
static _Atomic lib_from_t s_from = LIB_BOTH;
static bool      s_twins_old;                  /* F_TWIN and s_tracks have to be looked at again */
typedef struct chunk { struct chunk *next; size_t used; _Alignas(8) char mem[]; } chunk_t;
static chunk_t  *s_chunk;
typedef struct { void *slot; uint32_t cap, n; } hash_t;
static hash_t    s_paths;                      /* uint32_t id + 1 */
static hash_t    s_names;                      /* const char * */
static hash_t    s_shared;                     /* const shared_t * */
static char      s_dir[200], s_index[200];
static uint32_t  s_probes;
static uint32_t  s_saved;                      /* slots already in index.bin */
static bool      s_rewrite;                    /* index.bin is missing, damaged or has removed songs */
static uint8_t   s_pass, s_serve_pass, s_lend_pass;         /* scan number, for entry_t.seen; and of the server's catalogue */
static lib_status_t s_st;
static uint32_t  s_unlisted;                   /* so many songs on the card aren't in titles.tbl, at most */

static entry_t *E(uint32_t id) { return &s_blk[id / BLOCK][id % BLOCK]; }
static uint32_t mark_of(uint64_t size, int64_t mtime) { const uint64_t h = (size ^ (uint64_t)mtime * 0x9E3779B97F4A7C15ull) * 0xD6E8FEB86659FD93ull; return (uint32_t)(h >> 32); }
static uint16_t kbps_of(uint64_t size, uint32_t ms) { const uint64_t k = ms ? size * 8 / ms : 0; return k < UINT16_MAX ? (uint16_t)k : UINT16_MAX; }
static uint64_t song_of(const song_id_t *t) { uint64_t h[2]; memcpy(h, t->b, sizeof h); return h[0] ^ h[1]; }
static bool lent(const entry_t *e) { return e->flags & F_SERVED && e->mark <= LIB_DECKS; }
static bool known(uint32_t id) { return id < SERVED_ID ? id < s_slots : id - SERVED_ID < s_served_slots; }
static bool alive(uint32_t id) { return known(id) && !(E(id)->flags & F_DEAD); }

/* ---- memory ---------------------------------------------------------------------- */
static bool room(uint32_t slots)
{
#ifdef ESP_PLATFORM
    if (heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < MEM_RESERVE) return false;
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
static uint32_t path_hash(const void *p) { return (uint32_t)E(*(const uint32_t *)p - 1)->hash; }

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
                           a->sample_rate, (uint32_t)a->track_total << 16 | a->channels, (uint32_t)a->format << 8 | a->from };
    uint32_t h = 2166136261u;
    for (int i = 0; i < 8; i++) h = (h ^ v[i]) * 16777619u, h ^= h >> 15;
    return h;
}
static bool same_shared(const shared_t *a, const shared_t *b)
{
    return a->artist == b->artist && a->album == b->album && a->genre == b->genre && a->place == b->place && a->dir == b->dir && a->sample_rate == b->sample_rate &&
           a->track_total == b->track_total && a->channels == b->channels && a->format == b->format && a->from == b->from;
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
    s_shared.n++;
    return t[j] = n;
}
/* it came here another way. Lock held */
static void now_from(entry_t *e, uint8_t from)
{
    shared_t s = *e->of;
    s.from = from;
    const shared_t *n = share(&s);
    if (n) e->of = n;
}

static uint32_t find_path(const char *path)
{
    if (!s_paths.cap) return LIB_NONE;
    const uint32_t *t = s_paths.slot;
    const uint64_t h = hash_path(path);
    for (uint32_t j = (uint32_t)h & (s_paths.cap - 1); t[j]; j = (j + 1) & (s_paths.cap - 1))
        if (!(E(t[j] - 1)->flags & F_DEAD) && E(t[j] - 1)->hash == h) return t[j] - 1;
    return LIB_NONE;
}

/* ---- the paths: in index.bin ------------------------------------------------------- */
#define PATH_ROOM sizeof ((lib_track_t *)0)->path
_Static_assert(PATH_ROOM == LIB_PATH_MAX, "library.h");
#define WINDOW 4096                               /* read at once: the songs of an album are beside each other */
static struct { uint8_t *b; uint32_t at, n; bf_t *f; int stay; } s_win;      /* s_read held for this. stay: many will be asked for */

static void win_close(void) { if (s_win.f) bf_close(s_win.f); s_win.f = NULL; s_win.n = 0; }
static bool win_read(uint32_t at, void *out, size_t n)
{
    for (uint8_t *o = out; n;) {
        if (at - s_win.at >= s_win.n) {           /* also when it is before it */
            if (!s_win.b && !(s_win.b = malloc(WINDOW))) return false;
            if (!s_win.f && !(s_win.f = bf_open(s_index, BF_READ))) return false;
            s_win.at = at & ~511u;
            s_win.n = bf_seek(s_win.f, s_win.at) == 0 ? (uint32_t)bf_read(s_win.f, s_win.b, WINDOW) : 0;
            if (at - s_win.at >= s_win.n) { win_close(); return false; }
        }
        const uint32_t from = at - s_win.at;
        const size_t k = n < s_win.n - from ? n : s_win.n - from;
        memcpy(o, s_win.b + from, k);
        o += k;
        at += (uint32_t)k;
        n -= k;
    }
    return true;
}

#define BEFORE 60                                 /* what a record has from its size to its path */
/* What the record has whose path is there. s_read held */
static bool read_more(uint32_t at, uint64_t hash, more_t *m)
{
    uint8_t b[BEFORE], n = 0, k = 0;
    if (!win_read(at - BEFORE, b, BEFORE) || !win_read(at, &n, 1) || !win_read(at + 1, m->path, n) || !win_read(at + 1 + n, &k, 1) || k >= LIB_TITLE_MAX || !win_read(at + 2 + n, m->title, k)) return false;
    m->path[n] = m->title[k] = 0;
    if (hash_path(m->path) != hash) return false;
    memcpy(&m->size, b, 8);
    memcpy(&m->mtime, b + 8, 8);
    memcpy(&m->track, b + 32, sizeof m->track);
    memcpy(&m->origin, b + 56, 4);
    return true;
}

static flow_list_t *s_list;                      /* titles.tbl: the titles in their order, n: whose. s_read held for this */
static void names_close(void) { flow_list_free(s_list); s_list = NULL; }
static void rest_files(void)                      /* no file stays open between two looks, unless there will be many */
{
    if (s_win.stay) return;
    if (s_win.f) { bf_close(s_win.f); s_win.f = NULL; }
    flow_list_rest(s_list);
}
static void many_reads(bool on) { TAKE(s_read); s_win.stay += on ? 1 : -1; rest_files(); GIVE(s_read); }

/* All of a song that isn't in its entry. Any of the locks may be held, but it is better if none is: this waits for the card.
 * False: nobody knows, and there are no names in it */
static bool more_of(uint32_t id, more_t *m)
{
    for (int again = 0; again < 3; again++) {     /* the index may be replaced by a new one meanwhile */
        m->path[0] = m->title[0] = 0;
        LOCK();
        const bool ok = known(id), card = ok && E(id)->flags & F_CARD;
        const uint32_t at = card ? E(id)->at : 0;
        const uint64_t hash = ok ? E(id)->hash : 0;
        if (ok && !card) {
            const rest_t *r = E(id)->rest;
            m->track = r->track;
            m->size = r->size;
            m->mtime = r->mtime;
            m->origin = r->origin;
            snprintf(m->path, sizeof m->path, "%s", r->text);
            snprintf(m->title, sizeof m->title, "%s", r->text + strlen(r->text) + 1);
        }
        UNLOCK();
        if (!card) { if (!ok) memset(m, 0, sizeof *m); return ok; }
        if (!at) break;
        TAKE(s_read);
        if (again) s_win.n = 0;
        const bool got = read_more(at, hash, m);
        rest_files();
        GIVE(s_read);
        if (got) return true;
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

/* The title, from the list of titles if it is in there: songs that follow each other in it are read together. out: LIB_TITLE_MAX */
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
        const bool got = s_list && flow_list_at(s_list, row - 1, &r) && r.n == id && r.len < LIB_TITLE_MAX;
        if (got) { memcpy(out, r.text, r.len); out[r.len] = 0; }
        rest_files();
        GIVE(s_read);
        if (got) return out;
    }
    more_t m;
    more_of(id, &m);
    memcpy(out, m.title, sizeof m.title);
    return out;
}

/* Brings back into memory what index.bin has of a song, changed: until it is written anew. Both locks held; served: s_lock */
static bool put_more(uint32_t id, const more_t *m)
{
    entry_t *e = E(id);
    if (!(e->flags & F_CARD) && !strcmp(e->rest->text + strlen(e->rest->text) + 1, m->title)) {
        e->rest->track = m->track;
        e->rest->size = m->size;
        e->rest->mtime = m->mtime;
        e->rest->origin = m->origin;
    } else {
        const size_t p = strlen(m->path) + 1, t = strlen(m->title) + 1;
        rest_t *r = e->flags & F_SERVED ? NULL : BIG(sizeof *r + p + t);
        if (!r) return false;
        *r = (rest_t){ .track = m->track, .size = m->size, .mtime = m->mtime, .origin = m->origin };
        memcpy(r->text, m->path, p);
        memcpy(r->text + p, m->title, t);
        if (!(e->flags & F_CARD)) free(e->rest);
        e->rest = r;
        e->flags &= (uint8_t)~F_CARD;
        e->name = 0;
        s_rewrite = true;
    }
    e->song = song_of(&m->track);
    return true;
}

const char *library_title(uint32_t id, char *out) { return title_of(id, out); }
void library_reading(bool on) { many_reads(on); }
const char *library_path(uint32_t id, char *out) { path_of(id, out); return out; }
bool     library_is_at(uint32_t id, const char *path) { return known(id) && E(id)->hash == hash_path(path); }
uint64_t library_path_hash(uint32_t id) { return known(id) ? E(id)->hash : 0; }

static void free_all(void)
{
    for (uint32_t i = 0; i < s_slots; i++) if (!(E(i)->flags & F_CARD)) free(E(i)->rest);
    TAKE(s_read);
    win_close();
    names_close();
    free(s_win.b);
    s_win.b = NULL;
    GIVE(s_read);
    for (uint32_t i = 0; i < 2 * MAX_BLOCKS; i++) { free(s_blk[i]); s_blk[i] = NULL; }
    while (s_chunk) { chunk_t *n = s_chunk->next; free(s_chunk); s_chunk = n; }
    free(s_paths.slot);
    free(s_names.slot);
    free(s_shared.slot);
    free(s_sorted);
    free(s_titles);
    memset(&s_paths, 0, sizeof s_paths);
    memset(&s_names, 0, sizeof s_names);
    memset(&s_shared, 0, sizeof s_shared);
    free(s_tracks);
    s_sorted = NULL;
    s_titles = NULL;
    s_tracks = NULL;
    s_ntracks = 0;
    s_twins_old = true;
    s_slots = s_served_slots = s_count = s_n_served = s_sorted_cap = 0;
}

/* ---- browse order ------------------------------------------------------------------ */
static const char *file_under(const char *s) { return strncasecmp(s, "the ", 4) ? s : s + 4; }   /* like record shops */

static int cmp_str(const char *a, const char *b) { return a == b ? 0 : strcasecmp(file_under(a), file_under(b)); }

/* Where each song is in s_titles, by slot, while something is sorted: so that needs no titles from the card. s_lock held for it */
static uint32_t *s_rank;
static uint32_t slot_of(uint32_t id) { return id < SERVED_ID ? id : s_slots + (id - SERVED_ID); }
static void rank_begin(void)
{
    if (s_rank || !(s_rank = BIG((s_slots + s_served_slots + 1) * sizeof *s_rank))) return;
    memset(s_rank, 0, (s_slots + s_served_slots + 1) * sizeof *s_rank);
    for (uint32_t i = 0; i < s_count; i++) s_rank[slot_of(s_titles[i])] = i + 1;
}
static void rank_end(void) { free(s_rank); s_rank = NULL; }

static int cmp_title(uint32_t a, uint32_t b)
{
    if (a == b) return 0;
    if (s_rank && s_rank[slot_of(a)] && s_rank[slot_of(b)]) return s_rank[slot_of(a)] < s_rank[slot_of(b)] ? -1 : 1;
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
    if (s_count + more <= s_sorted_cap) return true;
    uint32_t cap = s_sorted_cap ? s_sorted_cap : 512;
    do cap += cap / 4; while (cap < s_count + more);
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
static uint32_t place(const uint32_t *list, uint32_t id, int (*cmp)(uint32_t, uint32_t)) { return place_in(list, s_count, id, cmp); }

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
    memmove(s_sorted + p + 1, s_sorted + p, (s_count - p) * sizeof *s_sorted);
    memmove(s_titles + t + 1, s_titles + t, (s_count - t) * sizeof *s_titles);
    s_sorted[p] = s_titles[t] = id;
    s_count++;
    s_unlisted += id < SERVED_ID;
    s_twins_old = true;
}

/* Takes a new song into the tables and returns its id. Call with the lock held.
 * LATER: it is in neither order yet, and there is room for it. at: where index.bin has its path, or 0. */
typedef enum { AT_END, IN_ORDER, LATER } take_how_t;
static uint32_t take(const lib_track_t *t, take_how_t how, uint32_t at)
{
    char dir[LIB_PATH_MAX];
    const size_t p = strlen(t->path) + 1, n = strlen(t->title) + 1;
    const char *slash = strrchr(t->path, '/');
    snprintf(dir, sizeof dir, "%.*s", slash ? (int)(slash - t->path) : 0, t->path);
    entry_t e = { .hash = hash_path(t->path), .mark = t->served ? (uint32_t)t->mtime : mark_of(t->size, t->mtime), .kbps = kbps_of(t->size, t->duration_ms), .duration_ms = t->duration_ms, .track_no = t->track_no,
                  .flags = (uint8_t)((t->has_art ? F_ART : 0) | (t->partial ? F_PARTIAL : 0) | (t->ours ? F_OURS : 0) | (t->served ? F_SERVED : 0) | (at ? F_CARD : 0)), .seen = t->served ? s_serve_pass : s_pass };
    shared_t of = { .sample_rate = t->sample_rate, .track_total = t->track_total, .channels = t->channels, .format = t->format,
                    .from = t->served ? FROM_SERVER : t->format == MF_SCAPE ? FROM_SCAPE : t->from };      /* older indexes have them as imported */
    _Atomic uint32_t *slots = t->served ? &s_served_slots : &s_slots;
    const uint32_t id = *slots + (t->served ? SERVED_ID : 0);
    entry_t **b = &s_blk[id / BLOCK % (2 * MAX_BLOCKS)];
    if (!room(*slots) || !sorted_room(1) || !hash_grow(&s_paths, sizeof(uint32_t), path_hash) ||
        (!*b && !(*b = malloc(BLOCK * sizeof **b))) || !(of.dir = intern(dir)) ||
        !(of.artist = intern(t->artist)) || !(of.album = intern(t->album)) || !(of.genre = intern(t->genre)) || !(of.place = intern(t->place)) || !(e.of = share(&of)) ||
        !(at || (e.rest = t->served ? piece(sizeof(rest_t) + p + n, _Alignof(rest_t)) : BIG(sizeof(rest_t) + p + n)))) {
        if (!t->served) s_st.full = true;
        return LIB_NONE;
    }
    if (at) e.at = at;
    else {
        *e.rest = (rest_t){ .size = t->size, .mtime = t->mtime };
        memcpy(e.rest->text, t->path, p);
        memcpy(e.rest->text + p, t->title, n);
    }
    uint32_t *h = s_paths.slot, j = (uint32_t)e.hash & (s_paths.cap - 1);
    *E(id) = e;
    ++*slots;
    while (h[j]) j = (j + 1) & (s_paths.cap - 1);
    h[j] = id + 1;
    s_paths.n++;
    if (how == IN_ORDER) sorted_insert(id);
    else if (how == AT_END) s_sorted[s_count++] = id;
    return id;
}

static void drop_dead(void)                      /* lock held */
{
    uint32_t n = 0, m = 0, served = 0;
    for (uint32_t i = 0; i < s_count; i++) {
        const uint8_t f = E(s_sorted[i])->flags;
        if (!(f & F_DEAD)) { s_sorted[n++] = s_sorted[i]; served += (f & F_SERVED) != 0; }
        if (!(E(s_titles[i])->flags & F_DEAD)) s_titles[m++] = s_titles[i];
    }
    s_count = n;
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
static bool as_long(const entry_t *a, const entry_t *b) { return a->duration_ms <= b->duration_ms + 3000 && b->duration_ms <= a->duration_ms + 3000; }
static bool no_track(const entry_t *e) { return !e->song; }

/* Its song is that of another file */
static bool join_song(uint32_t id, const more_t *with, uint32_t heard, uint16_t plays)
{
    more_t m;
    if (!more_of(id, &m)) return false;
    m.track = with->track;
    m.origin = with->origin;
    if (!put_more(id, &m)) return false;
    E(id)->heard = heard;
    E(id)->plays = plays;
    return true;
}
static void set_track(uint32_t id, const song_id_t *track, uint32_t origin)
{
    more_t m;
    if (!more_of(id, &m)) return;
    m.track = *track;
    m.origin = origin;
    put_more(id, &m);
}

/* Which song it is. It has to be in s_titles, where those of the same names stand beside it: at that place, or LIB_NONE. when: as in its tags */
static void give_track(uint32_t id, const char *when, uint32_t at)
{
    const entry_t *e = E(id);
    more_t m;
    if (!more_of(id, &m)) return;
    const bool ours = e->flags & F_OURS, name = named(e, m.title);
    if (!ours || (name && e->of->from != FROM_LIVE)) when = "";                    /* two takes of one song by its name are two recordings */
    const bool chance = e->of->format == MF_SCAPE || !(name || when[0] || (ours && m.title[0] == '2' && m.title[4] == '-') || e->flags & F_SERVED);
    if (chance) song_id_random(&m.track);
    else song_id_of(&m.track, m.title, name || !(e->flags & F_SERVED) ? e->of->artist : m.path, e->of->album, when, e->duration_ms);
    if (!put_more(id, &m) || chance || !name || when[0]) return;
    /* the length may just have been rounded the other way */
    many_reads(true);
    if (at == LIB_NONE) at = place(s_titles, id, cmp_titles);
    bool done = false;
    for (int step = -1; step <= 1 && !done; step += 2)
        for (uint32_t i = at + (uint32_t)step; i < s_count && !done && same_names(s_titles[i], id); i += (uint32_t)step) {
            const entry_t *b = E(s_titles[i]);
            if (no_track(b) || b->of->format == MF_SCAPE || (b->flags & F_OURS && b->of->from == FROM_LIVE)) continue;
            if (b->song == e->song || (as_long(b, e) && !((b->flags | e->flags) & F_PARTIAL))) { done = true; if (more_of(s_titles[i], &m)) join_song(id, &m, b->heard, b->plays); }
        }
    many_reads(false);
}

static int cmp_tracks(const void *pa, const void *pb)
{
    const uint32_t ia = *(const uint32_t *)pa, ib = *(const uint32_t *)pb;
    const entry_t *a = E(ia), *b = E(ib);
    if (a->song != b->song) return a->song < b->song ? -1 : 1;
    if ((a->flags ^ b->flags) & F_SERVED) return a->flags & F_SERVED ? 1 : -1;
    if ((a->flags ^ b->flags) & F_PARTIAL) return a->flags & F_PARTIAL ? 1 : -1;
    const bool la = a->of->format == MF_FLAC || a->of->format == MF_WAV || a->of->format == MF_ALAC, lb = b->of->format == MF_FLAC || b->of->format == MF_WAV || b->of->format == MF_ALAC;
    if (la != lb) return la ? -1 : 1;
    if (a->kbps != b->kbps) return a->kbps > b->kbps ? -1 : 1;
    return ia < ib ? -1 : 1;
}

static void find_twins(void)                      /* lock held */
{
    if (!s_twins_old) return;
    uint32_t *t = realloc(s_tracks, (s_count + 1) * sizeof *t);
    if (!t) return;
    s_tracks = t;
    s_ntracks = s_count;
    memcpy(t, s_sorted, s_count * sizeof *t);
    qsort(t, s_count, sizeof *t, cmp_tracks);
    for (uint32_t i = 0; i < s_ntracks; i++) {
        entry_t *e = E(t[i]);
        const bool twin = i && e->song == E(t[i - 1])->song;
        e->flags = (uint8_t)((e->flags & (uint8_t)~(F_TWIN | F_HERE)) | (twin ? F_TWIN : 0));
        for (uint32_t k = i; k-- && e->song == E(t[k])->song; )
            if (!cmp_str(e->of->album, E(t[k])->of->album)) { e->flags |= F_HERE; break; }
    }
    s_twins_old = false;
}

/* The files of a song: where they begin in s_tracks. Returns how many; lock held */
static uint32_t run_of(uint64_t song, uint32_t *first)
{
    find_twins();
    uint32_t lo = 0, hi = s_ntracks, n = 0;
    while (lo < hi) { const uint32_t mid = (lo + hi) / 2; if (E(s_tracks[mid])->song < song) lo = mid + 1; else hi = mid; }
    while (lo + n < s_ntracks && E(s_tracks[lo + n])->song == song) n++;
    *first = lo;
    return n;
}

/* ---- index.bin: a header, then one record per id, in order. New songs are appended. ---- */
#define REC_MAX (1 + 6 * 256 + 72)

static size_t put_str(uint8_t *p, const char *s)
{
    size_t n = strlen(s);
    if (n > 255) n = 255;
    p[0] = (uint8_t)n;
    memcpy(p + 1, s, n);
    return n + 1;
}

/* path_at: where in there its path is; 0: it has none, the song is gone */
static size_t put_rec(uint8_t *p, const entry_t *e, const more_t *m, uint32_t *path_at)
{
    const uint8_t flags = e->flags & (uint8_t)~F_CARD;
    *path_at = 0;
    if (flags & F_DEAD) { p[0] = 0; return 1; }
    size_t n = 0;
#define PUT(v) do { memcpy(p + n, &(v), sizeof(v)); n += sizeof(v); } while (0)
    p[n++] = 1;
    PUT(m->size); PUT(m->mtime); PUT(e->duration_ms); PUT(e->of->sample_rate); PUT(e->track_no); PUT(e->of->track_total);
    PUT(e->of->channels); PUT(e->of->format); PUT(flags); PUT(e->of->from);
    PUT(m->track); PUT(e->file); PUT(m->origin);
#undef PUT
    *path_at = (uint32_t)n;
    n += put_str(p + n, m->path);
    n += put_str(p + n, m->title);
    n += put_str(p + n, e->of->artist);
    n += put_str(p + n, e->of->album);
    n += put_str(p + n, e->of->genre);
    n += put_str(p + n, e->of->place);
    return n;
}

static void songs_flush(void);
static void write_names(void);
static void settle(void);
/* Brings index.bin up to date: usually by appending, by a new file when it must be rewritten.
 * Entries don't change once made, so the tables needn't be locked for the slow part. */
static void flush_index(void)
{
    if (!s_index[0]) return;
    TAKE(s_file);
    settle();
    songs_flush();
    LOCK();
    uint32_t n = s_slots;
    bool all = s_rewrite;
    s_rewrite = false;
    UNLOCK();
    const uint32_t first = all ? 0 : s_saved;
    uint8_t *buf = first < n || all ? malloc(16384) : NULL;
    uint32_t *at = buf ? BIG((n - first + 1) * sizeof *at) : NULL;      /* where their paths are */
    if (at) {
        char tmp[210];
        more_t *m = calloc(1, sizeof *m);
        snprintf(tmp, sizeof tmp, "%s.tmp", s_index);
        FILE *f = fopen(all ? tmp : s_index, all ? "wb" : "ab");
        bool ok = f && m;
        size_t used = 0;
        uint32_t pos = 0;                         /* what is in the file already */
        if (ok && all) {
            uint32_t hdr[2] = { INDEX_MAGIC, INDEX_VERSION };
            memcpy(buf, hdr, used = sizeof hdr);
        } else if (ok) {
            const long end = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
            ok = end >= (long)(2 * sizeof(uint32_t));
            pos = (uint32_t)end;
        }
        if (all) many_reads(true);
        for (uint32_t i = first; ok && i < n; i++) {
            if (used + REC_MAX > 16384) { ok = fwrite(buf, 1, used, f) == used; pos += (uint32_t)used; used = 0; }
            if (!(E(i)->flags & F_DEAD) && !more_of(i, m) && !(E(i)->flags & F_DEAD)) ok = false;      /* the old index can't be read: it stays */
            const size_t len = put_rec(buf + used, E(i), m, &at[i - first]);
            if (at[i - first]) at[i - first] += pos + (uint32_t)used;
            used += len;
        }
        if (ok && used) ok = fwrite(buf, 1, used, f) == used;
        if (f) {
            if (fflush(f) != 0 || fsync(fileno(f)) != 0) ok = false;
            if (fclose(f) != 0) ok = false;
        }
        free(m);
        LOCK();
        TAKE(s_read);
        if (all) { s_win.stay--; rest_files(); }
        win_close();
        if (ok && all) { remove(s_index); ok = rename(tmp, s_index) == 0; }
        else if (all) remove(tmp);
        s_win.n = 0;                              /* it has grown, or is another one */
        for (uint32_t i = first; ok && i < n; i++) {
            entry_t *e = E(i);
            if (!at[i - first]) { if (all && e->flags & F_CARD) e->at = 0; continue; }
            if (!(e->flags & F_CARD)) free(e->rest);
            e->at = at[i - first];
            e->flags |= F_CARD;
        }
        GIVE(s_read);
        UNLOCK();
        if (ok) s_saved = n;
        if (!ok) s_rewrite = true;                /* a failed append may have left half a record */
    } else if (all) {
        s_rewrite = true;
    }
    free(at);
    free(buf);
    write_names();
    GIVE(s_file);
}

/* ---- titles.tbl: the titles in their order, with the song's id. Made of index.bin, and again whenever it is missing or doesn't fit ---- */
#define NAMES_HEAD 0x314E4454u                    /* "TDN1" */
static bool names_name(char *p, size_t cap)
{
    const char *slash = strrchr(s_index, '/');
    return slash && snprintf(p, cap, "%.*s/Tables/titles.tbl", (int)(slash - s_index), s_index) < (int)cap;
}

/* The order by title of all songs on the card, with n more that are in none yet: those in their order, their titles in memory. The others
 * stand in the table already in the order they are wanted in, so it is read once from first to last, and written anew on the way.
 * s_file held. Returns the ids, *k of them; NULL: it can't be done */
static uint32_t *order_names(const uint32_t *in, uint32_t n, uint32_t *k)
{
    typedef struct { char p[240], a[LIB_TITLE_MAX], b[LIB_TITLE_MAX], gone[LIB_PATH_MAX]; } text_t;
    text_t *t = malloc(sizeof *t);
    LOCK();
    const uint32_t most = s_count;
    uint32_t *old = BIG((most + 1) * sizeof *old), *to = BIG((most + n + 1) * sizeof *to), olds = 0, row = 0, left = 0;
    for (uint32_t i = 0; old && i < most; i++) if (s_titles[i] < SERVED_ID) old[olds++] = s_titles[i];
    UNLOCK();
    bool ok = t && old && to, put = ok && s_index[0] && names_name(t->p, sizeof t->p);
    flow_out_t *o = NULL;
    if (put) {
        const uint32_t head = NAMES_HEAD;
        *strrchr(t->p, '/') = 0;
        mkdir(t->p, 0777);
        names_name(t->p, sizeof t->p);
        o = flow_out_list(t->p, &head, sizeof head);
        put = o != NULL;
    }
    many_reads(true);
    bool ha = false, hb = false;
    *k = 0;
    for (uint32_t i = 0, j = 0; ok && (i < olds || j < n); ) {
        if (i < olds && !ha) { title_of(old[i], t->a); ha = true; ok = *t->a || E(old[i])->flags & F_DEAD || path_of(old[i], t->gone); }     /* no title because the card can't be read: no table */
        if (j < n && !hb) { title_of(in[j], t->b); hb = true; }
        bool first = j == n;
        if (i < olds && j < n) {
            const titled_t x = { old[i], t->a }, y = { in[j], t->b };
            first = cmp_titled(&x, &y) < 0;
        }
        const uint32_t id = first ? old[i++] : in[j++];
        const char *title = first ? t->a : t->b;
        if (first) ha = false; else hb = false;
        to[(*k)++] = id;
        if (first && !(E(id)->flags & F_CARD)) { left++; continue; }        /* renamed: the index doesn't have that yet */
        const flow_row_t r = { .key = row++, .n = id, .len = (uint16_t)strlen(title), .text = title };
        if (put && !flow_put(o, &r)) put = false;
    }
    LOCK();
    TAKE(s_read);
    s_win.stay--;
    rest_files();
    if (o && ok && put) {                         /* it takes the place of the one that is open */
        names_close();
        for (uint32_t i = 0; i < s_slots; i++) E(i)->name = 0;
        put = flow_done(o, true) && (s_list = flow_list(t->p)) != NULL;
        row = 0;
        for (uint32_t i = 0, j = 0; put && i < *k; i++) {
            const bool new = j < n && to[i] == in[j];
            if (new) j++; else if (!(E(to[i])->flags & F_CARD)) continue;
            E(to[i])->name = ++row;
        }
    } else {
        if (o) flow_done(o, false);
        put = false;
    }
    s_unlisted = put ? left : s_unlisted + n;
    GIVE(s_read);
    UNLOCK();
    free(t);
    free(old);
    if (!ok) { free(to); return NULL; }
    return to;
}

static void write_names(void)                     /* s_file held */
{
    LOCK();
    const bool now = s_index[0] && !s_st.scanning && !s_rewrite && s_unlisted > (s_list ? s_count / 16 + 20 : 0);      /* a few are read from the index: that is no more work than this */
    UNLOCK();
    uint32_t k;
    if (now) free(order_names(NULL, 0, &k));
}

/* After index.bin: puts s_titles in order, from the table if it has them. sums: hash_str of each title, by id; NULL: no memory */
static void read_names(const uint32_t *sums)
{
    char p[240];
    uint32_t head = 0, n = 0, row = 0, more = 0;
    flow_row_t r;
    uint32_t *late = BIG((s_count + 1) * sizeof *late);
    flow_t *f = sums && late && names_name(p, sizeof p) ? flow_table(p, &head, sizeof head) : NULL;
    if (f && head == NAMES_HEAD)
        while (flow_next(f, &r)) {
            row++;
            if (r.n >= s_slots || r.len >= LIB_TITLE_MAX || E(r.n)->flags & F_DEAD || E(r.n)->name) continue;
            uint32_t h = 2166136261u;
            for (uint16_t i = 0; i < r.len; i++) h = (h ^ (uint8_t)r.text[i]) * 16777619u;
            if (h != sums[r.n]) continue;         /* it has another title now */
            s_titles[n++] = r.n;
            E(r.n)->name = row;
        }
    TAKE(s_read);
    if (f && (!flow_ok(f) || !(s_list = flow_list(p)))) {      /* damaged: as if there were none */
        for (uint32_t i = 0; i < s_slots; i++) E(i)->name = 0;
        n = 0;
    }
    GIVE(s_read);
    flow_free(f);
    if (late) {
        for (uint32_t i = 0; i < s_count; i++) if (!E(s_sorted[i])->name) late[more++] = s_sorted[i];
        sort_titles(late, more);
        if (n) merge(s_titles, n, late, more, cmp_titles); else memcpy(s_titles, late, more * sizeof *late);
    } else {
        memcpy(s_titles, s_sorted, s_count * sizeof *s_titles);
        sort_titles(s_titles, s_count);
        more = s_count;
    }
    s_unlisted = more;
    free(late);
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

static void load_index(void)
{
    static const shared_t nothing = { .artist = "", .album = "", .genre = "", .place = "", .dir = "" };
    bool no_ids = false;
    s_saved = 0;
    s_rewrite = true;                             /* until the whole file has proved good */
    if (!s_index[0]) return;
    rd_t r = { .f = fopen(s_index, "rb"), .b = malloc(32768) };
    if (!r.f) {                                   /* the power went between remove and rename: the new one is complete */
        char tmp[210];
        snprintf(tmp, sizeof tmp, "%s.tmp", s_index);
        if (rename(tmp, s_index) == 0) r.f = fopen(s_index, "rb");
    }
    lib_track_t *t = calloc(1, sizeof *t);
    uint32_t hdr[2], *sums = NULL, room_for = 0;      /* of the titles */
    if (r.f && r.b && t && rd(&r, hdr, sizeof hdr) && hdr[0] == INDEX_MAGIC && hdr[1] >= INDEX_NO_FROM && hdr[1] <= INDEX_VERSION) {
        const bool old = hdr[1] == INDEX_NO_FROM;
        no_ids = hdr[1] < INDEX_VERSION;
        struct { song_id_t track; uint64_t file; uint32_t origin; } ids = { 0 };
        const size_t dl = strlen(s_dir);
        for (;;) {
            uint8_t type, flags;
            uint32_t path_at = 0;
            if (!rd(&r, &type, 1)) { s_rewrite = no_ids; break; }            /* a clean end */
            if (type == 0) {                                              /* a removed song: keep its id taken */
                entry_t **b = &s_blk[s_slots / BLOCK % MAX_BLOCKS];
                if (!room(s_slots) || (!*b && !(*b = malloc(BLOCK * sizeof **b)))) break;
                *E(s_slots++) = (entry_t){ .of = &nothing, .flags = F_DEAD | F_CARD };
                continue;
            }
            if (type != 1 || !rd(&r, &t->size, 8) || !rd(&r, &t->mtime, 8) || !rd(&r, &t->duration_ms, 4) ||
                !rd(&r, &t->sample_rate, 4) || !rd(&r, &t->track_no, 2) || !rd(&r, &t->track_total, 2) ||
                !rd(&r, &t->channels, 1) || !rd(&r, &t->format, 1) || !rd(&r, &flags, 1) || (!old && !rd(&r, &t->from, 1)) ||
                (!no_ids && (!rd(&r, &ids.track, 16) || !rd(&r, &ids.file, 8) || !rd(&r, &ids.origin, 4))) ||
                !(path_at = r.at + (uint32_t)r.p) || !rd_str(&r, t->path, sizeof t->path) || !rd_str(&r, t->title, sizeof t->title) ||
                !rd_str(&r, t->artist, sizeof t->artist) || !rd_str(&r, t->album, sizeof t->album) ||
                !rd_str(&r, t->genre, sizeof t->genre) || !rd_str(&r, t->place, sizeof t->place) || strncmp(t->path, s_dir, dl))
                break;
            t->has_art = flags & F_ART;
            t->partial = flags & F_PARTIAL;
            t->ours = flags & F_OURS;
            const uint32_t id = take(t, AT_END, no_ids ? 0 : path_at);      /* an older record looks different: until it is written anew, in memory */
            if (id == LIB_NONE) break;
            E(id)->song = song_of(&ids.track);
            E(id)->file = ids.file;
            if (id >= room_for) {
                uint32_t *more = realloc(sums, (room_for = id + id / 4 + 1024) * sizeof *more);
                if (!more) { free(sums); room_for = UINT32_MAX; }
                sums = more;
            }
            if (sums) sums[id] = hash_str(t->title);
        }
    }
    if (r.f) fclose(r.f);
    free(r.b);
    free(t);
    s_saved = s_slots;
    if (s_count) {
        read_names(sums);
        rank_begin();
        qsort(s_sorted, s_count, sizeof *s_sorted, cmp_sort);
        rank_end();
    }
    free(sums);
    for (uint32_t i = 0; no_ids && i < s_count; i++) { E(s_titles[i])->file = file_id_random(); give_track(s_titles[i], "", i); }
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
static bool dir_open(dir_t *d, const char *path)
{
    char b[260];
    return f_opendir(d, ff_path(path, b, sizeof b)) == FR_OK;
}
static void dir_close(dir_t *d) { f_closedir(d); }
/* 1 = an entry, 0 = the end, -1 = the card can't be read */
static int dir_next(dir_t *d, char *name, size_t cap, bool *is_dir, uint64_t *size, int64_t *mtime)
{
    static FILINFO fi;                            /* one scan at a time */
    if (f_readdir(d, &fi) != FR_OK) return -1;
    if (!fi.fname[0]) return 0;
    snprintf(name, cap, "%s", fi.fname);
    *is_dir = fi.fattrib & AM_DIR;
    *size = fi.fsize;
    *mtime = (int64_t)fi.fdate << 16 | fi.ftime;
    return 1;
}
static bool file_info(const char *path, uint64_t *size, int64_t *mtime)
{
    char b[260];
    FILINFO *fi = malloc(sizeof *fi);
    bool ok = fi && f_stat(ff_path(path, b, sizeof b), fi) == FR_OK;
    if (ok) { *size = fi->fsize; *mtime = (int64_t)fi->fdate << 16 | fi->ftime; }
    free(fi);
    return ok;
}
#else
typedef struct { DIR *d; char path[256]; } dir_t;
static bool dir_open(dir_t *d, const char *path) { snprintf(d->path, sizeof d->path, "%s", path); return (d->d = opendir(path)) != NULL; }
static void dir_close(dir_t *d) { closedir(d->d); }
static bool file_info(const char *path, uint64_t *size, int64_t *mtime)
{
    struct stat st;
    if (stat(path, &st) != 0) return false;
    *size = (uint64_t)st.st_size;
    *mtime = (int64_t)st.st_mtime;
    return true;
}
static int dir_next(dir_t *d, char *name, size_t cap, bool *is_dir, uint64_t *size, int64_t *mtime)
{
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

/* what the tags don't say comes from the file name and, below the library folder, Artist/.../Album */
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

static void fill_from_probe(lib_track_t *t, const media_info_t *mi)
{
    snprintf(t->title, sizeof t->title, "%s", mi->title);
    snprintf(t->artist, sizeof t->artist, "%s", mi->artist);
    snprintf(t->album, sizeof t->album, "%s", mi->album);
    const char *g = mi->genre;                    /* as people type them: trim */
    size_t gl = strlen(g += strspn(g, " "));
    while (gl && g[gl - 1] == ' ') gl--;
    snprintf(t->genre, sizeof t->genre, "%.*s", (int)gl, g);
    const char *slash = strrchr(t->path, '/'), *dot = strrchr(t->path, '.');
    if (!t->title[0]) {
        const char *s = slash ? slash + 1 : t->path;
        size_t n = dot && dot > s ? (size_t)(dot - s) : strlen(s);
        snprintf(t->title, sizeof t->title, "%.*s", (int)n, s);
    }
    const char *rel = t->path + strlen(s_dir) + 1, *first = strchr(rel, '/');
#ifdef TD_PLAIN_FILES                             /* the iPhone app: what was dragged in has a folder round it */
    if (first && strchr(first + 1, '/') && strchr(first + 1, '/') < slash) { rel = first + 1; first = strchr(rel, '/'); }
#endif
    if (slash && first && slash > first) {        /* at least two folders deep */
        const char *al = slash;
        while (al[-1] != '/') al--;
        if (!t->artist[0]) snprintf(t->artist, sizeof t->artist, "%.*s", (int)(first - rel), rel);
        if (!t->album[0]) snprintf(t->album, sizeof t->album, "%.*s", (int)(slash - al), al);
    }
    if (!t->artist[0]) snprintf(t->artist, sizeof t->artist, "Unknown Artist");
    t->track_no = mi->track_no;
    t->track_total = mi->track_total;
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
        } else if (fseek(s_songs, -1, SEEK_END) == 0) {       /* a line torn off by a power cut is closed first */
            const int c = fgetc(s_songs);
            fseek(s_songs, 0, SEEK_END);
            if (c != '\n') fputc('\n', s_songs);
        }
    }
    const entry_t *e = E(id);
    const long at = ftell(s_songs);
    song_id_text(&m.track, t);
    fprintf(s_songs, "%08x%08x\t%s\t%u\t%llu\t%s", (unsigned)(e->file >> 32), (unsigned)e->file, t, (unsigned)e->duration_ms, (unsigned long long)m.size, media_from_word(e->of->from));
    put_text(from); put_text(when); put_text(m.title); put_text(e->of->artist); put_text(e->of->album); put_text(m.path + strlen(s_dir) + 1);
    if (fputc('\n', s_songs) != EOF && !m.origin && at > 0) { m.origin = (uint32_t)at; put_more(id, &m); }
}

static bool s_joined;                             /* the index doesn't have the songs yet that library_same made one */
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
    for (uint32_t i = s_rewrite ? 0 : s_saved; i < s_slots; i++) if (!(E(i)->flags & (F_DEAD | F_CARD)) && !E(i)->rest->origin) write_song(i, "", "");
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
static bool free_again(uint64_t file)
{
    uint64_t size;
    int64_t mtime;
    char p[LIB_PATH_MAX];
    for (uint32_t i = 0; i < s_nold; i++) if (s_old[i].file == file && !moved(&s_old[i])) return false;
    for (uint32_t i = 0; i < s_slots; i++) if (E(i)->file == file && !(E(i)->flags & (F_DEAD | F_SERVED)) && (!path_of(i, p) || file_info(p, &size, &mtime))) return false;
    return true;
}

/* removed since the start, and here again: the workbench does that */
static uint32_t find_gone(const char *path)
{
    const uint32_t *t = s_paths.slot;
    const uint64_t h = hash_path(path);
    uint32_t last = LIB_NONE;
    for (uint32_t j = (uint32_t)h & (s_paths.cap - 1); s_paths.cap && t[j]; j = (j + 1) & (s_paths.cap - 1)) {
        const uint32_t id = t[j] - 1;
        if (E(id)->flags & F_DEAD && E(id)->hash == h && (last == LIB_NONE || id > last)) last = id;
    }
    return last;
}

/* Gives a file that was just taken in its IDs, and writes them down. was: the entry it had before, or LIB_NONE. Both locks held.
 * Returns whether it was in the library until now, here or somewhere else on the card. One that was deleted and is back is new. */
static bool who_is_it(uint32_t id, uint32_t was, const char *date, const char *source, const char *path, uint32_t at)
{
    entry_t *e = E(id);
    const bool ours = e->flags & F_OURS;
    if (was != LIB_NONE && E(was)->file) {
        const entry_t *o = E(was);
        more_t m;
        e->file = o->file;
        if ((ours || (same_names(was, id) && as_long(o, e))) && more_of(was, &m)) { join_song(id, &m, o->heard, o->plays); return !(o->flags & F_DEAD); }
        give_track(id, date, at);
        write_song(id, source, "");
        return !(o->flags & F_DEAD);
    }
    give_track(id, date, at);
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
            if (s_old[i].size == size && s_old[i].ms == e->duration_ms && (!named_now || !memcmp(&s_old[i].track, &e->rest->track, sizeof(song_id_t))) && free_again(s_old[i].file)) o = &s_old[i];
        if (o) {
            for (uint32_t i = 0; i < s_slots && !still; i++) still = i != id && E(i)->file == o->file && !(E(i)->flags & F_DEAD);
            e->file = o->file;
            const song_id_t track = ours || !here || o->size == size ? o->track : e->rest->track;
            uint32_t origin = 0;                  /* the first line there is of the song */
            for (uint32_t i = 0; i < s_nold; i++) if ((!origin || s_old[i].line < origin) && !memcmp(&s_old[i].track, &track, sizeof track)) origin = s_old[i].line;
            set_track(id, &track, origin);
            if (here && origin && o->size == size) return still;
        }
    }
    if (!o) e->file = file_id_random();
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
    uint32_t at, n = 0;
    LOCK();
    *ids = NULL;
    if (alive(id) && (n = run_of(E(id)->song, &at))) {
        if ((*ids = malloc(n * sizeof **ids))) memcpy(*ids, s_tracks + at, n * sizeof **ids);
        else n = 0;
    }
    UNLOCK();
    return n;
}

uint32_t library_elsewhere(uint32_t id)
{
    uint32_t at, n, is = LIB_NONE;
    LOCK();
    if (alive(id) && (n = run_of(E(id)->song, &at)))
        for (uint32_t i = 0; i < n; i++) {
            const entry_t *e = E(s_tracks[at + i]);
            if (!lent(e) && (is == LIB_NONE || !(e->flags & F_SERVED))) is = s_tracks[at + i];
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
        if (e->file) snprintf(file, FILE_ID_TEXT, "%08x%08x", (unsigned)(e->file >> 32), (unsigned)e->file);
    }
    UNLOCK();
}

uint32_t library_find_track(const char *track)
{
    song_id_t t;
    uint32_t at, id = LIB_NONE;
    if (!song_id_read(&t, track)) return LIB_NONE;
    LOCK();
    if (run_of(song_of(&t), &at)) id = s_tracks[at];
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
        if (same) { if (more_of(s, &m)) join_song(d, &m, E(s)->heard, E(s)->plays); }
        else {
            song_id_random(&m.track);
            set_track(d, &m.track, 0);
            E(d)->heard = E(d)->plays = 0;
        }
        write_song(d, "", "");
        s_twins_old = s_rewrite = true;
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
        if (e->flags & F_DEAD || e->of->format == MF_SCAPE || !e->file) continue;
        id = i;
        *file = e->file;
        *ms = e->duration_ms;
        break;
    }
    UNLOCK();
    return id;
}

uint32_t library_files_between(uint32_t from, uint32_t to)
{
    uint32_t n = 0;
    LOCK();
    for (uint32_t i = from; i < s_slots && i < to; i++) n += !(E(i)->flags & F_DEAD) && E(i)->of->format != MF_SCAPE && E(i)->file;
    UNLOCK();
    return n;
}

static uint32_t find_file(uint64_t file)                      /* lock held */
{
    for (uint32_t i = 0; i < s_slots; i++) if (E(i)->file == file && !(E(i)->flags & F_DEAD)) return i;
    for (uint32_t i = 0; i < s_served_slots; i++) if (E(SERVED_ID + i)->file == file && !(E(SERVED_ID + i)->flags & F_DEAD)) return SERVED_ID + i;
    return LIB_NONE;
}
uint32_t library_of_file(uint64_t file) { LOCK(); const uint32_t id = file ? find_file(file) : LIB_NONE; UNLOCK(); return id; }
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
    bool ok = a < SERVED_ID && b < SERVED_ID && a != b;            /* another deck decides that for its own */
    more_t ma, mb;
    if (ok && E(a)->song != E(b)->song && (ok = !own_song(a) && !own_song(b) && more_of(a, &ma) && more_of(b, &mb))) {
        /* the one whose first line in songs.tsv is further up was here first */
        const bool a_first = ma.origin && (!mb.origin || ma.origin < mb.origin);
        const more_t *with = a_first ? &ma : &mb;
        const uint64_t songs[2] = { E(a_first ? a : b)->song, E(a_first ? b : a)->song };
        const uint32_t plays = (uint32_t)E(a)->plays + E(b)->plays, heard = E(a)->heard > E(b)->heard ? E(a)->heard : E(b)->heard;
        for (int k = 0; k < 2; k++) {
            uint32_t at;
            const uint32_t n = run_of(songs[k], &at);
            for (uint32_t i = at; i < at + n; i++) {
                if (k) join_song(s_tracks[i], with, heard, plays < UINT16_MAX ? (uint16_t)plays : UINT16_MAX);
                else { E(s_tracks[i])->heard = heard; E(s_tracks[i])->plays = plays < UINT16_MAX ? (uint16_t)plays : UINT16_MAX; }
                if (k && !(E(s_tracks[i])->flags & F_SERVED)) write_song(s_tracks[i], "", "");
            }
        }
        s_twins_old = s_rewrite = true;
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
typedef struct { uint32_t id, was; bool fresh; char date[24], source[64]; } batch_t;
static batch_t  *s_batch;
static uint32_t  s_nbatch, s_batch_cap;
static uint32_t *s_told, s_ntold;                 /* those of them that s_new is to hear of */
static time_t    s_settled;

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
    return s_nbatch >= BATCH_MAX || (s_nbatch >= s_count / 4 && s_nbatch && (s_nbatch >= BATCH_MIN || llabs((long long)(time(NULL) - s_settled)) >= BATCH_S));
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
    uint32_t *ids = malloc(n * sizeof *ids), *at = malloc(n * sizeof *at), *told = realloc(s_told, (s_ntold + n) * sizeof *told), k = 0, all = 0;
    if (told) s_told = told;
    LOCK();
    const bool ok = ids && at && sorted_room(n);
    for (uint32_t i = 0; i < n; i++) {
        if (E(b[i].id)->flags & F_DEAD) continue;                     /* removed meanwhile */
        if (ok) ids[k++] = b[i].id; else { E(b[i].id)->flags |= F_DEAD; s_rewrite = s_st.full = true; }
    }
    UNLOCK();
    if (k) {
        sort_titles(ids, k);
        uint32_t *order = order_names(ids, k, &all);
        LOCK();
        uint32_t w = 0;
        for (uint32_t i = 0; i < k; i++) if (!(E(ids[i])->flags & F_DEAD)) ids[w++] = ids[i];
        k = w;
        if (order && (s_rank = BIG((s_slots + s_served_slots + 1) * sizeof *s_rank))) {
            memset(s_rank, 0, (s_slots + s_served_slots + 1) * sizeof *s_rank);
            for (uint32_t i = 0; i < all; i++) s_rank[slot_of(order[i])] = i + 1;
        }
        sorted_room(k);                           /* a server's songs may have come; what was there stays, whatever this says */
        if (s_count + k <= s_sorted_cap) {
            merge(s_titles, s_count, ids, k, cmp_titles);
            qsort(ids, k, sizeof *ids, cmp_sort);
            merge(s_sorted, s_count, ids, k, cmp_ids);
            s_count += k;
        } else for (uint32_t i = 0; i < k; i++) { E(ids[i])->flags |= F_DEAD; s_rewrite = s_st.full = true; }
        rank_end();
        s_twins_old = true;
        /* where each is by title, for its neighbours; then one after another as they were found */
        rank_begin();
        for (uint32_t i = 0; i < n; i++) at[i] = s_rank ? s_rank[slot_of(b[i].id)] - 1 : LIB_NONE;      /* 0: LIB_NONE */
        rank_end();
        UNLOCK();
        free(order);
        char *path = malloc(LIB_PATH_MAX);
        for (uint32_t i = 0; path && i < n; i++) {
            LOCK();
            if (!(E(b[i].id)->flags & F_DEAD)) {
                path_of(b[i].id, path);
                const uint32_t here = at[i] < s_count && s_titles[at[i]] == b[i].id ? at[i] : LIB_NONE;
                if (!who_is_it(b[i].id, b[i].was, b[i].date, b[i].source, path, here) && b[i].fresh && told) s_told[s_ntold++] = b[i].id;
            }
            UNLOCK();
        }
        free(path);
    }
    free(ids);
    free(at);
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

/* The song at path: known already, or read and taken in. LIB_NONE if it isn't playable. later: with the batch */
static uint32_t see_file(const char *path, uint64_t size, int64_t mtime, bool later)
{
    LOCK();
    uint32_t id = find_path(path);
    if (id != LIB_NONE) {
        entry_t *e = E(id);
        if (e->mark == mark_of(size, mtime) && e->of->from) { e->seen = s_pass; UNLOCK(); return id; }
    }
    UNLOCK();

    /* new or changed: reading it is the slow part, so not under the lock */
    media_info_t *mi = malloc(sizeof *mi);
    lib_track_t *t = calloc(1, sizeof *t);
    uint32_t got = LIB_NONE;
    bool fresh = false;
    s_probes++;
    if (mi && t && media_probe(path, mi) == 0) {
        snprintf(t->path, sizeof t->path, "%s", path);
        fill_from_probe(t, mi);
        t->size = size;
        t->mtime = mtime;
        TAKE(s_file);
        LOCK();
        id = find_path(path);                     /* the recorder may have added it meanwhile */
        if (id != LIB_NONE && E(id)->mark == mark_of(size, mtime)) {
            E(id)->seen = s_pass;
            if (!E(id)->of->from) { now_from(E(id), t->from); s_rewrite = true; }
            got = id;
        } else {
            const uint32_t was = id != LIB_NONE ? id : find_gone(path);
            fresh = id == LIB_NONE;
            if (id != LIB_NONE) { E(id)->flags |= F_DEAD; drop_dead(); s_rewrite = true; }
            got = take(t, later ? LATER : IN_ORDER, 0);
            if (got != LIB_NONE) {
                s_st.added++;
                if (!later) fresh = !who_is_it(got, was, mi->date, mi->source, path, LIB_NONE) && fresh;
                else {
                    if (!batch_add(got, was, fresh && s_tell_new && !t->ours, mi)) { E(got)->flags |= F_DEAD; s_rewrite = s_st.full = true; got = LIB_NONE; }
                    fresh = false;
                }
            }
        }
        UNLOCK();
        GIVE(s_file);
        if (fresh && got != LIB_NONE && s_tell_new && s_new && !t->ours) s_new(t);
    } else {
        s_st.unreadable++;
    }
    free(mi);
    free(t);
    return got;
}

static char s_walk[512];                          /* the path being looked at */

static bool walk(size_t len, int depth, void (*tick)(void))   /* false: the card failed, or memory is full */
{
    dir_t d;
    if (!dir_open(&d, s_walk)) return false;
    bool ok = true;
    for (int again = 2;;) {
        bool is_dir = false;
        uint64_t size = 0;
        int64_t mtime = 0;
        s_walk[len] = '/';
        int r = dir_next(&d, s_walk + len + 1, sizeof s_walk - len - 1, &is_dir, &size, &mtime);
        if (r < 0 && again-- > 0) {               /* exFAT: a folder that grew meanwhile can't be read on from here. From the top. */
            s_walk[len] = 0;
            dir_close(&d);
            if (!dir_open(&d, s_walk)) return false;
            continue;
        }
        if (r <= 0) { ok = r == 0; break; }
        if (s_walk[len + 1] == '.') continue;     /* hidden, and macOS "._" files */
        size_t n = strlen(s_walk);
        if (is_dir) {
            if (depth < MAX_DEPTH && n < sizeof ((lib_track_t *)0)->path && !(ok = walk(n, depth + 1, tick))) break;
            continue;
        }
        if (media_fmt_from_path(s_walk) == MF_UNKNOWN) continue;
        if (n >= sizeof ((lib_track_t *)0)->path) { s_st.too_long++; continue; }
        if (tick) tick();
        see_file(s_walk, size, mtime, true);
        if (s_st.full) { ok = false; break; }
        TAKE(s_file);
        const bool due = batch_due();
        GIVE(s_file);
        if (due) { if (s_index[0]) flush_index(); else settle(); tell_new(); }
    }
    s_walk[len] = 0;
    dir_close(&d);
    return ok;
}

int library_scan(void (*tick)(void))
{
    LOCK();
    if (s_st.scanning) { UNLOCK(); return -1; }
    s_st = (lib_status_t){ .scanning = true };
    s_pass++;
    s_tell_new = s_count > 0;
    UNLOCK();
    TAKE(s_file);
    s_settled = time(NULL);
    forget_copied();
    forget_old();
    GIVE(s_file);
    snprintf(s_walk, sizeof s_walk, "%s", s_dir);
    bool ok = walk(strlen(s_walk), 1, tick);
    settle();
    LOCK();
    if (ok) {                                     /* only a complete look can tell what is gone */
        for (uint32_t i = 0; i < s_slots; i++) {
            entry_t *e = E(i);
            if (!(e->flags & F_DEAD) && e->seen != s_pass) { e->flags |= F_DEAD; s_st.removed++; }
        }
        if (s_st.removed) { drop_dead(); s_rewrite = true; }
    }
    s_st.whole = ok;
    s_st.scanning = false;
    s_tell_new = false;
    UNLOCK();
    TAKE(s_file);
    forget_old();
    GIVE(s_file);
    flush_index();
    tell_new();
    LOGI("%u songs (%u read, %u removed, %u unreadable, %u paths too long)%s", (unsigned)s_count, (unsigned)s_st.added,
         (unsigned)s_st.removed, (unsigned)s_st.unreadable, (unsigned)s_st.too_long,
         s_st.full ? ": library full" : ok ? "" : ": card not read to the end");
    return ok ? 0 : -1;
}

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
        made = true;
    }
#endif
#ifdef ESP_PLATFORM
    if (!s_lock) s_lock = xSemaphoreCreateRecursiveMutex();
    if (!s_file) s_file = xSemaphoreCreateRecursiveMutex();
    if (!s_read) s_read = xSemaphoreCreateRecursiveMutex();
#endif
    snprintf(s_dir, sizeof s_dir, "%s", lib_dir);
    snprintf(s_index, sizeof s_index, "%s", index_path ? index_path : "");
    s_probes = 0;
    s_dev[0] = 0;
    LOCK();
    s_st.whole = false;
    free_all();
    load_index();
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
    LOGI("%u songs in the index", (unsigned)s_count);
    return 0;
}
#endif

void library_status(lib_status_t *out) { LOCK(); *out = s_st; UNLOCK(); }
uint32_t library_count(void) { return s_count; }
uint32_t library_probe_count(void) { return s_probes; }

/* ---- reading the tables ------------------------------------------------------------------ */
static void copy_out(uint32_t id, lib_track_t *o)
{
    const entry_t *e = E(id);
    o->id = id;
    o->path[0] = o->title[0] = 0;
    snprintf(o->artist, sizeof o->artist, "%s", e->of->artist);
    snprintf(o->album, sizeof o->album, "%s", e->of->album);
    snprintf(o->genre, sizeof o->genre, "%s", e->of->genre);
    o->track_no = e->track_no;
    o->track_total = e->of->track_total;
    o->duration_ms = e->duration_ms;
    o->sample_rate = e->of->sample_rate;
    o->channels = e->of->channels;
    o->format = e->of->format;
    o->has_art = e->flags & F_ART;
    o->partial = e->flags & F_PARTIAL;
    o->ours = e->flags & F_OURS;
    o->from = e->of->from;
    o->served = e->flags & F_SERVED;
    snprintf(o->place, sizeof o->place, "%s", e->of->place);
    o->plays = e->plays;
    o->size = 0;
    o->mtime = e->flags & F_SERVED ? (int64_t)e->mark : 0;
}

static void copy_more(lib_track_t *o)             /* no lock held: this waits for the card */
{
    more_t m;
    more_of(o->id, &m);
    snprintf(o->path, sizeof o->path, "%s", m.path);
    snprintf(o->title, sizeof o->title, "%s", m.title);
    o->size = m.size;
    if (!o->served) o->mtime = m.mtime;
}

bool library_at(uint32_t pos, lib_track_t *out)
{
    LOCK();
    bool ok = pos < s_count;
    if (ok) copy_out(s_sorted[pos], out);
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

uint32_t library_pos_of(uint32_t id)
{
    LOCK();
    uint32_t r = LIB_NONE;
    if (alive(id)) {
        uint32_t p = place(s_sorted, id, cmp_ids);
        if (p < s_count && s_sorted[p] == id) r = p;
    }
    UNLOCK();
    return r;
}

uint32_t library_add(const char *path)
{
    uint64_t size;
    int64_t mtime;
    if (!s_dir[0] || strlen(path) >= sizeof ((lib_track_t *)0)->path || !file_info(path, &size, &mtime)) return LIB_NONE;
    settle();                                     /* it may be among those a scan has just read */
    uint32_t id = see_file(path, size, mtime, false);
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
    if (alive(id) && E(id)->of->from != FROM_SERVER) { now_from(E(id), FROM_SERVER); s_rewrite = true; }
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
        if (id != LIB_NONE) { E(id)->flags |= F_DEAD; known++; }
    }
    if (known) { drop_dead(); s_rewrite = true; }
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
        for (uint32_t i = 0; i < s_count; i++) {
            if (s_sorted[i] != id) s_sorted[a++] = s_sorted[i];
            if (s_titles[i] != id) s_titles[b++] = s_titles[i];
        }
        s_count = a;
        E(id)->of = now;
        if (written) { E(id)->mark = mark_of(size, mtime); E(id)->kbps = kbps_of(size, E(id)->duration_ms); }
        sorted_insert(id);
        s_rewrite = true;
        s_unlisted++;
    }
    const bool scanning = s_st.scanning;
    UNLOCK();
    GIVE(s_file);
    if (ok && !scanning) flush_index();
    return ok;
}

uint32_t library_of_format(uint8_t format, uint32_t **ids)
{
    LOCK();
    uint32_t n = 0;
    *ids = malloc((s_count ? s_count : 1) * sizeof **ids);
    for (uint32_t i = 0; *ids && i < s_count; i++) if (E(s_sorted[i])->of->format == format && !(E(s_sorted[i])->flags & F_SERVED)) (*ids)[n++] = s_sorted[i];
    UNLOCK();
    return n;
}

uint32_t library_served_ids(uint32_t **ids)
{
    LOCK();
    uint32_t n = 0;
    *ids = malloc((s_n_served ? s_n_served : 1) * sizeof **ids);
    for (uint32_t i = 0; *ids && i < s_count && n < s_n_served; i++) if (E(s_sorted[i])->flags & F_SERVED && !lent(E(s_sorted[i]))) (*ids)[n++] = s_sorted[i];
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

/* the first in s_titles that isn't before this title. lock held */
static uint32_t first_titled(const char *title, const char *artist)
{
    char t[LIB_TITLE_MAX];
    uint32_t lo = 0, hi = s_count;
    many_reads(true);
    while (lo < hi) {
        const uint32_t mid = (lo + hi) / 2;
        const int c = cmp_str(title_of(s_titles[mid], t), title);
        if (c < 0 || (!c && artist && cmp_str(E(s_titles[mid])->of->artist, artist) < 0)) lo = mid + 1; else hi = mid;
    }
    many_reads(false);
    return lo;
}

uint32_t library_find_song(const char *artist, const char *title)
{
    char t[LIB_TITLE_MAX];
    LOCK();
    uint32_t id = LIB_NONE;
    for (uint32_t i = first_titled(title, NULL); i < s_count && (id == LIB_NONE || id >= SERVED_ID) && !cmp_str(title_of(s_titles[i], t), title); i++) {      /* rather the one on the card */
        const entry_t *e = E(s_titles[i]);
        if (!strcmp(e->of->artist, artist) && !strcasecmp(t, title) && (id == LIB_NONE || !(e->flags & F_SERVED))) id = s_titles[i];
    }
    UNLOCK();
    return id;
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
static bool same_sound(const entry_t *best, const entry_t *e)
{
    if (e->duration_ms > best->duration_ms + 3000) return false;
    /* two that are cut short may be of different ends */
    if (e->flags & F_PARTIAL) return !(best->flags & F_PARTIAL);
    return e->duration_ms + 3000 >= best->duration_ms;
}

/* s_titles goes by title and artist, so those that may be alike are beside each other. The titles are read once, from first to last */
uint32_t library_doubles(lib_double_t **out)
{
    LOCK();
    uint32_t n = 0, k = 0, cap = 0;
    lib_double_t *d = malloc((s_count ? s_count : 1) * sizeof *d);
    typedef struct { uint32_t id; uint64_t size; char title[LIB_TITLE_MAX]; } same_t;
    more_t m;
    same_t *g = NULL;                             /* those with one title, but for "The", and by one artist */
    many_reads(true);
    for (uint32_t i = 0; d && i <= s_count; i++) {
        char t[LIB_TITLE_MAX] = "";
        const entry_t *e = NULL;
        if (i < s_count) {
            e = E(s_titles[i]);
            if ((e->of->format != MF_M4A && e->of->format != MF_OPUS) || e->flags & F_SERVED || !named(e, title_of(s_titles[i], t))) continue;
        }
        if (k && (!e || cmp_str(g[0].title, t) || cmp_str(E(g[0].id)->of->artist, e->of->artist))) {
            for (uint32_t a = 0; a < k && k > 1; a++) g[a].size = more_of(g[a].id, &m) ? m.size : 0;
            for (uint32_t a = 0; a < k; a++)
                while (g[a].id != LIB_NONE) {
#define ALIKE(x, y) (g[y].id != LIB_NONE && !strcasecmp(g[y].title, g[x].title) && !strcasecmp(E(g[y].id)->of->artist, by))
                    const char *by = E(g[a].id)->of->artist;
                    uint32_t best = a;
                    for (uint32_t b = a + 1; b < k; b++) if (ALIKE(a, b) && better(E(g[b].id), g[b].size, E(g[best].id), g[best].size)) best = b;
                    const uint32_t keep = g[best].id;
                    g[best].id = LIB_NONE;
                    for (uint32_t b = a; b < k; b++) if (ALIKE(a, b) && same_sound(E(keep), E(g[b].id))) {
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
        g[k].id = s_titles[i];
        memcpy(g[k++].title, t, sizeof t);
    }
    many_reads(false);
    UNLOCK();
    free(g);
    *out = d;
    return n;
}

/* ---- a music server's songs ---- */
static bool same_song(const entry_t *e, const lib_track_t *t)
{
    return e->hash == hash_path(t->path) && !strcmp(e->rest->text + strlen(e->rest->text) + 1, t->title) && !strcmp(e->of->artist, t->artist) && !strcmp(e->of->album, t->album) && !strcmp(e->of->genre, t->genre) &&
           !strcmp(e->of->place, t->place) && e->track_no == t->track_no && e->duration_ms == t->duration_ms && e->rest->size == t->size && e->of->format == t->format;
}

/* as it was served once, also if it is gone now */
static uint32_t find_served(const lib_track_t *t)
{
    if (!s_paths.cap) return LIB_NONE;
    const uint32_t *h = s_paths.slot;
    for (uint32_t j = (uint32_t)hash_path(t->path) & (s_paths.cap - 1); h[j]; j = (j + 1) & (s_paths.cap - 1))
        if (h[j] - 1 >= SERVED_ID && same_song(E(h[j] - 1), t)) return h[j] - 1;
    return LIB_NONE;
}

void library_serve_begin(void) { LOCK(); s_serve_pass++; UNLOCK(); }
void library_lend_begin(void)  { LOCK(); s_lend_pass++; UNLOCK(); }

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
        const uint8_t pass = t[i].mtime <= LIB_DECKS ? s_lend_pass : s_serve_pass;
        E(id)->seen = pass;
        E(id)->mark = (uint32_t)t[i].mtime;
        if (now != LIB_NONE && now != id) E(now)->seen = (uint8_t)(pass - 1);      /* it has another title now, or so */
        took++;
    }
    if (k) {                                      /* one by one would move thousands of others each time */
        qsort(in, k, sizeof *in, cmp_sort);
        merge(s_sorted, s_count, in, k, cmp_ids);
        qsort(in, k, sizeof *in, cmp_sort_titles);
        merge(s_titles, s_count, in, k, cmp_titles);
        s_count += k;
        s_n_served += k;
        for (uint32_t i = 0; i < k; i++) {
            entry_t *e = E(in[i]);
            if (lent(e) && song_id_read(&e->rest->track, e->rest->text + sizeof LIB_LENT - 1)) e->song = song_of(&e->rest->track); else give_track(in[i], "", LIB_NONE);
        }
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
    if (id != LIB_NONE && (id < SERVED_ID || E(id)->seen != (lent(E(id)) ? s_lend_pass : s_serve_pass))) id = LIB_NONE;
    UNLOCK();
    return id;
}

static void serve_end(bool all, bool decks)
{
    LOCK();
    bool gone = false;
    for (uint32_t i = 0; i < s_served_slots; i++) {
        entry_t *e = E(SERVED_ID + i);
        if (!(e->flags & F_DEAD) && lent(e) == decks && (all || e->seen != (decks ? s_lend_pass : s_serve_pass))) { e->flags |= F_DEAD; gone = true; }
    }
    if (gone) drop_dead();
    UNLOCK();
}
void library_serve_end(void) { serve_end(false, false); }
void library_unserve(void)   { serve_end(true, false); }
void library_lend_end(void)  { serve_end(false, true); }
bool library_lent(uint32_t id) { const uint32_t by = library_served_by(id); return by && by <= LIB_DECKS; }
void library_lend_file(uint32_t id, uint64_t file) { LOCK(); if (alive(id) && lent(E(id))) E(id)->file = file; UNLOCK(); }
uint32_t library_lent_next(uint32_t from, uint64_t *file, uint32_t *ms)
{
    uint32_t id = LIB_NONE;
    LOCK();
    for (uint32_t i = from < SERVED_ID ? 0 : from - SERVED_ID; i < s_served_slots; i++) {
        const entry_t *e = E(SERVED_ID + i);
        if (e->flags & F_DEAD || !lent(e)) continue;
        id = SERVED_ID + i;
        *file = e->file;
        *ms = e->duration_ms;
        break;
    }
    UNLOCK();
    return id;
}

uint32_t library_card_songs(uint32_t **ids)
{
    LOCK();
    find_twins();
    uint32_t n = 0;
    *ids = malloc((s_count ? s_count : 1) * sizeof **ids);
    for (uint32_t i = 0; *ids && i < s_count; i++) if (!(E(s_sorted[i])->flags & (F_SERVED | F_TWIN))) (*ids)[n++] = s_sorted[i];
    UNLOCK();
    return n;
}

bool library_track(uint32_t id, char *track)
{
    more_t m;
    const bool ok = alive(id) && more_of(id, &m);
    if (ok) song_id_text(&m.track, track);
    return ok;
}

uint32_t   library_served_by(uint32_t id)  { return library_served(id) && known(id) ? E(id)->mark : 0; }
bool       library_served(uint32_t id)     { return id != LIB_NONE && id >= SERVED_ID; }
uint32_t library_served_count(void)
{
    LOCK();
    uint32_t n = 0;
    for (uint32_t i = 0; s_n_served && i < s_served_slots; i++) n += !(E(SERVED_ID + i)->flags & F_DEAD) && !lent(E(SERVED_ID + i));
    UNLOCK();
    return n;
}
void       library_show(lib_from_t from)   { s_from = from; }
lib_from_t library_shown(void)             { return s_from; }

const char *library_text(uint32_t id, lib_text_t what)
{
    if (!known(id)) return "";
    const entry_t *e = E(id);
    switch (what) {
    case LIB_ARTIST: return e->of->artist;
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
    static const char *const from[FROM_KINDS] = { "", "Radio", "Music server", "Bluetooth", "Imported", "Live", "Soundscapes" };
    if (by == LIB_BY_ORIGIN) return from[from_of(id)];
    return library_text(id, by == LIB_BY_ARTIST ? LIB_ARTIST : by == LIB_BY_ALBUM ? LIB_ALBUM : LIB_GENRE);
}

bool library_own_folder(uint32_t id, bool *artists)
{
    *artists = false;
    if (!alive(id) || library_served(id)) return false;
    LOCK();
    const entry_t *me = E(id);
    bool own = true;
    for (uint32_t i = 0; own && i < s_slots; i++) {
        const entry_t *e = E(i);
        if ((e->flags & F_DEAD) || e->of->dir != me->of->dir) continue;
        own = !strcasecmp(e->of->album, me->of->album);
        *artists |= strcasecmp(e->of->artist, me->of->artist) != 0;
    }
    UNLOCK();
    return own;
}

static int cmp_item(lib_by_t by, uint32_t a, uint32_t b)
{
    if (by == LIB_BY_ORIGIN) return (int)from_of(a) - (int)from_of(b);
    const char *la = label(by, a), *lb = label(by, b);
    if (!*la != !*lb) return *la ? -1 : 1;                    /* no name: at the end */
    int c = cmp_str(la, lb);
    if (c || by != LIB_BY_ALBUM) return c;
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
    return c ? c : ia < ib ? -1 : ia > ib;        /* they are all in one folder */
}

#define LIB_FILES ((lib_from_t)8)                 /* every file on the card */
/* twin: F_TWIN, each song once; F_HERE, once on each album. Lock held; may be in place */
static uint32_t only(uint32_t *ids, const uint32_t *from, uint32_t n, lib_from_t want, uint8_t twin)
{
    if (want != LIB_FILES) find_twins();
    uint32_t k = 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t f = E(from[i])->flags;
        if (f & F_SERVED ? want == LIB_SERVER || (want == LIB_BOTH && !(f & twin)) : want == LIB_FILES || (want != LIB_SERVER && !(f & twin))) ids[k++] = from[i];
    }
    return k;
}

static int cmp_plays(const void *pa, const void *pb)
{
    const uint32_t ia = *(const uint32_t *)pa, ib = *(const uint32_t *)pb;
    const entry_t *a = E(ia), *b = E(ib);
    if (a->plays != b->plays) return a->plays > b->plays ? -1 : 1;
    if (a->heard != b->heard) return a->heard > b->heard ? -1 : 1;      /* the one played last */
    return cmp_titles(ia, ib);
}

static bool shelf_of(lib_by_t by, const uint32_t *within, uint32_t n_in, lib_from_t want, lib_shelf_t *out)
{
    memset(out, 0, sizeof *out);
    out->by = by;
    LOCK();
    if (by == LIB_BY_ALBUM || by == LIB_BY_PLAYS) rank_begin();
    const uint32_t *src = within ? within : by == LIB_BY_SONG || by == LIB_BY_PLAYS ? s_titles : s_sorted;
    uint32_t total = within ? n_in : s_count, n = 0, nr = 0, cap = 0;
    uint32_t *in = malloc((total + 1) * sizeof *in), *ids = NULL;
    lib_group_t *run = NULL;
    bool ok = in != NULL;
    for (uint32_t i = 0; ok && i < total; i++) if (alive(src[i])) in[n++] = src[i];
    if (!ok) goto done;
    if (!within) n = only(in, in, n, want, by == LIB_BY_SONG || by == LIB_BY_PLAYS ? F_TWIN : F_HERE);
    if (by == LIB_BY_PLAYS) {
        uint32_t k = 0;
        for (uint32_t i = 0; i < n; i++) if (E(in[i])->plays) in[k++] = in[i];
        n = k;
        if (n > 1) qsort(in, n, sizeof *in, cmp_plays);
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
        if (by == LIB_BY_ALBUM && j - i > 1) qsort(ids + first, w - first, sizeof *ids, cmp_in_album);   /* a compilation */
        run[ng++] = (lib_group_t){ first, w - first };        /* ng <= i: run[] is read before it is reused */
        i = j;
    }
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

static uint32_t s_heard_last;

/* by its names, when that is all that is known; any case. lock held */
static uint32_t find_names(const char *artist, const char *title)
{
    char t[LIB_TITLE_MAX];
    const uint32_t at = first_titled(title, artist);
    return at < s_count && !cmp_str(title_of(s_titles[at], t), title) && !cmp_str(E(s_titles[at])->of->artist, artist) ? s_titles[at] : LIB_NONE;
}

void library_played(const char *path, const char *track, const char *artist, const char *title, uint32_t order, uint32_t times)
{
    if (!*path || !times) return;                           /* the radio: no song of the library's */
    LOCK();
    if (!order) order = s_heard_last + 1;
    if (order > s_heard_last) s_heard_last = order;
    song_id_t t;
    uint32_t id = find_path(path), at = 0, n = 0;
    if (id != LIB_NONE) n = run_of(E(id)->song, &at);
    else if (song_id_read(&t, track)) n = run_of(song_of(&t), &at);
    if (!n && *title && (id = find_names(artist, title)) != LIB_NONE && named(E(id), title)) n = run_of(E(id)->song, &at);
    for (uint32_t i = 0; i < n; i++) {
        entry_t *e = E(s_tracks[at + i]);
        const uint32_t now = e->plays + times - (order > 1 && order == e->heard);     /* 1: without a date. A song that ends while the history is read comes twice */
        e->plays = now < UINT16_MAX ? (uint16_t)now : UINT16_MAX;
        if (order > e->heard) e->heard = order;
    }
    UNLOCK();
}

void library_heard(const char *path, const char *track, const char *artist, const char *title, uint32_t order) { library_played(path, track, artist, title, order, 1); }

void library_unheard(void)
{
    LOCK();
    for (uint32_t i = 0; i < s_slots; i++) E(i)->heard = E(i)->plays = 0;
    for (uint32_t i = 0; i < s_served_slots; i++) E(SERVED_ID + i)->heard = E(SERVED_ID + i)->plays = 0;
    s_heard_last = 0;
    UNLOCK();
}

/* Already mixed: puts the never heard first and then the longest ago, and loosens that up again.
 * Linear: the player does this between two packets. */
static void by_heard(uint32_t *ids, uint32_t n, uint32_t *seed)
{
    typedef struct { uint32_t id, heard; } it_t;
    it_t *a = malloc(n * sizeof *a), *b = malloc(n * sizeof *b);
    uint32_t m = 0, k = 0;
    if (a && b) {
        for (uint32_t i = 0; i < n; i++) {
            uint32_t h = E(ids[i])->heard;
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
}

uint32_t library_queue(uint32_t *ids, uint32_t cap, bool shuffle, uint32_t seed, uint32_t first)
{
    LOCK();
    uint32_t n = s_count < cap ? s_count : cap;
    const uint8_t twin = shuffle ? F_TWIN : F_HERE;                                  /* in order: one album after another, and all of each */
    n = only(ids, s_sorted, n, s_from, twin);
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
            if (E(ids[i])->of->artist != E(ids[i - 1])->of->artist) continue;
            /* not far: it would bring back what was just heard, and a huge one-artist tail takes long */
            const uint32_t far = n / 8 < 500 ? n / 8 + 2 : 500;
            for (uint32_t k = i + 1; k < n && k < i + far; k++) {
                if (E(ids[k])->of->artist != E(ids[i - 1])->of->artist) {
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
