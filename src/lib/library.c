#include "library.h"
#include "play/media_read.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#ifdef ESP_PLATFORM
#include "rec/recorder.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
static const char *TAG = "lib";
static SemaphoreHandle_t s_lock;
#define LOCK()   do { if (s_lock) xSemaphoreTakeRecursive(s_lock, portMAX_DELAY); } while (0)
#define UNLOCK() do { if (s_lock) xSemaphoreGiveRecursive(s_lock); } while (0)
#define LOGI(...) ESP_LOGI(TAG, __VA_ARGS__)
#else
#define LOCK()
#define UNLOCK()
#define LOGI(...) do { printf(__VA_ARGS__); putchar('\n'); } while (0)
#endif

#define INDEX_MAGIC   0x584C4454u   /* "TDLX" */
#define INDEX_VERSION 1
#define MAX_DEPTH     3

static lib_track_t *s_tracks;        /* slot = id */
static uint32_t     s_count, s_cap;  /* slots used / allocated */
static uint32_t    *s_sorted;        /* ids in browse order */
static char         s_dir[200], s_index[200];
static uint32_t     s_probes;
static bool         s_dirty;

/* ---- helpers ------------------------------------------------------------------- */
static int cmp_str(const char *a, const char *b)
{
    /* "The Beatles" files under B, like record shops */
    if (!strncasecmp(a, "the ", 4)) a += 4;
    if (!strncasecmp(b, "the ", 4)) b += 4;
    return strcasecmp(a, b);
}

static int cmp_tracks(const void *pa, const void *pb)
{
    const lib_track_t *a = &s_tracks[*(const uint32_t *)pa], *b = &s_tracks[*(const uint32_t *)pb];
    int c;
    if ((c = cmp_str(a->artist, b->artist))) return c;
    if ((c = cmp_str(a->album, b->album))) return c;
    if (a->track_no != b->track_no) return a->track_no < b->track_no ? -1 : 1;
    if ((c = strcasecmp(a->title, b->title))) return c;
    return strcmp(a->path, b->path);
}

static void resort(void)
{
    for (uint32_t i = 0; i < s_count; i++) s_sorted[i] = i;
    qsort(s_sorted, s_count, sizeof *s_sorted, cmp_tracks);
}

static bool grow(void)
{
    if (s_count < s_cap) return true;
    uint32_t cap = s_cap ? s_cap * 2 : 256;
    lib_track_t *t = realloc(s_tracks, cap * sizeof *t);
    if (!t) return false;
    s_tracks = t;
    uint32_t *o = realloc(s_sorted, cap * sizeof *o);
    if (!o) return false;
    s_sorted = o;
    s_cap = cap;
    return true;
}

static void fill_from_probe(lib_track_t *t, const media_info_t *mi, const char *path)
{
    snprintf(t->title, sizeof t->title, "%s", mi->title);
    snprintf(t->artist, sizeof t->artist, "%s", mi->artist);
    snprintf(t->album, sizeof t->album, "%s", mi->album);
    snprintf(t->genre, sizeof t->genre, "%s", mi->genre);
    if (!t->title[0]) {                                 /* untagged: use the file name */
        const char *slash = strrchr(path, '/'), *dot = strrchr(path, '.');
        const char *s = slash ? slash + 1 : path;
        size_t n = dot && dot > s ? (size_t)(dot - s) : strlen(s);
        snprintf(t->title, sizeof t->title, "%.*s", (int)n, s);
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
}

/* ---- index cache ----------------------------------------------------------------- */
static lib_track_t *s_cache;
static uint32_t     s_cache_n;

static int wr_str(FILE *f, const char *s)
{
    size_t n = strlen(s);
    if (n > 255) n = 255;
    uint8_t l = (uint8_t)n;
    return fwrite(&l, 1, 1, f) == 1 && fwrite(s, 1, n, f) == n ? 0 : -1;
}

static int rd_str(FILE *f, char *s, size_t cap)
{
    uint8_t l;
    if (fread(&l, 1, 1, f) != 1 || (size_t)l >= cap || fread(s, 1, l, f) != l) return -1;
    s[l] = 0;
    return 0;
}

static void save_index(void)
{
    if (!s_index[0] || !s_dirty) return;
    char tmp[210];
    snprintf(tmp, sizeof tmp, "%s.tmp", s_index);
    FILE *f = fopen(tmp, "wb");
    if (!f) return;
    uint32_t hdr[3] = { INDEX_MAGIC, INDEX_VERSION, s_count };
    bool ok = fwrite(hdr, sizeof hdr, 1, f) == 1;
    for (uint32_t i = 0; ok && i < s_count; i++) {
        const lib_track_t *t = &s_tracks[i];
        uint8_t flags = (t->has_art ? 1 : 0) | (t->partial ? 2 : 0);
        ok = wr_str(f, t->path) == 0 && fwrite(&t->size, 8, 1, f) == 1 && fwrite(&t->mtime, 8, 1, f) == 1 &&
             fwrite(&t->duration_ms, 4, 1, f) == 1 && fwrite(&t->sample_rate, 4, 1, f) == 1 &&
             fwrite(&t->track_no, 2, 1, f) == 1 && fwrite(&t->track_total, 2, 1, f) == 1 &&
             fwrite(&t->channels, 1, 1, f) == 1 && fwrite(&t->format, 1, 1, f) == 1 && fwrite(&flags, 1, 1, f) == 1 &&
             wr_str(f, t->title) == 0 && wr_str(f, t->artist) == 0 && wr_str(f, t->album) == 0 && wr_str(f, t->genre) == 0;
    }
    if (fclose(f) != 0) ok = false;
    if (ok) { remove(s_index); rename(tmp, s_index); s_dirty = false; }
    else remove(tmp);
}

static void load_index(void)
{
    free(s_cache);
    s_cache = NULL;
    s_cache_n = 0;
    if (!s_index[0]) return;
    FILE *f = fopen(s_index, "rb");
    if (!f) return;
    uint32_t hdr[3];
    if (fread(hdr, sizeof hdr, 1, f) == 1 && hdr[0] == INDEX_MAGIC && hdr[1] == INDEX_VERSION && hdr[2] < 200000) {
        s_cache = calloc(hdr[2] ? hdr[2] : 1, sizeof *s_cache);
        for (uint32_t i = 0; s_cache && i < hdr[2]; i++) {
            lib_track_t *t = &s_cache[i];
            uint8_t flags;
            if (rd_str(f, t->path, sizeof t->path) || fread(&t->size, 8, 1, f) != 1 || fread(&t->mtime, 8, 1, f) != 1 ||
                fread(&t->duration_ms, 4, 1, f) != 1 || fread(&t->sample_rate, 4, 1, f) != 1 ||
                fread(&t->track_no, 2, 1, f) != 1 || fread(&t->track_total, 2, 1, f) != 1 ||
                fread(&t->channels, 1, 1, f) != 1 || fread(&t->format, 1, 1, f) != 1 || fread(&flags, 1, 1, f) != 1 ||
                rd_str(f, t->title, sizeof t->title) || rd_str(f, t->artist, sizeof t->artist) ||
                rd_str(f, t->album, sizeof t->album) || rd_str(f, t->genre, sizeof t->genre))
                break;
            t->has_art = flags & 1;
            t->partial = flags & 2;
            s_cache_n = i + 1;
        }
    }
    fclose(f);
}

static const lib_track_t *cache_lookup(const char *path, uint64_t size, int64_t mtime)
{
    for (uint32_t i = 0; i < s_cache_n; i++)
        if (s_cache[i].size == size && s_cache[i].mtime == mtime && !strcmp(s_cache[i].path, path)) return &s_cache[i];
    return NULL;
}

/* ---- scanning ---------------------------------------------------------------------- */
static uint32_t add_file(const char *path, const struct stat *st)
{
    if (!grow()) return LIB_NONE;
    lib_track_t *t = &s_tracks[s_count];
    const lib_track_t *c = cache_lookup(path, (uint64_t)st->st_size, (int64_t)st->st_mtime);
    if (c) {
        *t = *c;
    } else {
        media_info_t mi;
        s_probes++;
        if (media_probe(path, &mi) != 0) return LIB_NONE;   /* not a playable file */
        memset(t, 0, sizeof *t);
        snprintf(t->path, sizeof t->path, "%s", path);
        fill_from_probe(t, &mi, path);
        t->size = (uint64_t)st->st_size;
        t->mtime = (int64_t)st->st_mtime;
        s_dirty = true;
    }
    t->id = s_count;
    return s_count++;
}

static void walk(const char *dir, int depth)
{
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    char path[256];
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        if (snprintf(path, sizeof path, "%s/%s", dir, e->d_name) >= (int)sizeof path) continue;
        struct stat st;
        if (stat(path, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) { if (depth < MAX_DEPTH) walk(path, depth + 1); }
        else if (media_fmt_from_path(path) != MF_UNKNOWN) add_file(path, &st);
    }
    closedir(d);
}

int library_rescan(void)
{
    LOCK();
    load_index();
    s_count = 0;
    walk(s_dir, 1);
    if (s_count != s_cache_n) s_dirty = true;            /* files were added or removed */
    resort();
    save_index();
    free(s_cache);
    s_cache = NULL;
    s_cache_n = 0;
    LOGI("%u tracks (%u files read, rest from index)", (unsigned)s_count, (unsigned)s_probes);
    UNLOCK();
    return 0;
}

int library_init_at(const char *lib_dir, const char *index_path)
{
#ifdef ESP_PLATFORM
    if (!s_lock) s_lock = xSemaphoreCreateRecursiveMutex();
#endif
    snprintf(s_dir, sizeof s_dir, "%s", lib_dir);
    snprintf(s_index, sizeof s_index, "%s", index_path ? index_path : "");
    s_probes = 0;
    s_count = 0;
    return library_rescan();
}

#ifdef ESP_PLATFORM
int library_init(void) { return library_init_at(TD_LIB_DIR, TD_ROOT "/index.bin"); }
#endif

uint32_t library_count(void) { return s_count; }
uint32_t library_probe_count(void) { return s_probes; }

bool library_at(uint32_t pos, lib_track_t *out)
{
    LOCK();
    bool ok = pos < s_count;
    if (ok) *out = s_tracks[s_sorted[pos]];
    UNLOCK();
    return ok;
}

bool library_get(uint32_t id, lib_track_t *out)
{
    LOCK();
    bool ok = id < s_count;
    if (ok) *out = s_tracks[id];
    UNLOCK();
    return ok;
}

uint32_t library_pos_of(uint32_t id)
{
    LOCK();
    uint32_t r = LIB_NONE;
    for (uint32_t i = 0; i < s_count; i++) if (s_sorted[i] == id) { r = i; break; }
    UNLOCK();
    return r;
}

uint32_t library_add(const char *path)
{
    LOCK();
    uint32_t id = LIB_NONE;
    for (uint32_t i = 0; i < s_count; i++) if (!strcmp(s_tracks[i].path, path)) { id = i; break; }
    struct stat st;
    if (id == LIB_NONE && stat(path, &st) == 0) {
        id = add_file(path, &st);
        if (id != LIB_NONE) { resort(); save_index(); }
    }
    UNLOCK();
    return id;
}

/* xorshift32: deterministic for a seed, so a shuffle can be reproduced */
static uint32_t rnd(uint32_t *s) { *s ^= *s << 13; *s ^= *s >> 17; *s ^= *s << 5; return *s; }

/* genre tags as people type them: compare trimmed, case-insensitive */
static void genre_key(const char *g, char *out, size_t cap)
{
    while (*g == ' ') g++;
    size_t n = strlen(g);
    while (n && g[n - 1] == ' ') n--;
    if (n >= cap) n = cap - 1;
    memcpy(out, g, n);
    out[n] = 0;
}

uint32_t library_queue(uint32_t *ids, uint32_t cap, bool shuffle, uint32_t seed, uint32_t first)
{
    return library_queue_genre(ids, cap, NULL, shuffle, seed, first);
}

uint32_t library_genres(lib_genre_t *out, uint32_t cap)
{
    LOCK();
    uint32_t n = 0;
    lib_genre_t *g = calloc(s_count ? s_count : 1, sizeof *g);       /* worst case: every song its own genre */
    if (g) {
        for (uint32_t i = 0; i < s_count; i++) {
            char k[64];
            genre_key(s_tracks[s_sorted[i]].genre, k, sizeof k);
            uint32_t j = 0;
            while (j < n && strcasecmp(g[j].name, k)) j++;
            if (j == n) { snprintf(g[n].name, sizeof g[n].name, "%s", k); n++; }
            g[j].count++;
        }
        /* A–Z, untagged last (insertion sort: genre lists are short) */
        for (uint32_t i = 1; i < n; i++) {
            lib_genre_t t = g[i];
            uint32_t j = i;
            while (j && (g[j - 1].name[0] == 0 ? t.name[0] != 0 : t.name[0] && strcasecmp(t.name, g[j - 1].name) < 0)) {
                g[j] = g[j - 1];
                j--;
            }
            g[j] = t;
        }
        for (uint32_t i = 0; i < n && i < cap; i++) out[i] = g[i];
        free(g);
    }
    UNLOCK();
    return n;
}

uint32_t library_queue_genre(uint32_t *ids, uint32_t cap, const char *genre, bool shuffle, uint32_t seed,
                             uint32_t first)
{
    return genre ? library_queue_genres(ids, cap, &genre, 1, shuffle, seed, first)
                 : library_queue_genres(ids, cap, NULL, 0, shuffle, seed, first);
}

static bool genre_any(const lib_track_t *t, const char *const *genres, uint32_t n)
{
    char k[64], w[64];
    genre_key(t->genre, k, sizeof k);
    for (uint32_t i = 0; i < n; i++) {
        genre_key(genres[i], w, sizeof w);
        if (!strcasecmp(k, w)) return true;
    }
    return false;
}

uint32_t library_queue_genres(uint32_t *ids, uint32_t cap, const char *const *genres, uint32_t n_genres,
                              bool shuffle, uint32_t seed, uint32_t first)
{
    LOCK();
    uint32_t n = 0;
    for (uint32_t i = 0; i < s_count && n < cap; i++)
        if (!genres || genre_any(&s_tracks[s_sorted[i]], genres, n_genres)) ids[n++] = s_sorted[i];
    if (shuffle && n > 1) {
        uint32_t s = seed ? seed : 0x9E3779B9u;
        for (uint32_t i = n - 1; i > 0; i--) {
            uint32_t j = rnd(&s) % (i + 1), t = ids[i];
            ids[i] = ids[j];
            ids[j] = t;
        }
        /* Avoid the same artist twice in a row where a later swap can fix it. */
        for (uint32_t i = 1; i + 1 < n; i++) {
            if (strcasecmp(s_tracks[ids[i]].artist, s_tracks[ids[i - 1]].artist)) continue;
            for (uint32_t k = i + 1; k < n; k++) {
                if (strcasecmp(s_tracks[ids[k]].artist, s_tracks[ids[i - 1]].artist)) {
                    uint32_t t = ids[i]; ids[i] = ids[k]; ids[k] = t;
                    break;
                }
            }
        }
    }
    if (first != LIB_NONE) {
        for (uint32_t i = 0; i < n; i++) {
            if (ids[i] != first) continue;
            if (shuffle) { ids[i] = ids[0]; ids[0] = first; }
            /* browse order: the queue simply starts there and wraps */
            else if (i) {
                uint32_t *tmp = malloc(i * sizeof *tmp);
                if (tmp) {
                    memcpy(tmp, ids, i * sizeof *tmp);
                    memmove(ids, ids + i, (n - i) * sizeof *ids);
                    memcpy(ids + (n - i), tmp, i * sizeof *tmp);
                    free(tmp);
                }
            }
            break;
        }
    }
    UNLOCK();
    return n;
}
