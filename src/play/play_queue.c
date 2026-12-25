#include "play/play_queue.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static uint32_t *s_q, s_len, s_pos;
static _Atomic uint32_t s_gen;

#define LOCK()   pthread_mutex_lock(&s_lock)
#define UNLOCK() pthread_mutex_unlock(&s_lock)

void queue_set(uint32_t *ids, uint32_t n, uint32_t first)
{
    uint32_t at = 0;
    while (ids && at < n && ids[at] != first) at++;
    LOCK();
    uint32_t *old = s_q;
    s_q = ids;
    s_len = ids ? n : 0;
    s_pos = at < s_len ? at : 0;
    s_gen++;
    UNLOCK();
    free(old);
}

void queue_go(uint32_t at)
{
    LOCK();
    if (at < s_len && at != s_pos) { s_pos = at; s_gen++; }
    UNLOCK();
}

static int by_id(const void *a, const void *b) { const uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b; return (x > y) - (x < y); }

bool queue_change(const uint32_t *ids, uint32_t n)
{
    const uint32_t len = s_len, pos = s_pos;                 /* nobody else changes them */
    uint32_t *sorted = malloc(((size_t)len + n + 1) * sizeof *sorted), *q = malloc(((size_t)len + n + 1) * sizeof *q);
    if (!sorted || !q || !len) { free(sorted); free(q); return true; }
    uint32_t k = 0, at = 0;
    memcpy(sorted, ids, n * sizeof *ids);
    qsort(sorted, n, sizeof *sorted, by_id);
    const bool stays = bsearch(&s_q[pos], sorted, n, sizeof *sorted, by_id);
    for (uint32_t i = 0; i < len; i++) {
        if (i == pos) at = k;
        if (i == pos || bsearch(&s_q[i], sorted, n, sizeof *sorted, by_id)) q[k++] = s_q[i];
    }
    memcpy(sorted, s_q, len * sizeof *sorted);
    qsort(sorted, len, sizeof *sorted, by_id);
    for (uint32_t i = 0; i < n; i++) if (!bsearch(&ids[i], sorted, len, sizeof *sorted, by_id)) q[k++] = ids[i];
    free(sorted);
    LOCK();
    uint32_t *old = s_q;
    s_q = q;
    s_len = k;
    s_pos = at;
    s_gen++;
    UNLOCK();
    free(old);
    return stays;
}

uint32_t queue_len(void) { LOCK(); uint32_t n = s_len; UNLOCK(); return n; }
uint32_t queue_pos(void) { LOCK(); uint32_t n = s_pos; UNLOCK(); return n; }
void queue_be(uint32_t at, uint32_t id) { LOCK(); if (at < s_len) s_q[at] = id; UNLOCK(); }
uint32_t queue_id(uint32_t at) { LOCK(); uint32_t id = at < s_len ? s_q[at] : QUEUE_NONE; UNLOCK(); return id; }
uint32_t queue_generation(void) { return s_gen; }

static uint32_t next(uint8_t repeat, bool user)
{
    if (!s_len) return QUEUE_NONE;
    if (repeat == REPEAT_ONE && !user) return s_pos;
    if (s_pos + 1 < s_len) return s_pos + 1;
    return repeat != REPEAT_OFF || user ? 0 : QUEUE_NONE;
}

uint32_t queue_next(uint8_t repeat, bool user) { LOCK(); uint32_t at = next(repeat, user); UNLOCK(); return at; }

void queue_view(uint8_t repeat, queue_view_t *v)
{
    LOCK();
    uint32_t at = next(repeat, false);
    *v = (queue_view_t){ .len = s_len, .pos = s_pos, .next = at == QUEUE_NONE ? QUEUE_NONE : s_q[at],
                         .ahead = !s_len ? 0 : repeat == REPEAT_ALL ? s_len - 1 : s_len - 1 - s_pos };
    UNLOCK();
}

bool queue_ahead(uint32_t k, uint32_t *at, uint32_t *id)
{
    LOCK();
    bool ok = s_len && k < s_len - 1;
    if (ok) {
        *at = (uint32_t)(((uint64_t)s_pos + 1 + k) % s_len);
        *id = s_q[*at];
    }
    UNLOCK();
    return ok;
}

/* ---- the file: magic, how many, the ids, their sum ---- */
#define MAGIC 0x45504154u                         /* "TAPE" */
#define MOST  1000000u

static uint32_t sum(const uint32_t *ids, uint32_t n)
{
    uint32_t h = 2166136261u ^ n;
    for (uint32_t i = 0; i < n; i++) h = (h ^ ids[i]) * 16777619u;
    return h;
}

bool queue_save(const char *path, const uint32_t *ids, uint32_t n)
{
    char tmp[128];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp || n > MOST) return false;
    if (!n) { remove(tmp); remove(path); return true; }
    FILE *f = fopen(tmp, "wb");
    if (!f) return false;
    const uint32_t head[2] = { MAGIC, n }, end = sum(ids, n);
    bool ok = fwrite(head, sizeof head, 1, f) == 1 && fwrite(ids, sizeof *ids, n, f) == n && fwrite(&end, sizeof end, 1, f) == 1;
    ok = fclose(f) == 0 && ok;
    if (ok) { remove(path); ok = rename(tmp, path) == 0; }
    else remove(tmp);
    return ok;
}

static uint32_t load(const char *path, uint32_t **ids)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    uint32_t head[2], end, n = 0, *q = NULL;
    if (fread(head, sizeof head, 1, f) == 1 && head[0] == MAGIC && head[1] && head[1] <= MOST && (q = malloc(head[1] * sizeof *q))
        && fread(q, sizeof *q, head[1], f) == head[1] && fread(&end, sizeof end, 1, f) == 1 && end == sum(q, head[1])) n = head[1];
    fclose(f);
    if (n) *ids = q; else free(q);
    return n;
}

uint32_t queue_load(const char *path, uint32_t **ids)
{
    char tmp[128];
    *ids = NULL;
    const uint32_t n = load(path, ids);
    if (n || snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) return n;
    return load(tmp, ids);                        /* the power went between remove and rename */
}
