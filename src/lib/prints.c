#include "lib/prints.h"
#include "lib/bigfile.h"

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#define BIG(n)  heap_caps_malloc(n, MALLOC_CAP_SPIRAM)
#else
#define BIG(n)  malloc(n)
#endif

#define MAGIC 0x31525054u                                    /* "TPR1" */
#define SONG  0x474E4F53u                                    /* "SONG" */
#define KEEP  50                                             /* so few that are gone never matter */
#define FNV   2166136261u

/* before the steps of each song. sum: of the steps; check: of all before it */
typedef struct { uint32_t mark, ms; uint64_t file, twin; uint32_t steps, sum; uint8_t whole[PRINT_STEP], none[2]; uint32_t check; } head_t;

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static char          s_path[220], s_tmp[228];
static bf_t         *s_f;                                    /* open for reading, except while something is added */
static bool          s_open;
static print_info_t *s_p;                                    /* in the order of the file */
static uint32_t     *s_slot;                                 /* a hash table by file ID: number + 1 */
static uint32_t      s_n, s_cap, s_slots, s_end, s_age;      /* s_end: of what is on the card */
static uint8_t      *s_new;                                  /* what comes after it */
static uint32_t      s_new_n;

static void lock(void)   { pthread_mutex_lock(&s_lock); }
static void unlock(void) { pthread_mutex_unlock(&s_lock); }

static uint32_t fnv(uint32_t h, const void *d, size_t n)
{
    const uint8_t *p = d;
    while (n--) h = (h ^ *p++) * 16777619u;
    return h;
}
static uint32_t check(const head_t *h) { return fnv(FNV, h, offsetof(head_t, check)); }

static uint32_t *slot_of(uint64_t file)                      /* its own, or the free one */
{
    uint32_t j = (uint32_t)(file ^ file >> 32) & (s_slots - 1);
    while (s_slot[j] && s_p[s_slot[j] - 1].file != file) j = (j + 1) & (s_slots - 1);
    return &s_slot[j];
}

static bool room(void)
{
    if (s_n < s_cap) return true;
    const uint32_t cap = s_cap ? s_cap * 2 : 256;
    print_info_t *p = realloc(s_p, cap * sizeof *p);
    if (p) s_p = p;
    uint32_t *t = p ? calloc(cap * 2, sizeof *t) : NULL;
    if (!t) return false;
    free(s_slot);
    s_slot = t;
    s_slots = cap * 2;
    s_cap = cap;
    for (uint32_t i = 0; i < s_n; i++) if (s_p[i].file) *slot_of(s_p[i].file) = i + 1;
    return true;
}

/* a later one takes the place of an earlier one */
static bool note(const head_t *h, uint32_t at)
{
    if (!room()) return false;
    uint32_t *s = slot_of(h->file);
    const uint32_t old = *s;
    print_info_t *p = &s_p[s_n++];
    *p = (print_info_t){ .file = h->file, .twin = h->twin, .ms = h->ms, .at = at, .steps = (uint16_t)h->steps };
    memcpy(p->whole, h->whole, sizeof h->whole);
    *s = s_n;
    if (old) s_p[old - 1].file = 0;
    return true;
}

static bool keep(void);

static void shut(void)
{
    if (s_f) bf_close(s_f);
    free(s_p);
    free(s_slot);
    free(s_new);
    s_f = NULL;
    s_p = NULL;
    s_slot = NULL;
    s_new = NULL;
    s_n = s_cap = s_slots = s_end = s_new_n = 0;
    s_open = false;
    s_age++;
}
void prints_close(void) { lock(); shut(); unlock(); }

static bool open_it(void)
{
    shut();
    uint32_t magic = 0;
    if ((s_f = bf_open(s_path, BF_READ))) remove(s_tmp);
    else if (rename(s_tmp, s_path) == 0) s_f = bf_open(s_path, BF_READ);     /* the power went between remove and rename: the new one is whole */
    if (!s_f || bf_read(s_f, &magic, 4) != 4 || magic != MAGIC) {            /* new, or not one of ours */
        if (s_f) bf_close(s_f);
        magic = MAGIC;
        bf_t *f = bf_open(s_path, BF_CREATE);
        const bool ok = f && bf_write(f, &magic, 4) == 4;
        if (!f || bf_close(f) || !ok || !(s_f = bf_open(s_path, BF_READ))) { s_f = NULL; return false; }
    }
    const uint64_t size = bf_size(s_f);
    s_end = 4;
    for (head_t h; bf_seek(s_f, s_end) == 0 && bf_read(s_f, &h, sizeof h) == sizeof h; ) {
        if (h.mark != SONG || h.check != check(&h) || h.steps > PRINTS_LONG) break;
        const uint32_t next = s_end + (uint32_t)sizeof h + h.steps * PRINT_STEP;
        if (next > size) break;                              /* torn off: the next one is written over it */
        if (!note(&h, s_end + (uint32_t)sizeof h)) { shut(); return false; }
        s_end = next;
    }
    return s_open = true;
}

bool prints_open(const char *root)
{
    lock();
    snprintf(s_path, sizeof s_path, "%s/Tables", root);
    bool ok = !mkdir(s_path, 0775) || errno == EEXIST;
    snprintf(s_path, sizeof s_path, "%s/Tables/prints.tbl", root);
    snprintf(s_tmp, sizeof s_tmp, "%s.tmp", s_path);
    ok = ok && open_it();
    unlock();
    return ok;
}

bool prints_table(const char *name, char *out, size_t size)
{
    lock();
    const char *end = strrchr(s_path, '/');
    const bool ok = s_open && end && snprintf(out, size, "%.*s/%s", (int)(end - s_path), s_path, name) < (int)size;
    unlock();
    return ok;
}

void prints_rest(void)
{
    lock();
    keep();
    if (s_f) bf_close(s_f);
    s_f = NULL;
    unlock();
}

uint32_t prints_count(void) { lock(); const uint32_t n = s_n; unlock(); return n; }
uint32_t prints_age(void)   { lock(); const uint32_t n = s_age; unlock(); return n; }
bool prints_get(uint32_t i, print_info_t *out)
{
    lock();
    const bool ok = i < s_n && s_p[i].file;
    if (ok) *out = s_p[i];
    unlock();
    return ok;
}
uint32_t prints_find(uint64_t file, uint32_t ms)
{
    lock();
    const uint32_t i = s_n && file ? *slot_of(file) : 0;
    const bool ok = i && s_p[i - 1].ms == ms;
    unlock();
    return ok ? i - 1 : PRINTS_NONE;
}

static bool keep(void)
{
    if (!s_new_n) return true;
    if (!s_open) return false;
    if (s_f) bf_close(s_f);
    bf_t *f = bf_open(s_path, BF_UPDATE);
    bool ok = f && bf_seek(f, s_end) == 0 && bf_write(f, s_new, s_new_n) == s_new_n;
    if (f && bf_close(f)) ok = false;
    s_f = bf_open(s_path, BF_READ);
    if (ok) { s_end += s_new_n; s_new_n = 0; }
    return ok && s_f;
}
bool prints_keep(void) { lock(); const bool ok = keep(); unlock(); return ok; }

bool prints_add(uint64_t file, uint32_t ms, uint64_t twin, const uint8_t *steps, uint16_t n)
{
    if (!file || n > PRINTS_LONG) return false;
    const uint32_t len = (uint32_t)n * PRINT_STEP;
    head_t h = { .mark = SONG, .ms = ms, .file = file, .twin = twin, .steps = n, .sum = fnv(FNV, steps, len) };
    print_whole(steps, n, h.whole);
    h.check = check(&h);
    lock();
    bool ok = s_open && (s_new_n + sizeof h + len <= PRINTS_AT_ONCE || keep()) && (s_new || (s_new = BIG(PRINTS_AT_ONCE)));
    if (ok && (ok = note(&h, s_end + s_new_n + (uint32_t)sizeof h))) {
        memcpy(s_new + s_new_n, &h, sizeof h);
        memcpy(s_new + s_new_n + sizeof h, steps, len);
        s_new_n += (uint32_t)sizeof h + len;
    }
    unlock();
    return ok;
}

static bool get(uint32_t at, void *out, size_t n)
{
    if (at >= s_end) { memcpy(out, s_new + (at - s_end), n); return true; }
    if (!s_f) s_f = bf_open(s_path, BF_READ);
    return s_f && bf_seek(s_f, at) == 0 && bf_read(s_f, out, n) == n;
}

static int steps_of(const print_info_t *p, int from, int n, uint8_t *out, bool whole)
{
    if (from < 0 || from >= p->steps || n <= 0) return 0;
    if (n > p->steps - from) n = p->steps - from;
    if (!get(p->at + (uint32_t)from * PRINT_STEP, out, (size_t)n * PRINT_STEP)) return 0;
    if (whole) {
        head_t h;
        if (from || n != p->steps || !get(p->at - (uint32_t)sizeof h, &h, sizeof h) || h.sum != fnv(FNV, out, (size_t)n * PRINT_STEP)) return 0;
    }
    return n;
}
int prints_read(uint32_t i, int from, int n, uint8_t *out, bool whole)
{
    lock();
    n = s_open && i < s_n && s_p[i].file ? steps_of(&s_p[i], from, n, out, whole) : 0;
    unlock();
    return n;
}

void prints_tidy(bool (*wanted)(void *ctx, uint64_t file), bool (*tick)(void *ctx), void *ctx)
{
    uint32_t gone = 0, all = 0;
    print_info_t p;
    const uint32_t n = prints_count();
    for (uint32_t i = 0; i < n; i++, all++) {
        if (i % 64 == 0 && !tick(ctx)) return;
        gone += !prints_get(i, &p) || !wanted(ctx, p.file);
    }
    if (gone <= KEEP || gone < all / 4 || !prints_keep()) return;
    uint8_t *b = BIG(PRINTS_LONG * PRINT_STEP);
    bf_t *o = b ? bf_open(s_tmp, BF_CREATE) : NULL;
    const uint32_t magic = MAGIC;
    bool ok = o && bf_write(o, &magic, 4) == 4;
    for (uint32_t i = 0; ok && i < n; i++) {
        if (!prints_get(i, &p) || !wanted(ctx, p.file) || (p.steps && !prints_read(i, 0, p.steps, b, true))) continue;
        head_t h = { .mark = SONG, .ms = p.ms, .file = p.file, .twin = p.twin, .steps = p.steps, .sum = fnv(FNV, b, (size_t)p.steps * PRINT_STEP) };
        memcpy(h.whole, p.whole, sizeof h.whole);
        h.check = check(&h);
        ok = tick(ctx) && bf_write(o, &h, sizeof h) == sizeof h && bf_write(o, b, (size_t)p.steps * PRINT_STEP) == (size_t)p.steps * PRINT_STEP;
    }
    free(b);
    if (o) {
        if (bf_sync(o)) ok = false;
        if (bf_close(o)) ok = false;
    }
    lock();
    if (ok && s_open && s_n == n && !s_new_n) {
        if (s_f) bf_close(s_f);
        s_f = NULL;
        remove(s_path);
        rename(s_tmp, s_path);
        open_it();
    } else remove(s_tmp);
    unlock();
}
