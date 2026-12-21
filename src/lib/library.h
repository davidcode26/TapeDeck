#pragma once
/*
 * The library: every .m4a / .opus under /sdcard/TapeDeck/Library/<Artist>/<Album>/.
 *
 * Tags are read once and cached in /sdcard/TapeDeck/index.bin, keyed by path,
 * size and mtime, so boot only probes new or changed files.
 *
 * Tracks have stable ids (their slot; never reused until a full rescan), so a
 * play queue survives new recordings being added while it plays. The browse
 * order is Artist → Album → track number → title.
 *
 * Portable C; thread-safe on the device (a mutex around every call).
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define LIB_NONE UINT32_MAX

typedef struct {
    uint32_t id;
    char     path[256];
    char     title[128], artist[128], album[128], genre[64];
    uint16_t track_no, track_total;
    uint32_t duration_ms;
    uint32_t sample_rate;
    uint8_t  channels;
    uint8_t  format;         /* media_fmt_t: 1 = m4a/AAC, 2 = opus */
    bool     has_art, partial;
    uint64_t size;
    int64_t  mtime;
} lib_track_t;

/* lib_dir: folder to scan; index_path: cache file (NULL = no cache). 0 on success. */
int      library_init_at(const char *lib_dir, const char *index_path);
int      library_init(void);                 /* TD_LIB_DIR + /sdcard/TapeDeck/index.bin */
int      library_rescan(void);               /* re-walk the folder (uses the cache) */
uint32_t library_count(void);
/* pos-th track in browse order. false if out of range. */
bool     library_at(uint32_t pos, lib_track_t *out);
bool     library_get(uint32_t id, lib_track_t *out);
uint32_t library_pos_of(uint32_t id);        /* browse position, LIB_NONE if gone */
uint32_t library_add(const char *path);      /* after a recording is saved; returns id */
/* Play queue of every track: browse order, or shuffled with `first` (id) kept first.
 * Fills up to cap ids, returns how many. */
uint32_t library_queue(uint32_t *ids, uint32_t cap, bool shuffle, uint32_t seed, uint32_t first);
/* Same, only tracks whose genre matches (case-insensitive; "" = songs with no genre;
 * NULL = everything). first may be LIB_NONE. */
uint32_t library_queue_genre(uint32_t *ids, uint32_t cap, const char *genre, bool shuffle, uint32_t seed,
                             uint32_t first);
/* Any of several genres (a song matches if its genre is one of them). */
uint32_t library_queue_genres(uint32_t *ids, uint32_t cap, const char *const *genres, uint32_t n_genres,
                              bool shuffle, uint32_t seed, uint32_t first);

/* Genres present in the library, A–Z, songs with no genre tag last (name ""). Returns how
 * many there are (may exceed cap; only cap are filled). */
typedef struct { char name[64]; uint32_t count; } lib_genre_t;
uint32_t library_genres(lib_genre_t *out, uint32_t cap);
uint32_t library_probe_count(void);          /* files probed since init (tests: cache hits) */

#ifdef __cplusplus
}
#endif
