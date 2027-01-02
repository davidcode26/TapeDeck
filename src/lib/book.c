#include "lib/book.h"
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

#define SONG  0x474E4F53u                                    /* "SONG" */
#define LIST  0x314B4254u                                    /* "TBK1" */
#define KEEP  50                                             /* so few that are gone never matter */
#define FNV   2166136261u
#ifndef AT_ONCE
#define AT_ONCE (128 * 1024)                                 /* written when there is so much */
#endif

/* before the pieces of each song. sum: of the pieces; check: of all before it */
typedef struct { uint32_t mark, ms; uint64_t file; uint32_t n, sum, none, check; } head_t;
_Static_assert(sizeof(head_t) == 32, "written to the card");

/* The same in short, one after the other in the list: what is in memory of a song is only its place in `slot`. It is made of the other file, and
 * may be deleted. check: of all before it */
typedef struct { uint64_t file; uint32_t ms, at, n, check; } row_t;
_Static_assert(sizeof(row_t) == 24, "written to the card");
#define ROWS   340u                                          /* read at once, 8 KB */
#define NUMBER 0xFFFFFu                                      /* of a slot: the song's number + 1. Above that some bits of its file ID, so that hardly ever another row is read for nothing */

struct book {
    pthread_mutex_t lock;
    char      path[240], tmp[240], list[240], list_tmp[240];
    uint32_t  magic, size, most, room;                       /* room: of `fresh` */
    bf_t     *f, *l;                                         /* open for reading, except while something is added */
    bool      open;
    uint32_t *slot;                                          /* a hash table by file ID; only the latest of each */
    uint32_t  n, used, slots, end, age;                      /* end: of what is on the card */
    uint32_t  rows;                                          /* so many are in the list; the others are in `fresh` */
    row_t    *some;                                          /* ROWS of them, from some_at on */
    uint32_t  some_at, some_n;
    uint8_t  *fresh;                                         /* what comes after it */
    uint32_t  fresh_n;
};

static void lock(book_t *b)   { pthread_mutex_lock(&b->lock); }
static void unlock(book_t *b) { pthread_mutex_unlock(&b->lock); }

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
    row_t r = { .file = h->file, .ms = h->ms, .at = at, .n = h->n };
    r.check = row_check(&r);
    return r;
}

/* The row of song i, from the card or from what isn't there yet */
static bool row(book_t *b, uint32_t i, row_t *out)
{
    if (i >= b->rows) {
        uint32_t at = 0;
        head_t h;
        for (uint32_t k = b->rows; at < b->fresh_n; k++, at += (uint32_t)sizeof h + h.n * b->size) {
            memcpy(&h, b->fresh + at, sizeof h);
            if (k == i) { *out = row_of(&h, b->end + at + (uint32_t)sizeof h); return true; }
        }
        return false;
    }
    if (i - b->some_at >= b->some_n) {
        if (!b->l && !(b->l = bf_open(b->list, BF_READ))) return false;
        b->some_at = i;
        b->some_n = bf_seek(b->l, 4 + (uint64_t)i * sizeof(row_t)) ? 0 : (uint32_t)(bf_read(b->l, b->some, ROWS * sizeof(row_t)) / sizeof(row_t));
        if (!b->some_n) return false;
    }
    *out = b->some[i - b->some_at];
    if (out->check == row_check(out) && out->n <= b->most) return true;
    b->some_n = 0;                                            /* damaged: made anew at the next start */
    return false;
}

static uint32_t first_slot(book_t *b, uint64_t file) { return (uint32_t)(file ^ file >> 32) & (b->slots - 1); }
static uint32_t bits_of(uint64_t file) { return (uint32_t)((file * 0x9E3779B97F4A7C15ull) >> 32) & ~NUMBER; }

/* its own, with its row, or the free one */
static uint32_t *slot_of(book_t *b, uint64_t file, row_t *r)
{
    const uint32_t bits = bits_of(file);
    uint32_t j = first_slot(b, file);
    for (; b->slot[j]; j = (j + 1) & (b->slots - 1))
        if ((b->slot[j] & ~NUMBER) == bits && row(b, (b->slot[j] & NUMBER) - 1, r) && r->file == file) break;
    return &b->slot[j];
}

/* Nine of ten may be taken. What was put in is put in again by its rows, in the order they have on the card */
static bool room(book_t *b)
{
    if ((b->used + 1) * 10 <= b->slots * 9) return true;
    const uint32_t slots = b->slots ? b->slots * 2 : 512, was = b->slots;
    uint32_t *t = BIG(slots * sizeof *t), *old = b->slot;
    if (!t) return false;
    memset(t, 0, slots * sizeof *t);
    b->slot = t;
    b->slots = slots;
    uint8_t *lives = BIG(b->n / 8 + 1);                       /* those whose place was taken by a later one stay out */
    bool ok = lives != NULL;
    if (ok) {
        memset(lives, 0, b->n / 8 + 1);
        for (uint32_t j = 0; j < was; j++) if (old[j]) { const uint32_t i = (old[j] & NUMBER) - 1; lives[i / 8] |= (uint8_t)(1u << i % 8); }
        for (uint32_t i = 0; ok && i < b->n; i++) {
            row_t r;
            if (!(lives[i / 8] >> i % 8 & 1)) continue;
            if (!(ok = row(b, i, &r))) break;
            uint32_t j = first_slot(b, r.file);
            while (t[j]) j = (j + 1) & (slots - 1);
            t[j] = bits_of(r.file) | (i + 1);
        }
    }
    free(lives);
    if (!ok) { free(t); b->slot = old; b->slots = was; return false; }
    free(old);
    return true;
}

/* A later one takes the place of an earlier one. Its row must be there already */
static bool note(book_t *b, uint64_t file)
{
    row_t r;
    if (b->n + 1 >= NUMBER || !room(b)) return false;
    uint32_t *s = slot_of(b, file, &r);
    if (!*s) b->used++;
    *s = bits_of(file) | ++b->n;
    return true;
}

/* It is the latest of its file */
static bool get_row(book_t *b, uint32_t i, row_t *r)
{
    if (i >= b->n || !row(b, i, r)) return false;
    const uint32_t is = bits_of(r->file) | (i + 1);
    uint32_t j = first_slot(b, r->file);
    while (b->slot[j] && b->slot[j] != is) j = (j + 1) & (b->slots - 1);
    return b->slot[j] != 0;
}

static bool keep(book_t *b);

static void shut(book_t *b)
{
    if (b->f) bf_close(b->f);
    if (b->l) bf_close(b->l);
    free(b->slot);
    free(b->some);
    free(b->fresh);
    b->f = b->l = NULL;
    b->slot = NULL;
    b->some = NULL;
    b->fresh = NULL;
    b->n = b->used = b->slots = b->end = b->fresh_n = b->rows = b->some_n = 0;
    b->open = false;
    b->age++;
}

static bool starts(bf_t *f, uint32_t with) { uint32_t m = 0; return bf_seek(f, 0) == 0 && bf_read(f, &m, 4) == 4 && m == with; }
static bool make(const char *path, uint32_t magic)
{
    bf_t *f = bf_open(path, BF_CREATE);
    const bool ok = f && bf_write(f, &magic, 4) == 4;
    return f && !bf_close(f) && ok;
}

/* rows behind those of the list */
static bool add_rows(book_t *b, const row_t *r, uint32_t n)
{
    if (!n) return true;
    if (b->l) bf_close(b->l);
    b->l = NULL;
    b->some_n = 0;
    bf_t *f = bf_open(b->list, BF_UPDATE);
    bool ok = f && bf_seek(f, 4 + (uint64_t)b->rows * sizeof *r) == 0 && bf_write(f, r, n * sizeof *r) == n * sizeof *r;
    if (f && bf_close(f)) ok = false;
    if (ok) b->rows += n;
    return ok;
}

/* What the list has, as far as it fits the other file: each song is right behind the one before, and the last one is really there */
static bool read_list(book_t *b, uint64_t size)
{
    uint32_t n = 0, end = 4;
    row_t r;
    if (!(b->l = bf_open(b->list, BF_READ)) || !starts(b->l, LIST)) return false;
    b->rows = (uint32_t)((bf_size(b->l) - 4) / sizeof r);
    for (; n < b->rows && row(b, n, &r) && r.at == end + sizeof(head_t) && r.at + (uint64_t)r.n * b->size <= size; n++) end = r.at + r.n * b->size;
    b->rows = n;
    b->some_n = 0;
    if (!n) return true;
    head_t h;
    if (!row(b, n - 1, &r) || bf_seek(b->f, r.at - (uint32_t)sizeof h) || bf_read(b->f, &h, sizeof h) != sizeof h || h.mark != SONG || h.check != check(&h) || h.file != r.file || h.n != r.n) return false;
    for (uint32_t i = 0; i < n; i++) if (!row(b, i, &r) || !note(b, r.file)) return false;
    b->end = end;
    return true;
}

static bool open_it(book_t *b)
{
    shut(b);
    if (!(b->some = BIG(ROWS * sizeof *b->some))) return false;
    uint32_t magic = 0;
    if ((b->f = bf_open(b->path, BF_READ))) remove(b->tmp);
    else if (rename(b->tmp, b->path) == 0) b->f = bf_open(b->path, BF_READ);     /* the power went between remove and rename: the new one is whole */
    if (!b->f || bf_read(b->f, &magic, 4) != 4 || magic != b->magic) {            /* new, or not one of ours */
        if (b->f) bf_close(b->f);
        if (!make(b->path, b->magic) || !(b->f = bf_open(b->path, BF_READ))) { b->f = NULL; return false; }
    }
    const uint64_t size = bf_size(b->f);
    b->end = 4;
    if (!read_list(b, size)) {
        if (b->l) bf_close(b->l);
        b->l = NULL;
        b->n = b->used = b->rows = b->some_n = 0;
        b->end = 4;
        if (b->slot) memset(b->slot, 0, b->slots * sizeof *b->slot);
        if (!make(b->list, LIST)) { shut(b); return false; }
    }
    /* What came after it: usually nothing. In pieces, so that the list grows even if this is cut off */
    row_t *some = NULL;
    bool ok = true;
    for (uint32_t n = 0; ok; ) {
        head_t h;
        const bool is = bf_seek(b->f, b->end) == 0 && bf_read(b->f, &h, sizeof h) == sizeof h && h.mark == SONG && h.check == check(&h) && h.n <= b->most &&
                        b->end + sizeof h + (uint64_t)h.n * b->size <= size;      /* torn off: the next one is written over it */
        if (is && !some && !(some = BIG(ROWS * sizeof *some))) ok = false;
        if (n && (!is || n == ROWS)) {
            const uint32_t from = b->rows;
            ok = add_rows(b, some, n);
            for (uint32_t i = 0; ok && i < n; i++) ok = from + i == b->n && note(b, some[i].file);
            n = 0;
        }
        if (!is) break;
        if (ok) some[n++] = row_of(&h, b->end + (uint32_t)sizeof h);
        b->end += (uint32_t)sizeof h + h.n * b->size;
    }
    free(some);
    if (!ok) { shut(b); return false; }
    return b->open = true;
}

book_t *book_open(const char *path, uint32_t magic, uint32_t size, uint32_t most)
{
    book_t *b = calloc(1, sizeof *b);
    if (!b) return NULL;
    pthread_mutex_init(&b->lock, NULL);
    b->magic = magic; b->size = size; b->most = most;
    b->room = AT_ONCE > sizeof(head_t) + most * size ? AT_ONCE : (uint32_t)sizeof(head_t) + most * size;
    snprintf(b->path, sizeof b->path, "%s.tbl", path);
    snprintf(b->tmp, sizeof b->tmp, "%s.tmp", path);
    snprintf(b->list, sizeof b->list, "%s.list", path);
    snprintf(b->list_tmp, sizeof b->list_tmp, "%s.ltmp", path);
    if (open_it(b)) return b;
    book_close(b);
    return NULL;
}

void book_close(book_t *b)
{
    if (!b) return;
    lock(b); shut(b); unlock(b);
    pthread_mutex_destroy(&b->lock);
    free(b);
}

void book_rest(book_t *b)
{
    lock(b);
    keep(b);
    if (b->f) bf_close(b->f);
    if (b->l) bf_close(b->l);
    b->f = b->l = NULL;
    unlock(b);
}

uint32_t book_count(book_t *b) { lock(b); const uint32_t n = b->n; unlock(b); return n; }
uint32_t book_age(book_t *b)   { lock(b); const uint32_t n = b->age; unlock(b); return n; }
bool book_get(book_t *b, uint32_t i, book_song_t *out)
{
    row_t r;
    lock(b);
    const bool ok = get_row(b, i, &r);
    unlock(b);
    if (ok) *out = (book_song_t){ .file = r.file, .ms = r.ms, .at = r.at, .n = r.n };
    return ok;
}
uint32_t book_find(book_t *b, uint64_t file, uint32_t ms)
{
    row_t r;
    lock(b);
    const uint32_t s = b->n && file ? *slot_of(b, file, &r) : 0;
    unlock(b);
    return s && r.ms == ms ? (s & NUMBER) - 1 : BOOK_NONE;
}

static bool keep(book_t *b)
{
    if (!b->fresh_n) return true;
    if (!b->open) return false;
    if (b->f) bf_close(b->f);
    bf_t *f = bf_open(b->path, BF_UPDATE);
    bool ok = f && bf_seek(f, b->end) == 0 && bf_write(f, b->fresh, b->fresh_n) == b->fresh_n;
    if (f && bf_close(f)) ok = false;
    b->f = bf_open(b->path, BF_READ);
    /* The rows after it: if the power goes in between they are made of it at the next start */
    const uint32_t n = b->n - b->rows;
    row_t *r = ok ? BIG(n * sizeof *r) : NULL;
    uint32_t at = 0;
    for (uint32_t i = 0; r && i < n; i++) {
        head_t h;
        memcpy(&h, b->fresh + at, sizeof h);
        r[i] = row_of(&h, b->end + at + (uint32_t)sizeof h);
        at += (uint32_t)sizeof h + h.n * b->size;
    }
    ok = ok && r && add_rows(b, r, n);
    free(r);
    if (ok) { b->end += b->fresh_n; b->fresh_n = 0; }
    return ok && b->f;
}
bool book_keep(book_t *b) { lock(b); const bool ok = keep(b); unlock(b); return ok; }

bool book_add(book_t *b, uint64_t file, uint32_t ms, const uint8_t *data, uint32_t n)
{
    if (!file || n > b->most) return false;
    const uint32_t len = n * b->size;
    head_t h = { .mark = SONG, .ms = ms, .file = file, .n = n, .sum = fnv(FNV, data, len) };
    h.check = check(&h);
    lock(b);
    bool ok = b->open && b->end <= UINT32_MAX - 2 * b->room && (b->fresh_n + sizeof h + len <= b->room || keep(b)) && (b->fresh || (b->fresh = BIG(b->room)));
    if (ok) {
        memcpy(b->fresh + b->fresh_n, &h, sizeof h);
        if (len) memcpy(b->fresh + b->fresh_n + sizeof h, data, len);
        b->fresh_n += (uint32_t)sizeof h + len;
        if (!(ok = note(b, file))) b->fresh_n -= (uint32_t)sizeof h + len;
    }
    unlock(b);
    return ok;
}

static bool get(book_t *b, uint32_t at, void *out, size_t n)
{
    if (at >= b->end) { memcpy(out, b->fresh + (at - b->end), n); return true; }
    if (!b->f) b->f = bf_open(b->path, BF_READ);
    return b->f && bf_seek(b->f, at) == 0 && bf_read(b->f, out, n) == n;
}

static uint32_t pieces(book_t *b, const row_t *p, uint32_t from, uint32_t n, uint8_t *out, bool whole)
{
    if (from >= p->n || !n) return 0;
    if (n > p->n - from) n = p->n - from;
    if (!get(b, p->at + from * b->size, out, (size_t)n * b->size)) return 0;
    if (whole) {
        head_t h;
        if (from || n != p->n || !get(b, p->at - (uint32_t)sizeof h, &h, sizeof h) || h.sum != fnv(FNV, out, (size_t)n * b->size)) return 0;
    }
    return n;
}
uint32_t book_read(book_t *b, uint32_t i, uint32_t from, uint32_t n, uint8_t *out, bool whole)
{
    row_t r;
    lock(b);
    n = b->open && get_row(b, i, &r) ? pieces(b, &r, from, n, out, whole) : 0;
    unlock(b);
    return n;
}

/* How many songs are gone, of every so many'th one: *of is how many it looked at. All are asked for in the order of their files, some at a time: one by
 * one is a dozen reads of the card each, and that was ten minutes and more of it at each start of a deck with 35,000. stays: a bit for each that is not gone.
 * false: stopped, or no memory */
typedef struct { uint64_t file; uint32_t i; } who_t;
static int by_file(const void *a, const void *b) { const uint64_t x = ((const who_t *)a)->file, y = ((const who_t *)b)->file; return x < y ? -1 : x > y; }
static bool look(book_t *b, uint32_t n, uint32_t every, uint32_t *gone, uint32_t *of, uint8_t *stays, book_wanted_t wanted, bool (*tick)(void *ctx), void *ctx)
{
    enum { SOME = 256 };
    who_t *w = BIG((n / every + 1) * sizeof *w);
    uint64_t *f = malloc(SOME * sizeof *f);
    bool *yes = malloc(SOME * sizeof *yes), ok = w && f && yes;
    uint32_t m = 0, k;
    *gone = *of = 0;
    for (uint32_t i = 0; ok && i < n; i += every) {
        book_song_t p;
        if (*of % 64 == 0) ok = tick(ctx);
        ++*of;
        if (book_get(b, i, &p)) w[m++] = (who_t){ p.file, i }; else ++*gone;
    }
    if (ok) qsort(w, m, sizeof *w, by_file);
    for (uint32_t from = 0; ok && from < m; from += k) {
        k = m - from < SOME ? m - from : SOME;
        if (!(ok = tick(ctx))) break;
        for (uint32_t i = 0; i < k; i++) { f[i] = w[from + i].file; yes[i] = false; }
        wanted(ctx, f, k, yes);
        for (uint32_t i = 0; i < k; i++) { const uint32_t at = w[from + i].i; if (!yes[i]) ++*gone; else if (stays) stays[at / 8] |= 1 << at % 8; }
    }
    free(w);
    free(f);
    free(yes);
    return ok;
}

#define A_FEW 1024                                           /* enough to see whether a quarter is gone */
void book_tidy(book_t *b, book_wanted_t wanted, bool (*tick)(void *ctx), void *ctx)
{
    uint32_t gone, all;
    book_song_t p;
    const uint32_t n = book_count(b);
    if (n >= 4 * A_FEW && (!look(b, n, n / A_FEW, &gone, &all, NULL, wanted, tick, ctx) || gone < all / 5)) return;
    uint8_t *stays = BIG(n / 8 + 1);
    if (!stays) return;
    memset(stays, 0, n / 8 + 1);
    if (!look(b, n, 1, &gone, &all, stays, wanted, tick, ctx) || gone <= KEEP || gone < all / 4 || !book_keep(b)) { free(stays); return; }
    uint8_t *d = BIG((size_t)b->most * b->size);
    bf_t *o = d ? bf_open(b->tmp, BF_CREATE) : NULL;
    bool ok = o && bf_write(o, &b->magic, 4) == 4;
    const uint32_t kind = LIST;                              /* the short ones at the same time: going through the new file for them takes long */
    uint32_t at = 4;
    bf_t *l = ok ? bf_open(b->list_tmp, BF_CREATE) : NULL;
    ok = l && bf_write(l, &kind, 4) == 4;
    for (uint32_t i = 0; ok && i < n; i++) {
        if (!(stays[i / 8] >> i % 8 & 1) || !book_get(b, i, &p) || (p.n && !book_read(b, i, 0, p.n, d, true))) continue;
        head_t h = { .mark = SONG, .ms = p.ms, .file = p.file, .n = p.n, .sum = fnv(FNV, d, (size_t)p.n * b->size) };
        h.check = check(&h);
        ok = tick(ctx) && bf_write(o, &h, sizeof h) == sizeof h && bf_write(o, d, (size_t)p.n * b->size) == (size_t)p.n * b->size;
        const row_t r = row_of(&h, at + (uint32_t)sizeof h);
        ok = ok && bf_write(l, &r, sizeof r) == sizeof r;
        at = r.at + r.n * b->size;
    }
    if (l && bf_close(l)) ok = false;
    free(d);
    free(stays);
    if (o) {
        if (bf_sync(o)) ok = false;
        if (bf_close(o)) ok = false;
    }
    lock(b);
    if (ok && b->open && b->n == n && !b->fresh_n) {
        if (b->f) bf_close(b->f);
        b->f = NULL;
        if (b->l) bf_close(b->l);
        b->l = NULL;
        remove(b->list);                                     /* of the old one */
        remove(b->path);
        rename(b->tmp, b->path);
        rename(b->list_tmp, b->list);
        open_it(b);
    } else { remove(b->tmp); remove(b->list_tmp); }
    unlock(b);
}
