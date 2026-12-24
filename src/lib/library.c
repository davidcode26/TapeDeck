#include "library.h"
#include "play/media_read.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#ifdef ESP_PLATFORM
#include "board/board.h"
#include "rec/recorder.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#ifdef TD_PLAIN_FILES
#include <dirent.h>
#include <sys/stat.h>
#else
#include "ff.h"
#endif
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
static const char *TAG = "lib";
/* s_lock: the tables; held only briefly, so the UI never waits. s_file: writing index.bin. */
static SemaphoreHandle_t s_lock, s_file;
#define TAKE(m)  do { if (m) xSemaphoreTakeRecursive(m, portMAX_DELAY); } while (0)
#define GIVE(m)  do { if (m) xSemaphoreGiveRecursive(m); } while (0)
#define LOGI(...) ESP_LOGI(TAG, __VA_ARGS__)
#define MEM_RESERVE (3u * 1024 * 1024)       /* PSRAM left for covers, audio buffers and the screen */
#else
#include <dirent.h>
#include <sys/stat.h>
#include <pthread.h>
static pthread_mutex_t s_lock, s_file;       /* real ones here too: the tests look for races */
#define TAKE(m)  pthread_mutex_lock(&(m))
#define GIVE(m)  pthread_mutex_unlock(&(m))
#define LOGI(...) do { printf(__VA_ARGS__); putchar('\n'); } while (0)
#endif
#include <unistd.h>
#define LOCK()   TAKE(s_lock)
#define UNLOCK() GIVE(s_lock)

#define INDEX_MAGIC   0x584C4454u   /* "TDLX" */
#define INDEX_VERSION 4
#define INDEX_NO_FROM 3             /* the one before didn't have where a song is from: the next scan looks into each file */
#define MAX_DEPTH     8
#define BLOCK         1024          /* songs per table block */
#define MAX_BLOCKS    128           /* 131072 songs */
#define CHUNK         65536         /* string memory is taken in pieces this big */
#define FLUSH_EVERY   200           /* new songs between index writes while scanning */

#define SERVED_ID     (BLOCK * MAX_BLOCKS)      /* a server's songs have ids from here: the index is numbered without them */

enum { F_ART = 1, F_PARTIAL = 2, F_DEAD = 4, F_OURS = 8, F_SERVED = 16, F_TWIN = 32 };      /* TWIN: served, and on the card too */

/* A song. Strings live in s_chunk memory and are never moved or freed; artist, album and genre are
 * interned, so equal text is the same pointer. Written once, then read-only except flags, seen and
 * what library_label changes (with s_file and s_lock). */
typedef struct {
    const char *path, *title, *artist, *album, *genre, *place;
    uint32_t heard;                /* see library_heard; 0 = never. Fits a gap on the device. */
    uint64_t size;
    int64_t  mtime;
    uint32_t duration_ms, sample_rate;
    uint16_t track_no, track_total;
    uint8_t  channels, format, flags, seen, from;
} entry_t;

static entry_t  *s_blk[2 * MAX_BLOCKS];
static _Atomic uint32_t s_slots, s_served_slots;   /* ids given out */
static uint32_t *s_sorted, *s_titles, s_sorted_cap;   /* living songs in browse order; by title */
static _Atomic uint32_t s_count, s_n_served;   /* of s_sorted; and how many of them are served */
static _Atomic lib_from_t s_from = LIB_BOTH;
static bool      s_twins_old;                  /* F_TWIN has to be looked at again */
typedef struct chunk { struct chunk *next; size_t used; char mem[]; } chunk_t;
static chunk_t  *s_chunk;
typedef struct { void *slot; uint32_t cap, n; } hash_t;
static hash_t    s_paths;                      /* uint32_t id + 1 */
static hash_t    s_names;                      /* const char * */
static char      s_dir[200], s_index[200];
static uint32_t  s_probes;
static uint32_t  s_saved;                      /* slots already in index.bin */
static bool      s_rewrite;                    /* index.bin is missing, damaged or has removed songs */
static uint8_t   s_pass, s_serve_pass;         /* scan number, for entry_t.seen; and of the server's catalogue */
static lib_status_t s_st;

static entry_t *E(uint32_t id) { return &s_blk[id / BLOCK][id % BLOCK]; }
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

static const char *keep(const char *s)
{
    size_t n = strlen(s) + 1;
    if (n == 1) return "";
    if (!s_chunk || s_chunk->used + n > CHUNK - sizeof(chunk_t)) {
        chunk_t *c = malloc(CHUNK);
        if (!c) return NULL;
        c->next = s_chunk;
        c->used = 0;
        s_chunk = c;
    }
    char *d = s_chunk->mem + s_chunk->used;
    s_chunk->used += n;
    return memcpy(d, s, n);
}

static uint32_t hash_str(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s) h = (h ^ (uint8_t)*s++) * 16777619u;
    return h;
}

/* makes room for one more in an open-addressed table; rehash puts an old item into the new one */
static bool hash_grow(hash_t *h, size_t item, uint32_t (*hash_of)(const void *))
{
    if ((h->n + 1) * 2 <= h->cap) return true;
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
static uint32_t path_hash(const void *p) { return hash_str(E(*(const uint32_t *)p - 1)->path); }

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

static uint32_t find_path(const char *path)
{
    if (!s_paths.cap) return LIB_NONE;
    const uint32_t *t = s_paths.slot;
    for (uint32_t j = hash_str(path) & (s_paths.cap - 1); t[j]; j = (j + 1) & (s_paths.cap - 1))
        if (!(E(t[j] - 1)->flags & F_DEAD) && !strcmp(E(t[j] - 1)->path, path)) return t[j] - 1;
    return LIB_NONE;
}

static void free_all(void)
{
    for (uint32_t i = 0; i < 2 * MAX_BLOCKS; i++) { free(s_blk[i]); s_blk[i] = NULL; }
    while (s_chunk) { chunk_t *n = s_chunk->next; free(s_chunk); s_chunk = n; }
    free(s_paths.slot);
    free(s_names.slot);
    free(s_sorted);
    free(s_titles);
    memset(&s_paths, 0, sizeof s_paths);
    memset(&s_names, 0, sizeof s_names);
    s_sorted = NULL;
    s_titles = NULL;
    s_slots = s_served_slots = s_count = s_n_served = s_sorted_cap = 0;
}

/* ---- browse order ------------------------------------------------------------------ */
static const char *file_under(const char *s) { return strncasecmp(s, "the ", 4) ? s : s + 4; }   /* like record shops */

static int cmp_str(const char *a, const char *b) { return a == b ? 0 : strcasecmp(file_under(a), file_under(b)); }

static int cmp_ids(uint32_t ia, uint32_t ib)
{
    const entry_t *a = E(ia), *b = E(ib);
    int c;
    if ((c = cmp_str(a->artist, b->artist))) return c;
    if ((c = cmp_str(a->album, b->album))) return c;
    if (a->track_no != b->track_no) return a->track_no < b->track_no ? -1 : 1;
    if ((c = strcasecmp(a->title, b->title))) return c;
    return strcmp(a->path, b->path);
}

static int cmp_sort(const void *a, const void *b) { return cmp_ids(*(const uint32_t *)a, *(const uint32_t *)b); }

static bool sorted_room(uint32_t more)
{
    if (s_count + more <= s_sorted_cap) return true;
    uint32_t cap = s_sorted_cap ? s_sorted_cap : 512;
    do cap *= 2; while (cap < s_count + more);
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
    int c = cmp_str(E(a)->title, E(b)->title);
    return c ? c : cmp_ids(a, b);
}
static int cmp_sort_titles(const void *a, const void *b) { return cmp_titles(*(const uint32_t *)a, *(const uint32_t *)b); }

/* where id belongs (or is) in a sorted list */
static uint32_t place(const uint32_t *list, uint32_t id, int (*cmp)(uint32_t, uint32_t))
{
    uint32_t lo = 0, hi = s_count;
    while (lo < hi) {
        uint32_t mid = (lo + hi) / 2;
        if (cmp(list[mid], id) < 0) lo = mid + 1; else hi = mid;
    }
    return lo;
}

static void sorted_insert(uint32_t id)
{
    uint32_t p = place(s_sorted, id, cmp_ids), t = place(s_titles, id, cmp_titles);
    memmove(s_sorted + p + 1, s_sorted + p, (s_count - p) * sizeof *s_sorted);
    memmove(s_titles + t + 1, s_titles + t, (s_count - t) * sizeof *s_titles);
    s_sorted[p] = s_titles[t] = id;
    s_count++;
    s_twins_old = true;
}

/* Takes a new song into the tables and returns its id. Call with the lock held.
 * LATER: it is in neither order yet, and there is room for it. */
typedef enum { AT_END, IN_ORDER, LATER } take_how_t;
static uint32_t take(const lib_track_t *t, take_how_t how)
{
    entry_t e = { .size = t->size, .mtime = t->mtime, .duration_ms = t->duration_ms, .sample_rate = t->sample_rate,
                  .track_no = t->track_no, .track_total = t->track_total, .channels = t->channels, .format = t->format,
                  .flags = (uint8_t)((t->has_art ? F_ART : 0) | (t->partial ? F_PARTIAL : 0) | (t->ours ? F_OURS : 0) | (t->served ? F_SERVED : 0)), .seen = t->served ? s_serve_pass : s_pass, .from = t->served ? FROM_SERVER : t->format == MF_SCAPE ? FROM_SCAPE : t->from };      /* older indexes have them as imported */
    _Atomic uint32_t *slots = t->served ? &s_served_slots : &s_slots;
    const uint32_t id = *slots + (t->served ? SERVED_ID : 0);
    entry_t **b = &s_blk[id / BLOCK % (2 * MAX_BLOCKS)];
    if (!room(*slots) || !sorted_room(1) || !hash_grow(&s_paths, sizeof(uint32_t), path_hash) ||
        (!*b && !(*b = malloc(BLOCK * sizeof **b))) || !(e.path = keep(t->path)) || !(e.title = keep(t->title)) ||
        !(e.artist = intern(t->artist)) || !(e.album = intern(t->album)) || !(e.genre = intern(t->genre)) || !(e.place = intern(t->place))) {
        if (!t->served) s_st.full = true;
        return LIB_NONE;
    }
    uint32_t *h = s_paths.slot, j = hash_str(e.path) & (s_paths.cap - 1);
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

/* ---- index.bin: a header, then one record per id, in order. New songs are appended. ---- */
#define REC_MAX (1 + 6 * 256 + 40)

static size_t put_str(uint8_t *p, const char *s)
{
    size_t n = strlen(s);
    if (n > 255) n = 255;
    p[0] = (uint8_t)n;
    memcpy(p + 1, s, n);
    return n + 1;
}

static size_t put_rec(uint8_t *p, const entry_t *e)
{
    if (e->flags & F_DEAD) { p[0] = 0; return 1; }
    size_t n = 0;
#define PUT(v) do { memcpy(p + n, &(v), sizeof(v)); n += sizeof(v); } while (0)
    p[n++] = 1;
    PUT(e->size); PUT(e->mtime); PUT(e->duration_ms); PUT(e->sample_rate); PUT(e->track_no); PUT(e->track_total);
    PUT(e->channels); PUT(e->format); PUT(e->flags); PUT(e->from);
#undef PUT
    n += put_str(p + n, e->path);
    n += put_str(p + n, e->title);
    n += put_str(p + n, e->artist);
    n += put_str(p + n, e->album);
    n += put_str(p + n, e->genre);
    n += put_str(p + n, e->place);
    return n;
}

/* Brings index.bin up to date: usually by appending, by a new file when it must be rewritten.
 * Entries don't change once made, so the tables needn't be locked for the slow part. */
static void flush_index(void)
{
    if (!s_index[0]) return;
    TAKE(s_file);
    LOCK();
    uint32_t n = s_slots;
    bool all = s_rewrite;
    s_rewrite = false;
    UNLOCK();
    uint32_t i = all ? 0 : s_saved;
    uint8_t *buf = i < n || all ? malloc(16384) : NULL;
    if (buf) {
        char tmp[210];
        snprintf(tmp, sizeof tmp, "%s.tmp", s_index);
        FILE *f = fopen(all ? tmp : s_index, all ? "wb" : "ab");
        bool ok = f != NULL;
        size_t used = 0;
        if (ok && all) {
            uint32_t hdr[2] = { INDEX_MAGIC, INDEX_VERSION };
            memcpy(buf, hdr, used = sizeof hdr);
        }
        for (; ok && i < n; i++) {
            if (used + REC_MAX > 16384) { ok = fwrite(buf, 1, used, f) == used; used = 0; }
            used += put_rec(buf + used, E(i));
        }
        if (ok && used) ok = fwrite(buf, 1, used, f) == used;
        if (f) {
            if (fflush(f) != 0 || fsync(fileno(f)) != 0) ok = false;
            if (fclose(f) != 0) ok = false;
        }
        if (ok && all) { remove(s_index); ok = rename(tmp, s_index) == 0; }
        else if (all) remove(tmp);
        if (ok) s_saved = n;
        if (!ok) s_rewrite = true;                /* a failed append may have left half a record */
        free(buf);
    } else if (all) {
        s_rewrite = true;
    }
    GIVE(s_file);
}

typedef struct { FILE *f; uint8_t *b; size_t n, p; } rd_t;

static bool rd(rd_t *r, void *out, size_t n)
{
    if (r->n - r->p < n) {
        memmove(r->b, r->b + r->p, r->n - r->p);
        r->n -= r->p;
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
    uint32_t hdr[2];
    if (r.f && r.b && t && rd(&r, hdr, sizeof hdr) && hdr[0] == INDEX_MAGIC && (hdr[1] == INDEX_VERSION || hdr[1] == INDEX_NO_FROM)) {
        const bool old = hdr[1] == INDEX_NO_FROM;
        const size_t dl = strlen(s_dir);
        for (;;) {
            uint8_t type, flags;
            if (!rd(&r, &type, 1)) { s_rewrite = old; break; }            /* a clean end */
            if (type == 0) {                                              /* a removed song: keep its id taken */
                entry_t **b = &s_blk[s_slots / BLOCK % MAX_BLOCKS];
                if (!room(s_slots) || (!*b && !(*b = malloc(BLOCK * sizeof **b)))) break;
                *E(s_slots++) = (entry_t){ .path = "", .title = "", .artist = "", .album = "", .genre = "", .place = "", .flags = F_DEAD };
                continue;
            }
            if (type != 1 || !rd(&r, &t->size, 8) || !rd(&r, &t->mtime, 8) || !rd(&r, &t->duration_ms, 4) ||
                !rd(&r, &t->sample_rate, 4) || !rd(&r, &t->track_no, 2) || !rd(&r, &t->track_total, 2) ||
                !rd(&r, &t->channels, 1) || !rd(&r, &t->format, 1) || !rd(&r, &flags, 1) || (!old && !rd(&r, &t->from, 1)) ||
                !rd_str(&r, t->path, sizeof t->path) || !rd_str(&r, t->title, sizeof t->title) ||
                !rd_str(&r, t->artist, sizeof t->artist) || !rd_str(&r, t->album, sizeof t->album) ||
                !rd_str(&r, t->genre, sizeof t->genre) || !rd_str(&r, t->place, sizeof t->place) || strncmp(t->path, s_dir, dl))
                break;
            t->has_art = flags & F_ART;
            t->partial = flags & F_PARTIAL;
            t->ours = flags & F_OURS;
            if (take(t, AT_END) == LIB_NONE) break;
        }
    }
    if (r.f) fclose(r.f);
    free(r.b);
    free(t);
    s_saved = s_slots;
    if (s_count) {
        qsort(s_sorted, s_count, sizeof *s_sorted, cmp_sort);
        memcpy(s_titles, s_sorted, s_count * sizeof *s_titles);
        qsort(s_titles, s_count, sizeof *s_titles, cmp_sort_titles);
    }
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

/* The song at path: known already, or read and taken in. LIB_NONE if it isn't playable. */
static uint32_t see_file(const char *path, uint64_t size, int64_t mtime)
{
    LOCK();
    uint32_t id = find_path(path);
    if (id != LIB_NONE) {
        entry_t *e = E(id);
        if (e->size == size && e->mtime == mtime && e->from) { e->seen = s_pass; UNLOCK(); return id; }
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
        LOCK();
        id = find_path(path);                     /* the recorder may have added it meanwhile */
        if (id != LIB_NONE && E(id)->size == size && E(id)->mtime == mtime) {
            E(id)->seen = s_pass;
            if (!E(id)->from) { E(id)->from = t->from; s_rewrite = true; }
            got = id;
        } else {
            uint32_t heard = 0;
            fresh = id == LIB_NONE;
            if (id != LIB_NONE) { heard = E(id)->heard; E(id)->flags |= F_DEAD; drop_dead(); s_rewrite = true; }
            got = take(t, IN_ORDER);
            if (got != LIB_NONE) { s_st.added++; E(got)->heard = heard; }
        }
        UNLOCK();
        if (fresh && got != LIB_NONE && s_tell_new && s_new && !t->ours) s_new(t);
    } else {
        s_st.unreadable++;
    }
    free(mi);
    free(t);
    return got;
}

static char s_walk[512];                          /* the path being looked at */
static uint32_t s_unflushed;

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
        uint32_t before = s_st.added;
        see_file(s_walk, size, mtime);
        if (s_st.full) { ok = false; break; }
        if (s_st.added != before && ++s_unflushed >= FLUSH_EVERY) { s_unflushed = 0; flush_index(); }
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
    s_unflushed = 0;
    TAKE(s_file);
    forget_copied();
    GIVE(s_file);
    snprintf(s_walk, sizeof s_walk, "%s", s_dir);
    bool ok = walk(strlen(s_walk), 1, tick);
    LOCK();
    if (ok) {                                     /* only a complete look can tell what is gone */
        for (uint32_t i = 0; i < s_slots; i++) {
            entry_t *e = E(i);
            if (!(e->flags & F_DEAD) && e->seen != s_pass) { e->flags |= F_DEAD; s_st.removed++; }
        }
        if (s_st.removed) { drop_dead(); s_rewrite = true; }
    }
    s_st.scanning = false;
    s_tell_new = false;
    UNLOCK();
    flush_index();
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
        made = true;
    }
#endif
#ifdef ESP_PLATFORM
    if (!s_lock) s_lock = xSemaphoreCreateRecursiveMutex();
    if (!s_file) s_file = xSemaphoreCreateRecursiveMutex();
#endif
    snprintf(s_dir, sizeof s_dir, "%s", lib_dir);
    snprintf(s_index, sizeof s_index, "%s", index_path ? index_path : "");
    s_probes = 0;
    LOCK();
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
    snprintf(o->path, sizeof o->path, "%s", e->path);
    snprintf(o->title, sizeof o->title, "%s", e->title);
    snprintf(o->artist, sizeof o->artist, "%s", e->artist);
    snprintf(o->album, sizeof o->album, "%s", e->album);
    snprintf(o->genre, sizeof o->genre, "%s", e->genre);
    o->track_no = e->track_no;
    o->track_total = e->track_total;
    o->duration_ms = e->duration_ms;
    o->sample_rate = e->sample_rate;
    o->channels = e->channels;
    o->format = e->format;
    o->has_art = e->flags & F_ART;
    o->partial = e->flags & F_PARTIAL;
    o->ours = e->flags & F_OURS;
    o->from = e->from;
    o->served = e->flags & F_SERVED;
    snprintf(o->place, sizeof o->place, "%s", e->place);
    o->size = e->size;
    o->mtime = e->mtime;
}

bool library_at(uint32_t pos, lib_track_t *out)
{
    LOCK();
    bool ok = pos < s_count;
    if (ok) copy_out(s_sorted[pos], out);
    UNLOCK();
    return ok;
}

bool library_get(uint32_t id, lib_track_t *out)
{
    LOCK();
    bool ok = alive(id);
    if (ok) copy_out(id, out);
    UNLOCK();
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
    uint32_t id = see_file(path, size, mtime);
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
    if (alive(id) && E(id)->from != FROM_SERVER) { E(id)->from = FROM_SERVER; s_rewrite = true; }
    UNLOCK();
    if (id != LIB_NONE && !s_st.scanning) flush_index();
    return id;
}

uint32_t library_remove_all(char *const *paths, uint32_t n)
{
    uint32_t known = 0;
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
    LOCK();
    const uint32_t id = find_path(path);
    const char *t = NULL, *p = NULL;
    if (id != LIB_NONE) {
        t = strcmp(E(id)->title, title) ? keep(title) : E(id)->title;
        p = intern(place);
    }
    const bool ok = t && p;
    if (ok) {
        uint32_t a = 0, b = 0;                    /* out of its place in both orders, and back in by its new name */
        for (uint32_t i = 0; i < s_count; i++) {
            if (s_sorted[i] != id) s_sorted[a++] = s_sorted[i];
            if (s_titles[i] != id) s_titles[b++] = s_titles[i];
        }
        s_count = a;
        E(id)->title = t;
        E(id)->place = p;
        if (written) { E(id)->size = size; E(id)->mtime = mtime; }
        sorted_insert(id);
        s_rewrite = true;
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
    for (uint32_t i = 0; *ids && i < s_count; i++) if (E(s_sorted[i])->format == format && !(E(s_sorted[i])->flags & F_SERVED)) (*ids)[n++] = s_sorted[i];
    UNLOCK();
    return n;
}

uint32_t library_served_ids(uint32_t **ids)
{
    LOCK();
    uint32_t n = 0;
    *ids = malloc((s_n_served ? s_n_served : 1) * sizeof **ids);
    for (uint32_t i = 0; *ids && i < s_count && n < s_n_served; i++) if (E(s_sorted[i])->flags & F_SERVED) (*ids)[n++] = s_sorted[i];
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

uint32_t library_find_song(const char *artist, const char *title)
{
    LOCK();
    uint32_t id = LIB_NONE;
    const char *a = NULL;                                     /* equal names are the same pointer */
    for (uint32_t i = 0; i < s_count && (id == LIB_NONE || id >= SERVED_ID); i++) {      /* rather the one on the card */
        const entry_t *e = E(s_sorted[i]);
        if (!a && !strcmp(e->artist, artist)) a = e->artist;
        if (a && e->artist == a && !strcasecmp(e->title, title) && (id == LIB_NONE || !(e->flags & F_SERVED))) id = s_sorted[i];
    }
    UNLOCK();
    return id;
}

/* ---- the same recording twice ---- */
static bool named(const entry_t *e)                           /* not something the recorder made up */
{
    return e->artist[0] && e->title[0] && strcmp(e->artist, "Unknown Artist") && strcmp(e->artist, "Microphones") &&
           !(!strncmp(e->title, "Track ", 6) && strspn(e->title + 6, "0123456789") == strlen(e->title + 6));
}
bool library_named(uint32_t id)
{
    LOCK();
    const bool ok = alive(id) && named(E(id));
    UNLOCK();
    return ok;
}
static bool better(const entry_t *a, const entry_t *b)
{
    const bool pa = a->flags & F_PARTIAL, pb = b->flags & F_PARTIAL;
    if (pa != pb) return pb;
    if (a->format != b->format) return a->format == MF_M4A;
    return a->size > b->size;
}
static bool same_sound(const entry_t *best, const entry_t *e)
{
    if (e->duration_ms > best->duration_ms + 3000) return false;
    /* two that are cut short may be of different ends */
    if (e->flags & F_PARTIAL) return !(best->flags & F_PARTIAL);
    return e->duration_ms + 3000 >= best->duration_ms;
}

uint32_t library_doubles(lib_double_t **out)
{
    LOCK();
    uint32_t n = 0;
    lib_double_t *d = malloc((s_count ? s_count : 1) * sizeof *d);
    uint32_t *g = malloc((s_count ? s_count : 1) * sizeof *g);      /* the songs of one artist */
    for (uint32_t i = 0; d && g && i < s_count;) {
        const char *artist = E(s_sorted[i])->artist;
        uint32_t k = 0;
        for (; i < s_count && !strcasecmp(E(s_sorted[i])->artist, artist); i++) {
            const entry_t *e = E(s_sorted[i]);
            if ((e->format == MF_M4A || e->format == MF_OPUS) && !(e->flags & F_SERVED) && named(e)) g[k++] = s_sorted[i];
        }
        for (uint32_t a = 0; a < k; a++) {
            while (g[a] != LIB_NONE) {
                const char *title = E(g[a])->title;
                uint32_t best = a;
                for (uint32_t b = a + 1; b < k; b++) if (g[b] != LIB_NONE && !strcasecmp(E(g[b])->title, title) && better(E(g[b]), E(g[best]))) best = b;
                const uint32_t keep = g[best];
                g[best] = LIB_NONE;
                for (uint32_t b = a; b < k; b++) if (g[b] != LIB_NONE && !strcasecmp(E(g[b])->title, title) && same_sound(E(keep), E(g[b]))) {
                    d[n++] = (lib_double_t){ g[b], keep };
                    g[b] = LIB_NONE;
                }
            }
        }
    }
    UNLOCK();
    free(g);
    *out = d;
    return n;
}

/* ---- a music server's songs ---- */
static bool same_song(const entry_t *e, const lib_track_t *t)
{
    return !strcmp(e->path, t->path) && !strcmp(e->title, t->title) && !strcmp(e->artist, t->artist) && !strcmp(e->album, t->album) && !strcmp(e->genre, t->genre) &&
           !strcmp(e->place, t->place) && e->track_no == t->track_no && e->duration_ms == t->duration_ms && e->size == t->size && e->format == t->format;
}

/* as it was served once, also if it is gone now */
static uint32_t find_served(const lib_track_t *t)
{
    if (!s_paths.cap) return LIB_NONE;
    const uint32_t *h = s_paths.slot;
    for (uint32_t j = hash_str(t->path) & (s_paths.cap - 1); h[j]; j = (j + 1) & (s_paths.cap - 1))
        if (h[j] - 1 >= SERVED_ID && same_song(E(h[j] - 1), t)) return h[j] - 1;
    return LIB_NONE;
}

static void merge(uint32_t *list, uint32_t have, const uint32_t *in, uint32_t n, int (*cmp)(uint32_t, uint32_t))
{
    for (uint32_t w = have + n; n;) list[--w] = have && cmp(list[have - 1], in[n - 1]) > 0 ? list[--have] : in[--n];
}

void library_serve_begin(void) { LOCK(); s_serve_pass++; UNLOCK(); }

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
            if (s) { *s = t[i]; s->served = true; s->ours = s->has_art = s->partial = false; id = take(s, LATER); }
            free(s);
            if (!(ok = id != LIB_NONE)) break;
            in[k++] = id;
        } else if (E(id)->flags & F_DEAD) {
            E(id)->flags &= (uint8_t)~F_DEAD;
            in[k++] = id;
        }
        E(id)->seen = s_serve_pass;
        E(id)->mtime = t[i].mtime;
        if (now != LIB_NONE && now != id) E(now)->seen = (uint8_t)(s_serve_pass - 1);      /* it has another title now, or so */
        took++;
    }
    if (k) {                                      /* one by one would move thousands of others each time */
        qsort(in, k, sizeof *in, cmp_sort);
        merge(s_sorted, s_count, in, k, cmp_ids);
        qsort(in, k, sizeof *in, cmp_sort_titles);
        merge(s_titles, s_count, in, k, cmp_titles);
        s_count += k;
        s_n_served += k;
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

uint32_t   library_served_by(uint32_t id)  { return library_served(id) && known(id) ? (uint32_t)E(id)->mtime : 0; }
bool       library_served(uint32_t id)     { return id != LIB_NONE && id >= SERVED_ID; }
uint32_t   library_served_count(void)      { return s_n_served; }
void       library_show(lib_from_t from)   { s_from = from; }
lib_from_t library_shown(void)             { return s_from; }

const char *library_text(uint32_t id, lib_text_t what)
{
    if (!known(id)) return "";
    const entry_t *e = E(id);
    switch (what) {
    case LIB_TITLE:  return e->title;
    case LIB_ARTIST: return e->artist;
    case LIB_ALBUM:  return e->album;
    case LIB_GENRE:  return e->genre;
    case LIB_PLACE:  return e->flags & F_SERVED ? "" : e->place;
    case LIB_COVER:  return e->flags & F_SERVED ? e->place : "";
    default:         return e->path;
    }
}

/* ---- shelves ------------------------------------------------------------------------------ */
static uint8_t from_of(uint32_t id) { const uint8_t f = known(id) ? E(id)->from : 0; return f && f < FROM_KINDS ? f : FROM_IMPORTED; }
static const char *label(lib_by_t by, uint32_t id)
{
    static const char *const from[FROM_KINDS] = { "", "Radio", "Music server", "Bluetooth", "Imported", "Live", "Soundscapes" };
    if (by == LIB_BY_SOURCE) return from[from_of(id)];
    return library_text(id, by == LIB_BY_ARTIST ? LIB_ARTIST : by == LIB_BY_ALBUM ? LIB_ALBUM : by == LIB_BY_GENRE ? LIB_GENRE : LIB_TITLE);
}

static size_t dir_len(const char *p);
bool library_own_folder(uint32_t id, bool *artists)
{
    *artists = false;
    if (!alive(id) || library_served(id)) return false;
    LOCK();
    const entry_t *me = E(id);
    const size_t n = dir_len(me->path);
    bool own = true;
    for (uint32_t i = 0; own && i < s_slots; i++) {
        const entry_t *e = E(i);
        if ((e->flags & F_DEAD) || strncmp(e->path, me->path, n + 1) || strchr(e->path + n + 1, '/')) continue;
        own = !strcasecmp(e->album, me->album);
        *artists |= strcasecmp(e->artist, me->artist) != 0;
    }
    UNLOCK();
    return own;
}

static size_t dir_len(const char *p) { const char *s = strrchr(p, '/'); return s ? (size_t)(s - p) : 0; }

static int cmp_item(lib_by_t by, uint32_t a, uint32_t b)
{
    if (by == LIB_BY_SOURCE) return (int)from_of(a) - (int)from_of(b);
    const char *la = label(by, a), *lb = label(by, b);
    if (!*la != !*lb) return *la ? -1 : 1;                    /* no name: at the end */
    int c = cmp_str(la, lb);
    if (c || by != LIB_BY_ALBUM) return c;
    /* what was recorded from a station is one album, though each song is in its artist's folder */
    const bool ra = from_of(a) == FROM_RADIO, rb = from_of(b) == FROM_RADIO;
    if (ra || rb) return (int)rb - (int)ra;
    const char *pa = E(a)->path, *pb = E(b)->path;
    size_t na = dir_len(pa), nb = dir_len(pb);
    if (na != nb) return na < nb ? -1 : 1;
    return memcmp(pa, pb, na);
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
    const entry_t *a = E(*(const uint32_t *)pa), *b = E(*(const uint32_t *)pb);
    if (a->track_no != b->track_no) return a->track_no < b->track_no ? -1 : 1;
    int c = strcasecmp(a->title, b->title);
    return c ? c : strcmp(a->path, b->path);
}

/* Songs of the same title, artist and album stand side by side in s_titles. */
static void find_twins(void)                      /* lock held */
{
    if (!s_twins_old || !s_n_served) return;
    s_twins_old = false;
    for (uint32_t i = 0, end; i < s_count; i = end) {
        const entry_t *a = E(s_titles[i]);
        for (end = i + 1; end < s_count; end++) {
            const entry_t *b = E(s_titles[end]);
            if (cmp_str(a->title, b->title) || cmp_str(a->artist, b->artist) || cmp_str(a->album, b->album)) break;
        }
        for (uint32_t k = i; k < end; k++) {
            entry_t *e = E(s_titles[k]);
            if (!(e->flags & F_SERVED)) continue;
            bool twin = false;
            for (uint32_t c = i; c < end && !twin; c++) {
                const entry_t *b = E(s_titles[c]);
                twin = !(b->flags & (F_SERVED | F_PARTIAL)) && b->duration_ms + 3000 >= e->duration_ms && e->duration_ms + 3000 >= b->duration_ms;
            }
            e->flags = (uint8_t)(twin ? e->flags | F_TWIN : e->flags & ~F_TWIN);
        }
    }
}

static uint32_t only(uint32_t *ids, const uint32_t *from, uint32_t n, lib_from_t want)      /* lock held; may be in place */
{
    if (want == LIB_BOTH) find_twins();
    uint32_t k = 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t f = E(from[i])->flags;
        if (f & F_SERVED ? want == LIB_SERVER || (want == LIB_BOTH && !(f & F_TWIN)) : want != LIB_SERVER) ids[k++] = from[i];
    }
    return k;
}

static bool shelf_of(lib_by_t by, const uint32_t *within, uint32_t n_in, lib_from_t want, lib_shelf_t *out)
{
    memset(out, 0, sizeof *out);
    out->by = by;
    LOCK();
    const uint32_t *src = within ? within : by == LIB_BY_SONG ? s_titles : s_sorted;
    uint32_t total = within ? n_in : s_count, n = 0, nr = 0, cap = 0;
    uint32_t *in = malloc((total + 1) * sizeof *in), *ids = NULL;
    lib_group_t *run = NULL;
    bool ok = in != NULL;
    for (uint32_t i = 0; ok && i < total; i++) if (alive(src[i])) in[n++] = src[i];
    if (!ok) goto done;
    if (!within) n = only(in, in, n, want);
    out->n = n;
    if (by == LIB_BY_SONG) { out->ids = in; out->ng = n; in = NULL; goto done; }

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
    UNLOCK();
    free(in);
    free(ids);
    free(run);
    if (!ok) memset(out, 0, sizeof *out);
    return ok;
}

bool library_shelf(lib_by_t by, const uint32_t *within, uint32_t n, lib_shelf_t *out) { return shelf_of(by, within, n, LIB_CARD, out); }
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

const char *library_shelf_name(const lib_shelf_t *s, uint32_t i)
{
    uint32_t n;
    const uint32_t *ids = library_shelf_songs(s, i, &n);
    return ids ? label(s->by, ids[0]) : "";
}

uint32_t library_shelf_letter(const lib_shelf_t *s, char letter)
{
    if (letter < 'A' || letter > 'Z' || !s->ng) return 0;
    const char key[2] = { letter, 0 };
    uint32_t lo = 0, hi = s->ng;
    while (lo < hi) {
        uint32_t mid = (lo + hi) / 2;
        const char *l = library_shelf_name(s, mid);
        if (*l && strcasecmp(file_under(l), key) < 0) lo = mid + 1; else hi = mid;
    }
    return lo < s->ng ? lo : s->ng - 1;
}

/* ---- queues ------------------------------------------------------------------------------------ */
/* xorshift32: deterministic for a seed, so a shuffle can be reproduced */
static uint32_t rnd(uint32_t *s) { *s ^= *s << 13; *s ^= *s >> 17; *s ^= *s << 5; return *s; }

static uint32_t s_heard_last;

void library_heard(const char *path, uint32_t order)
{
    LOCK();
    if (!order) order = s_heard_last + 1;
    if (order > s_heard_last) s_heard_last = order;
    uint32_t id = find_path(path);
    if (id != LIB_NONE && order > E(id)->heard) E(id)->heard = order;
    UNLOCK();
}

void library_unheard(void)
{
    LOCK();
    for (uint32_t i = 0; i < s_slots; i++) E(i)->heard = 0;
    for (uint32_t i = 0; i < s_served_slots; i++) E(SERVED_ID + i)->heard = 0;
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
    n = only(ids, s_sorted, n, s_from);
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
            if (E(ids[i])->artist != E(ids[i - 1])->artist) continue;
            /* not far: it would bring back what was just heard, and a huge one-artist tail takes long */
            const uint32_t far = n / 8 < 500 ? n / 8 + 2 : 500;
            for (uint32_t k = i + 1; k < n && k < i + far; k++) {
                if (E(ids[k])->artist != E(ids[i - 1])->artist) {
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
