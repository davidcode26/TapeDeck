#include "lib/kept.h"
#include "audiofiles/bigfile.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* In the log: a file that wasn't there. What is written into one that is there isn't told */
#if defined(ESP_PLATFORM) && !defined(TD_APP)
#include "esp_log.h"
#define CREATED(path) ESP_LOGI("kept", "%s: a new file", path)
#else
#define CREATED(path) ((void)0)
#endif

/* At the beginning of each place; then the name, then the result */
typedef struct { uint32_t mark, turn; uint64_t name; uint32_t len, size, sum, check; } head_t;
_Static_assert(sizeof(head_t) == 32 && sizeof(head_t) + KEPT_NAME + KEPT_DATA <= KEPT_ROOM, "fits its place");
#define MARK 0x3150454bu                                     /* "KEP1" */

static uint32_t sum_of(uint32_t h, const void *p, size_t n) { for (const uint8_t *b = p; n--; b++) h = (h ^ *b) * 16777619u; return h; }
static uint32_t check_of(const head_t *h) { return sum_of(2166136261u, h, offsetof(head_t, check)); }
static uint64_t hash(const char *s) { uint64_t h = 14695981039346656037u; for (; *s; s++) h = (h ^ (uint8_t)*s) * 1099511628211u; return h; }
static uint64_t where(int i) { return (uint64_t)i * KEPT_ROOM; }
static bool head(bf_t *f, int i, head_t *h)
{
    return !bf_seek(f, where(i)) && bf_read(f, h, sizeof *h) == sizeof *h && h->mark == MARK && h->check == check_of(h) && h->len <= KEPT_NAME && h->size <= KEPT_DATA;
}
static bool head_put(bf_t *f, int i, head_t *h) { h->check = check_of(h); return !bf_seek(f, where(i)) && bf_write(f, h, sizeof *h) == sizeof *h; }
/* Where the name is, or -1. turn: the latest; old: the place to take for a new one. Places are taken from the first on, so the file has no holes */
static int find(bf_t *f, uint64_t name, head_t *is, uint32_t *turn, int *old)
{
    int at = -1;
    uint32_t least = UINT32_MAX;
    *turn = 0;
    *old = 0;
    for (int i = 0; i < KEPT_MOST; i++) {
        head_t h;
        if (!head(f, i, &h)) { if (least) { least = 0; *old = i; } continue; }
        if (h.turn > *turn) *turn = h.turn;
        if (h.turn < least) { least = h.turn; *old = i; }
        if (at < 0 && h.name == name) { at = i; *is = h; }
    }
    return at;
}

bool kept_put(const char *path, const char *name, const void *data, size_t n)
{
    const size_t len = strlen(name);
    if (len > KEPT_NAME || n > KEPT_DATA) return false;
    bf_t *f = bf_open(path, BF_UPDATE);
    if (!f) {
        if (!(f = bf_open(path, BF_CREATE))) return false;
        CREATED(path);
    }
    head_t h;
    uint32_t turn;
    int old, at = find(f, hash(name), &h, &turn, &old);
    if (at < 0) at = old;
    h = (head_t){ .mark = MARK, .turn = turn + 1, .name = hash(name), .len = (uint32_t)len, .size = (uint32_t)n, .sum = sum_of(sum_of(2166136261u, name, len), data, n) };
    const bool ok = head_put(f, at, &h) && bf_write(f, name, len) == len && bf_write(f, data, n) == n;
    return !bf_close(f) && ok;
}

void *kept_get(const char *path, const char *name, size_t *n)
{
    bf_t *f = bf_open(path, BF_READ);
    if (!f) return NULL;
    head_t h;
    uint32_t turn;
    int old;
    const int at = find(f, hash(name), &h, &turn, &old);
    char *p = at < 0 || h.len != strlen(name) ? NULL : malloc((size_t)h.len + h.size + 1);
    const size_t all = p ? (size_t)h.len + h.size : 0;
    const bool ok = p && !bf_seek(f, where(at) + sizeof h) && bf_read(f, p, all) == all && sum_of(2166136261u, p, all) == h.sum && !memcmp(p, name, h.len);
    bf_close(f);
    if (!ok) { free(p); return NULL; }
    *n = h.size;
    memmove(p, p + h.len, h.size);
    /* wanted again: noted only when others came since, so that it isn't a write each time */
    if (turn - h.turn >= KEPT_MOST / 2 && (f = bf_open(path, BF_UPDATE))) { h.turn = turn + 1; (void)head_put(f, at, &h); bf_close(f); }
    return p;
}
