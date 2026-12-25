#include "lib/prints.h"
#include "audiofiles/bigfile.h"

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
#define LIST  0x314C5054u                                    /* "TPL1" */
#define KEEP  50                                             /* so few that are gone never matter */
#define FNV   2166136261u

/* before the steps of each song. sum: of the steps; check: of all before it */
typedef struct { uint32_t mark, ms; uint64_t file, twin; uint32_t steps, sum; uint8_t whole[PRINT_STEP], none[2]; uint32_t check; } head_t;

/* The same in short, one after the other in list.tbl: what is in memory of a song is only its place in s_slot. It is made of prints.tbl, and may
 * be deleted. check: of all before it */
typedef struct { uint64_t file, twin; uint32_t ms, at; uint16_t steps; uint8_t whole[PRINT_STEP]; uint32_t check; } row_t;
_Static_assert(sizeof(row_t) == 48, "written to the card");
#define ROWS   170u                                          /* read at once, 8 KB */
#define NUMBER 0xFFFFFu                                      /* of a slot: the song's number + 1. Above that some bits of its file ID, so that hardly ever another row is read for nothing */

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static char          s_path[220], s_tmp[228], s_list[220];
static bf_t         *s_f, *s_l;                              /* open for reading, except while something is added */
static bool          s_open;
static uint32_t     *s_slot;                                 /* a hash table by file ID; only the latest print of each */
static uint32_t      s_n, s_used, s_slots, s_end, s_age;     /* s_end: of what is on the card */
static uint32_t      s_rows;                                 /* so many are in list.tbl; the others are in s_new */
static row_t        *s_some;                                 /* ROWS of them, from s_some_at on */
static uint32_t      s_some_at, s_some_n;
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

static uint32_t row_check(const row_t *r) { return fnv(FNV, r, offsetof(row_t, check)); }
static row_t row_of(const head_t *h, uint32_t at)
{
    row_t r = { .file = h->file, .twin = h->twin, .ms = h->ms, .at = at, .steps = (uint16_t)h->steps };
    memcpy(r.whole, h->whole, sizeof r.whole);
    r.check = row_check(&r);
    return r;
}

/* The row of song i, from the card or from what isn't there yet */
static bool row(uint32_t i, row_t *out)
{
    if (i >= s_rows) {
        uint32_t at = 0;
        head_t h;
        for (uint32_t k = s_rows; at < s_new_n; k++, at += (uint32_t)sizeof h + h.steps * PRINT_STEP) {
            memcpy(&h, s_new + at, sizeof h);
            if (k == i) { *out = row_of(&h, s_end + at + (uint32_t)sizeof h); return true; }
        }
        return false;
    }
    if (i - s_some_at >= s_some_n) {
        if (!s_l && !(s_l = bf_open(s_list, BF_READ))) return false;
        s_some_at = i;
        s_some_n = bf_seek(s_l, 4 + (uint64_t)i * sizeof(row_t)) ? 0 : (uint32_t)(bf_read(s_l, s_some, ROWS * sizeof(row_t)) / sizeof(row_t));
        if (!s_some_n) return false;
    }
    *out = s_some[i - s_some_at];
    if (out->check == row_check(out) && out->steps <= PRINTS_LONG) return true;
    s_some_n = 0;                                            /* damaged: made anew at the next start */
    return false;
}

static uint32_t first_slot(uint64_t file) { return (uint32_t)(file ^ file >> 32) & (s_slots - 1); }
static uint32_t bits_of(uint64_t file) { return (uint32_t)((file * 0x9E3779B97F4A7C15ull) >> 32) & ~NUMBER; }

/* its own, with its row, or the free one */
static uint32_t *slot_of(uint64_t file, row_t *r)
{
    const uint32_t bits = bits_of(file);
    uint32_t j = first_slot(file);
    for (; s_slot[j]; j = (j + 1) & (s_slots - 1))
        if ((s_slot[j] & ~NUMBER) == bits && row((s_slot[j] & NUMBER) - 1, r) && r->file == file) break;
    return &s_slot[j];
}

/* Nine of ten may be taken. What was put in is put in again by its rows, in the order they have on the card */
static bool room(void)
{
    if ((s_used + 1) * 10 <= s_slots * 9) return true;
    const uint32_t slots = s_slots ? s_slots * 2 : 512, was = s_slots;
    uint32_t *t = BIG(slots * sizeof *t), *old = s_slot;
    if (!t) return false;
    memset(t, 0, slots * sizeof *t);
    s_slot = t;
    s_slots = slots;
    uint8_t *lives = BIG(s_n / 8 + 1);                       /* those whose place was taken by a later one stay out */
    bool ok = lives != NULL;
    if (ok) {
        memset(lives, 0, s_n / 8 + 1);
        for (uint32_t j = 0; j < was; j++) if (old[j]) { const uint32_t i = (old[j] & NUMBER) - 1; lives[i / 8] |= (uint8_t)(1u << i % 8); }
        for (uint32_t i = 0; ok && i < s_n; i++) {
            row_t r;
            if (!(lives[i / 8] >> i % 8 & 1)) continue;
            if (!(ok = row(i, &r))) break;
            uint32_t j = first_slot(r.file);
            while (t[j]) j = (j + 1) & (slots - 1);
            t[j] = bits_of(r.file) | (i + 1);
        }
    }
    free(lives);
    if (!ok) { free(t); s_slot = old; s_slots = was; return false; }
    free(old);
    return true;
}

/* A later one takes the place of an earlier one. Its row must be there already */
static bool note(uint64_t file)
{
    row_t r;
    if (s_n + 1 >= NUMBER || !room()) return false;
    uint32_t *s = slot_of(file, &r);
    if (!*s) s_used++;
    *s = bits_of(file) | ++s_n;
    return true;
}

/* It is the latest of its file */
static bool get_row(uint32_t i, row_t *r)
{
    if (i >= s_n || !row(i, r)) return false;
    const uint32_t is = bits_of(r->file) | (i + 1);
    uint32_t j = first_slot(r->file);
    while (s_slot[j] && s_slot[j] != is) j = (j + 1) & (s_slots - 1);
    return s_slot[j] != 0;
}

static bool keep(void);

static void shut(void)
{
    if (s_f) bf_close(s_f);
    if (s_l) bf_close(s_l);
    free(s_slot);
    free(s_some);
    free(s_new);
    s_f = s_l = NULL;
    s_slot = NULL;
    s_some = NULL;
    s_new = NULL;
    s_n = s_used = s_slots = s_end = s_new_n = s_rows = s_some_n = 0;
    s_open = false;
    s_age++;
}
void prints_close(void) { lock(); shut(); unlock(); }

static bool starts(bf_t *f, uint32_t with) { uint32_t m = 0; return bf_seek(f, 0) == 0 && bf_read(f, &m, 4) == 4 && m == with; }
static bool make(const char *path, uint32_t magic)
{
    bf_t *f = bf_open(path, BF_CREATE);
    const bool ok = f && bf_write(f, &magic, 4) == 4;
    return f && !bf_close(f) && ok;
}

/* rows behind those of list.tbl */
static bool add_rows(const row_t *r, uint32_t n)
{
    if (!n) return true;
    if (s_l) bf_close(s_l);
    s_l = NULL;
    s_some_n = 0;
    bf_t *f = bf_open(s_list, BF_UPDATE);
    bool ok = f && bf_seek(f, 4 + (uint64_t)s_rows * sizeof *r) == 0 && bf_write(f, r, n * sizeof *r) == n * sizeof *r;
    if (f && bf_close(f)) ok = false;
    if (ok) s_rows += n;
    return ok;
}

/* What list.tbl has, as far as it fits prints.tbl: each song is right behind the one before, and the last one is really there */
static bool read_list(uint64_t size)
{
    uint32_t n = 0, end = 4;
    row_t r;
    if (!(s_l = bf_open(s_list, BF_READ)) || !starts(s_l, LIST)) return false;
    s_rows = (uint32_t)((bf_size(s_l) - 4) / sizeof r);
    for (; n < s_rows && row(n, &r) && r.at == end + sizeof(head_t) && r.at + (uint64_t)r.steps * PRINT_STEP <= size; n++) end = r.at + r.steps * PRINT_STEP;
    s_rows = n;
    s_some_n = 0;
    if (!n) return true;
    head_t h;
    if (!row(n - 1, &r) || bf_seek(s_f, r.at - (uint32_t)sizeof h) || bf_read(s_f, &h, sizeof h) != sizeof h || h.mark != SONG || h.check != check(&h) || h.file != r.file || h.steps != r.steps) return false;
    for (uint32_t i = 0; i < n; i++) if (!row(i, &r) || !note(r.file)) return false;
    s_end = end;
    return true;
}

static bool open_it(void)
{
    shut();
    if (!(s_some = BIG(ROWS * sizeof *s_some))) return false;
    uint32_t magic = 0;
    if ((s_f = bf_open(s_path, BF_READ))) remove(s_tmp);
    else if (rename(s_tmp, s_path) == 0) s_f = bf_open(s_path, BF_READ);     /* the power went between remove and rename: the new one is whole */
    if (!s_f || bf_read(s_f, &magic, 4) != 4 || magic != MAGIC) {            /* new, or not one of ours */
        if (s_f) bf_close(s_f);
        if (!make(s_path, MAGIC) || !(s_f = bf_open(s_path, BF_READ))) { s_f = NULL; return false; }
    }
    const uint64_t size = bf_size(s_f);
    s_end = 4;
    if (!read_list(size)) {
        if (s_l) bf_close(s_l);
        s_l = NULL;
        s_n = s_used = s_rows = s_some_n = 0;
        s_end = 4;
        if (s_slot) memset(s_slot, 0, s_slots * sizeof *s_slot);
        if (!make(s_list, LIST)) { shut(); return false; }
    }
    /* What came after it: usually nothing. In pieces, so that the list grows even if this is cut off */
    row_t *some = NULL;
    bool ok = true;
    for (uint32_t n = 0; ok; ) {
        head_t h;
        const bool is = bf_seek(s_f, s_end) == 0 && bf_read(s_f, &h, sizeof h) == sizeof h && h.mark == SONG && h.check == check(&h) && h.steps <= PRINTS_LONG &&
                        s_end + sizeof h + (uint64_t)h.steps * PRINT_STEP <= size;      /* torn off: the next one is written over it */
        if (is && !some && !(some = BIG(ROWS * sizeof *some))) ok = false;
        if (n && (!is || n == ROWS)) {
            const uint32_t from = s_rows;
            ok = add_rows(some, n);
            for (uint32_t i = 0; ok && i < n; i++) ok = from + i == s_n && note(some[i].file);
            n = 0;
        }
        if (!is) break;
        if (ok) some[n++] = row_of(&h, s_end + (uint32_t)sizeof h);
        s_end += (uint32_t)sizeof h + h.steps * PRINT_STEP;
    }
    free(some);
    if (!ok) { shut(); return false; }
    return s_open = true;
}

bool prints_open(const char *root)
{
    lock();
    snprintf(s_path, sizeof s_path, "%s/Tables", root);
    bool ok = !mkdir(s_path, 0775) || errno == EEXIST;
    snprintf(s_path, sizeof s_path, "%s/Tables/prints.tbl", root);
    snprintf(s_tmp, sizeof s_tmp, "%s.tmp", s_path);
    snprintf(s_list, sizeof s_list, "%s/Tables/list.tbl", root);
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
    if (s_l) bf_close(s_l);
    s_f = s_l = NULL;
    unlock();
}

uint32_t prints_count(void) { lock(); const uint32_t n = s_n; unlock(); return n; }
uint32_t prints_age(void)   { lock(); const uint32_t n = s_age; unlock(); return n; }
bool prints_get(uint32_t i, print_info_t *out)
{
    row_t r;
    lock();
    const bool ok = get_row(i, &r);
    unlock();
    if (!ok) return false;
    *out = (print_info_t){ .file = r.file, .twin = r.twin, .ms = r.ms, .at = r.at, .steps = r.steps };
    memcpy(out->whole, r.whole, sizeof out->whole);
    return true;
}
uint32_t prints_find(uint64_t file, uint32_t ms)
{
    row_t r;
    lock();
    const uint32_t s = s_n && file ? *slot_of(file, &r) : 0;
    unlock();
    return s && r.ms == ms ? (s & NUMBER) - 1 : PRINTS_NONE;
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
    /* The rows after it: if the power goes in between they are made of it at the next start */
    const uint32_t n = s_n - s_rows;
    row_t *r = ok ? BIG(n * sizeof *r) : NULL;
    for (uint32_t i = 0; r && ok && i < n; i++) ok = row(s_rows + i, &r[i]);
    ok = ok && r && add_rows(r, n);
    free(r);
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
    if (ok) {
        memcpy(s_new + s_new_n, &h, sizeof h);
        memcpy(s_new + s_new_n + sizeof h, steps, len);
        s_new_n += (uint32_t)sizeof h + len;
        if (!(ok = note(file))) s_new_n -= (uint32_t)sizeof h + len;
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

static int steps_of(const row_t *p, int from, int n, uint8_t *out, bool whole)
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
    row_t r;
    lock();
    n = s_open && get_row(i, &r) ? steps_of(&r, from, n, out, whole) : 0;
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
    char list[228];                                          /* the short ones at the same time: going through the new file for them takes long */
    snprintf(list, sizeof list, "%s.tmp", s_list);
    const uint32_t kind = LIST;
    uint32_t at = 4;
    bf_t *l = ok ? bf_open(list, BF_CREATE) : NULL;
    ok = l && bf_write(l, &kind, 4) == 4;
    for (uint32_t i = 0; ok && i < n; i++) {
        if (!prints_get(i, &p) || !wanted(ctx, p.file) || (p.steps && !prints_read(i, 0, p.steps, b, true))) continue;
        head_t h = { .mark = SONG, .ms = p.ms, .file = p.file, .twin = p.twin, .steps = p.steps, .sum = fnv(FNV, b, (size_t)p.steps * PRINT_STEP) };
        memcpy(h.whole, p.whole, sizeof h.whole);
        h.check = check(&h);
        ok = tick(ctx) && bf_write(o, &h, sizeof h) == sizeof h && bf_write(o, b, (size_t)p.steps * PRINT_STEP) == (size_t)p.steps * PRINT_STEP;
        const row_t r = row_of(&h, at + (uint32_t)sizeof h);
        ok = ok && bf_write(l, &r, sizeof r) == sizeof r;
        at = r.at + r.steps * PRINT_STEP;
    }
    if (l && bf_close(l)) ok = false;
    free(b);
    if (o) {
        if (bf_sync(o)) ok = false;
        if (bf_close(o)) ok = false;
    }
    lock();
    if (ok && s_open && s_n == n && !s_new_n) {
        if (s_f) bf_close(s_f);
        s_f = NULL;
        if (s_l) bf_close(s_l);
        s_l = NULL;
        remove(s_list);                                      /* of the old one */
        remove(s_path);
        rename(s_tmp, s_path);
        rename(list, s_list);
        open_it();
    } else { remove(s_tmp); remove(list); }
    unlock();
}
