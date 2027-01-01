#include "streamdb/flow.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#define ALLOC(n) heap_caps_malloc_prefer(n, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_DEFAULT)
/* what a card reads into: at the beginning of a cache line, or its driver takes it through a small buffer of its own */
static void *alloc_read(size_t n)
{
    void *p = heap_caps_aligned_alloc(128, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : heap_caps_aligned_alloc(128, n, MALLOC_CAP_DEFAULT);        /* a chip without PSRAM */
}
#define ALLOC_READ(n) alloc_read(n)
#else
#define ALLOC(n) malloc(n)
#define ALLOC_READ(n) malloc(n)
#endif

#define MAGIC   0x31544454u                 /* "TDT1" */
#define BUFFER  4096
#define END     0xFFFF                      /* in place of a length: the table ends here */
#define PATH    300
#define RUNS    (FLOW_FILES - 3)            /* that are merged at once: beside them are the new one, what the rows come from and where they go */

typedef struct { uint64_t key; uint32_t n, at; uint16_t len; } __attribute__((packed)) disk_t;
typedef struct { uint32_t magic, head; } top_t;
typedef struct { uint16_t end; uint32_t rows, check; } __attribute__((packed)) tail_t;
typedef struct { flow_row_t r; char text[FLOW_TEXT]; } held_t;        /* a row that stays while others are drawn */

struct flow {
    bool  (*next)(flow_t *f, flow_row_t *r);
    void  (*end)(flow_t *f);
    flow_t *in[RUNS];
    int     ins;
    bool    bad, over;
    void   *own;
};

/* ---- rows ---------------------------------------------------------------------------------------- */
uint64_t flow_key(const char *text, size_t len)
{
    uint64_t h = 14695981039346656037u;
    for (size_t i = 0; i < len; i++) h = (h ^ (uint8_t)text[i]) * 1099511628211u;
    return h;
}

static int same_text(const flow_row_t *a, const flow_row_t *b)         /* 0: yes; else which comes first */
{
    if (a->key != b->key) return a->key < b->key ? -1 : 1;
    const int c = memcmp(a->text, b->text, a->len < b->len ? a->len : b->len);
    return c ? c : (int)a->len - (int)b->len;
}

int flow_order(const flow_row_t *a, const flow_row_t *b)
{
    const int c = same_text(a, b);
    return c ? c : a->at < b->at ? -1 : a->at > b->at;
}

uint64_t flow_text_key(const char *text, size_t len)
{
    uint64_t k = 0;
    for (size_t i = 0; i < 8; i++) k = k << 8 | (i < len ? (uint8_t)text[i] : 0);
    return k;
}

void flow_new(flow_new_t *to, uint64_t key, uint32_t n, uint32_t at)
{
    to->r = (flow_row_t){ key, n, at, 0, to->text };
    to->full = false;
}

static void put(flow_new_t *to, const void *p, size_t n)
{
    if (to->full || n > (size_t)FLOW_TEXT - to->r.len) { to->full = true; return; }
    memcpy(to->text + to->r.len, p, n);
    to->r.len += (uint16_t)n;
}

void flow_add_text(flow_new_t *to, const char *s) { put(to, s, strlen(s) + 1); }

/* how many bytes, then these, the largest first */
void flow_add_num(flow_new_t *to, uint64_t v)
{
    uint8_t b[9];
    int n = 0;
    while (n < 8 && v >> (8 * n)) n++;
    b[0] = (uint8_t)n;
    for (int i = 0; i < n; i++) b[1 + i] = (uint8_t)(v >> (8 * (n - 1 - i)));
    put(to, b, (size_t)n + 1);
}

void flow_by_text(flow_new_t *to) { to->r.key = flow_text_key(to->text, to->r.len); }

flow_cols_t flow_cols(const flow_row_t *r) { return (flow_cols_t){ r->text, r->text + r->len, false }; }

const char *flow_text(flow_cols_t *c)
{
    const char *s = c->p, *z = s < c->end ? memchr(s, 0, (size_t)(c->end - s)) : NULL;
    if (!z) { c->bad = true; c->p = c->end; return ""; }
    c->p = z + 1;
    return s;
}

uint64_t flow_num(flow_cols_t *c)
{
    const int n = c->p < c->end ? (uint8_t)*c->p : 9;
    if (n > 8 || c->end - c->p < n + 1) { c->bad = true; c->p = c->end; return 0; }
    uint64_t v = 0;
    for (int i = 1; i <= n; i++) v = v << 8 | (uint8_t)c->p[i];
    c->p += n + 1;
    return v;
}

static void hold(held_t *h, const flow_row_t *r)
{
    h->r = *r;
    memcpy(h->text, r->text, r->len);
    h->r.text = h->text;
}

static void add(flow_row_t *to, const flow_row_t *r)
{
    to->n += r->n - (r->at > 1 && r->at == to->at && r->n);
    if (r->at > to->at) to->at = r->at;
}

/* ---- steps --------------------------------------------------------------------------------------- */
static flow_t *step(bool (*next)(flow_t *, flow_row_t *), void (*end)(flow_t *), size_t own, flow_t *a, flow_t *b, int ins)
{
    flow_t *f = (ins < 1 || a) && (ins < 2 || b) ? calloc(1, sizeof *f) : NULL;
    if (f && own && !(f->own = ALLOC(own))) { free(f); f = NULL; }
    if (!f) { flow_free(a); flow_free(b); return NULL; }
    if (own) memset(f->own, 0, own);
    f->next = next;
    f->end = end;
    f->in[0] = a;
    f->in[1] = b;
    f->ins = ins;
    return f;
}

bool flow_next(flow_t *f, flow_row_t *r)
{
    if (f->over || f->bad) return false;
    if (f->next(f, r)) return true;
    f->over = true;
    return false;
}

bool flow_ok(const flow_t *f)
{
    if (!f || f->bad) return false;
    for (int i = 0; i < f->ins; i++) if (!flow_ok(f->in[i])) return false;
    return true;
}

void flow_free(flow_t *f)
{
    if (!f) return;
    for (int i = 0; i < f->ins; i++) flow_free(f->in[i]);
    if (f->end) f->end(f);
    free(f->own);
    free(f);
}

/* ---- a table --------------------------------------------------------------------------------------- */
#ifdef __ARM_FEATURE_CRC32
#include <arm_acle.h>
static uint32_t check(uint32_t c, const void *p, size_t n)             /* CRC-32: a Mac and a phone have an instruction for it */
{
    const uint8_t *b = p;
    for (; n >= 8; b += 8, n -= 8) { uint64_t v; memcpy(&v, b, 8); c = __crc32d(c, v); }
    while (n--) c = __crc32b(c, *b++);
    return c;
}
#else
static uint32_t check(uint32_t c, const void *p, size_t n)             /* CRC-32, four bits at a time */
{
    static const uint32_t t[16] = { 0, 0x1DB71064, 0x3B6E20C8, 0x26D930AC, 0x76DC4190, 0x6B6B51F4, 0x4DB26158, 0x5005713C,
                                    0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C, 0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C };
    for (const uint8_t *b = p; n--; b++) { c ^= *b; c = c >> 4 ^ t[c & 15]; c = c >> 4 ^ t[c & 15]; }
    return c;
}
#endif

/* buf: the piece of the file that is in the memory, of `room` bytes; `have` of them are there, and the next one is at `at` */
typedef struct { FILE *f; char *buf; size_t room, at, have; bool scratch; uint32_t rows, sum; char path[PATH], text[FLOW_TEXT]; } table_t;

/* The next n bytes: where they lie, or in out if they are in two pieces. NULL: there aren't so many */
static const char *take(table_t *t, size_t n, void *out)
{
    if (t->have - t->at >= n) { t->at += n; return t->buf + t->at - n; }
    for (size_t got = 0; got < n;) {
        if (t->at == t->have) {
            t->at = 0;
            if (!(t->have = fread(t->buf, 1, t->room, t->f))) return NULL;
        }
        const size_t k = t->have - t->at < n - got ? t->have - t->at : n - got;
        memcpy((char *)out + got, t->buf + t->at, k);
        t->at += k;
        got += k;
    }
    return out;
}
static bool take_to(table_t *t, void *out, size_t n)
{
    const char *p = take(t, n, out);
    if (n && p && p != out) memcpy(out, p, n);               /* an empty text has no place to go */
    return p != NULL;
}

static bool table_next(flow_t *f, flow_row_t *r)
{
    table_t *t = f->own;
    disk_t d;
    uint16_t len;
    if (!take_to(t, &len, 2)) goto bad;                                /* the length comes first */
    if (len == END) {
        tail_t e;
        if (!take_to(t, (char *)&e + 2, sizeof e - 2) || e.rows != t->rows || e.check != t->sum) goto bad;
        fclose(t->f);                                                  /* a sort behind it may go on for long, and wants files of its own */
        t->f = NULL;
        return false;
    }
    const char *text;
    if (len > FLOW_TEXT || !take_to(t, &d, sizeof d - 2) || !(text = take(t, len, t->text))) goto bad;
    d.len = len;
    t->sum = check(check(t->sum, &d, sizeof d), text, len);
    t->rows++;
    *r = (flow_row_t){ d.key, d.n, d.at, len, text };
    return true;
bad:
    f->bad = true;
    return false;
}

static void table_end(flow_t *f)
{
    table_t *t = f->own;
    if (t->f) fclose(t->f);
    if (t->scratch) remove(t->path);
    free(t->buf);
}

static FILE *table_open(const char *path);

flow_t *flow_table(const char *path, void *head, size_t head_len) { return flow_read(path, head, head_len, BUFFER); }
flow_t *flow_read(const char *path, void *head, size_t head_len, size_t room)
{
    flow_t *f = step(table_next, table_end, sizeof(table_t), NULL, NULL, 0);
    if (!f) return NULL;
    table_t *t = f->own;
    top_t top;
    snprintf(t->path, sizeof t->path, "%s", path);
    if ((t->f = table_open(path))) setvbuf(t->f, NULL, _IONBF, 0);     /* a piece is read at once, into its place */
    if (!(t->buf = ALLOC_READ(t->room = room)) && room > BUFFER) t->buf = ALLOC_READ(t->room = BUFFER);
    if (!t->f || !t->buf || !take_to(t, &top, sizeof top) || top.magic != MAGIC || top.head != head_len || !take_to(t, head, head_len)) { flow_free(f); return NULL; }
    t->sum = check(check(~0u, &top, sizeof top), head, head_len);
    return f;
}

/* The index comes after the end of the table, where flow_table doesn't look: a mark at every 32nd row. When there are too many, every
 * other one goes, and from then on they are twice as far apart. A mark has the checksum up to there, so a piece can be checked alone. */
#define MARKS  1024
#define APART  32
#define INDEX  0x31584454u                  /* "TDX1" */
typedef struct { uint64_t key; uint32_t at, sum; } mark_t;
typedef struct { uint32_t marks, apart, rows, end, sum, check, magic; } foot_t;     /* end: where the rows end */
#define GRID   0x31474454u                  /* "TDG1" */

/* A table to read. flow_done takes the old one away before the new one gets its name, since FAT can't do both at once. If the power went
 * between the two, the new one is whole and still has its other name: it gets its name now. One that isn't whole is left alone. */
static FILE *table_open(const char *path)
{
    FILE *f = fopen(path, "rb");
    char tmp[PATH + 4];
    if (f || (size_t)snprintf(tmp, sizeof tmp, "%s.tmp", path) >= sizeof tmp || !(f = fopen(tmp, "rb"))) return f;
    uint32_t last = 0;
    uint16_t end = 0;
    const bool whole = !fseek(f, -(long)sizeof last, SEEK_END) && fread(&last, 1, sizeof last, f) == sizeof last &&
                       (last == INDEX || last == GRID || (!fseek(f, -(long)sizeof(tail_t), SEEK_END) && fread(&end, 1, sizeof end, f) == sizeof end && end == END));
    fclose(f);
    return whole && rename(tmp, path) == 0 ? fopen(path, "rb") : NULL;
}

struct flow_out { FILE *f; bool ok, passing; uint32_t rows, sum, at, apart; int n; mark_t *marks; char path[PATH], tmp[PATH + 4]; };

flow_out_t *flow_out_list(const char *path, const void *head, size_t head_len)
{
    mark_t *m = ALLOC(MARKS * sizeof *m);
    flow_out_t *o = m ? flow_out(path, head, head_len) : NULL;
    if (o) o->marks = m; else free(m);
    return o;
}

flow_out_t *flow_out(const char *path, const void *head, size_t head_len)
{
    flow_out_t *o = calloc(1, sizeof *o);
    if (!o) return NULL;
    const top_t top = { MAGIC, (uint32_t)head_len };
    o->ok = (size_t)snprintf(o->path, sizeof o->path, "%s", path) < sizeof o->path;
    snprintf(o->tmp, sizeof o->tmp, "%s.tmp", o->path);
    if (!o->ok || !(o->f = fopen(o->tmp, "wb"))) { free(o); return NULL; }
    setvbuf(o->f, NULL, _IOFBF, BUFFER);
    o->ok = fwrite(&top, 1, sizeof top, o->f) == sizeof top && fwrite(head, 1, head_len, o->f) == head_len;
    o->sum = check(check(~0u, &top, sizeof top), head, head_len);
    o->at = (uint32_t)(sizeof top + head_len);
    o->apart = APART;
    return o;
}

bool flow_put(void *out, const flow_row_t *r)
{
    flow_out_t *o = out;
    const disk_t d = { r->key, r->n, r->at, r->len };
    if (o->marks && o->rows % o->apart == 0) {
        if (o->n == MARKS) {
            for (int i = 0; i < MARKS / 2; i++) o->marks[i] = o->marks[2 * i];
            o->n = MARKS / 2;
            o->apart *= 2;
        }
        o->marks[o->n++] = (mark_t){ r->key, o->at, o->sum };
    }
    o->at += (uint32_t)sizeof d + r->len;
    o->ok = o->ok && r->len <= FLOW_TEXT && fwrite(&d.len, 1, 2, o->f) == 2 && fwrite(&d, 1, sizeof d - 2, o->f) == sizeof d - 2 &&
            fwrite(r->text, 1, r->len, o->f) == r->len;
    o->sum = check(check(o->sum, &d, sizeof d), r->text, r->len);
    o->rows++;
    return o->ok;
}

/* The new file takes the place of the old one, if all of it is on the card */
static bool replace(FILE *f, bool ok, const char *tmp, const char *path, bool passing)
{
    ok = ok && fflush(f) == 0 && (passing || fsync(fileno(f)) == 0);
    ok = fclose(f) == 0 && ok;
    if (ok) { remove(path); ok = rename(tmp, path) == 0; }             /* FAT doesn't rename over a file */
    if (!ok) remove(tmp);
    return ok;
}

bool flow_done(flow_out_t *o, bool keep)
{
    if (!o) return false;
    const tail_t e = { END, o->rows, o->sum };
    bool ok = keep && o->ok && fwrite(&e, 1, sizeof e, o->f) == sizeof e;
    if (ok && o->marks) {
        const size_t n = (size_t)o->n * sizeof(mark_t);
        foot_t t = { (uint32_t)o->n, o->apart, o->rows, o->at, o->sum, 0, INDEX };
        t.check = check(check(~0u, o->marks, n), &t, offsetof(foot_t, check));
        ok = fwrite(o->marks, 1, n, o->f) == n && fwrite(&t, 1, sizeof t, o->f) == sizeof t;
    }
    ok = replace(o->f, ok, o->tmp, o->path, o->passing);
    free(o->marks);
    free(o);
    return ok;
}

/* ---- a table by numbers --------------------------------------------------------------------------------- */
struct flow_list {
    FILE    *f;
    foot_t   t;
    mark_t  *marks;                         /* one more than there are: the end */
    char    *piece[2];
    int32_t  has[2];                        /* which one is in there; -1: none */
    int      last;
    uint32_t row[2], off[2];                /* in it: where the row after the one that was asked for last is, so that one after another costs nothing */
    bool     bad;                           /* a piece wasn't what it was when it was written */
    char     path[PATH];
};

static bool file(flow_list_t *l) { return l->f || (l->f = table_open(l->path)); }

flow_list_t *flow_list(const char *path)
{
    flow_list_t *l = calloc(1, sizeof *l);
    if (!l) return NULL;
    foot_t *t = &l->t;
    l->has[0] = l->has[1] = -1;
    if ((size_t)snprintf(l->path, sizeof l->path, "%s", path) >= sizeof l->path || !file(l)) goto no;
    if (fseek(l->f, -(long)sizeof *t, SEEK_END) || fread(t, 1, sizeof *t, l->f) != sizeof *t || t->magic != INDEX || t->marks > MARKS || !t->apart ||
        t->marks != (t->rows + (uint64_t)t->apart - 1) / t->apart) goto no;
    const size_t n = t->marks * sizeof(mark_t);
    if (!(l->marks = ALLOC(n + sizeof(mark_t))) || fseek(l->f, -(long)(sizeof *t + n), SEEK_END) || fread(l->marks, 1, n, l->f) != n ||
        check(check(~0u, l->marks, n), t, offsetof(foot_t, check)) != t->check) goto no;
    l->marks[t->marks] = (mark_t){ 0, t->end, t->sum };
    size_t most = 1;
    for (uint32_t i = 0; i < t->marks; i++) {
        if (l->marks[i + 1].at <= l->marks[i].at) goto no;
        const size_t k = l->marks[i + 1].at - l->marks[i].at;
        if (k > most) most = k;
    }
    for (int i = 0; i < 2; i++) if (!(l->piece[i] = ALLOC(most))) goto no;
    return l;
no:
    flow_list_free(l);
    return NULL;
}

uint32_t flow_list_rows(const flow_list_t *l) { return l->t.rows; }
bool flow_list_bad(const flow_list_t *l) { return l->bad; }

/* the row at p, and where the next one is; NULL: there isn't a whole one */
static const char *row_at(const char *p, const char *end, flow_row_t *r, disk_t *d)
{
    if (end - p < (ptrdiff_t)sizeof *d) return NULL;
    memcpy(&d->len, p, 2);
    memcpy(d, p + 2, sizeof *d - 2);
    p += sizeof *d;
    if (d->len > FLOW_TEXT || end - p < d->len) return NULL;
    *r = (flow_row_t){ d->key, d->n, d->at, d->len, p };
    return p + d->len;
}

static const char *piece(flow_list_t *l, uint32_t i)
{
    for (int k = 0; k < 2; k++) if (l->has[k] == (int32_t)i) { l->last = k; return l->piece[k]; }
    const int k = !l->last;
    char *b = l->piece[k];
    const size_t n = l->marks[i + 1].at - l->marks[i].at;
    l->has[k] = -1;
    if (!file(l)) return NULL;
    if (fseek(l->f, (long)l->marks[i].at, SEEK_SET) || fread(b, 1, n, l->f) != n) { l->bad |= !ferror(l->f); return NULL; }     /* a card that is gone isn't damage */
    const uint32_t rows = i + 1 < l->t.marks ? l->t.apart : l->t.rows - i * l->t.apart;
    uint32_t sum = l->marks[i].sum;
    const char *p = b;
    for (uint32_t r = 0; r < rows; r++) {
        flow_row_t row;
        disk_t d;
        if (!(p = row_at(p, b + n, &row, &d))) { l->bad = true; return NULL; }
        sum = check(check(sum, &d, sizeof d), row.text, row.len);
    }
    if (p != b + n || sum != l->marks[i + 1].sum) { l->bad = true; return NULL; }
    l->has[k] = (int32_t)i;
    l->last = k;
    l->row[k] = l->off[k] = 0;
    return b;
}

bool flow_list_at(flow_list_t *l, uint32_t i, flow_row_t *r)
{
    if (i >= l->t.rows) return false;
    const uint32_t m = i / l->t.apart;
    const char *b = piece(l, m), *end = b ? b + (l->marks[m + 1].at - l->marks[m].at) : NULL, *p = b;
    if (!b) return false;
    const int at = l->last;
    const uint32_t want = i % l->t.apart;
    uint32_t k = 0;
    disk_t d;
    if (l->row[at] <= want) { k = l->row[at]; p += l->off[at]; }
    for (; p && k <= want; k++) p = row_at(p, end, r, &d);
    if (!p) return false;
    l->row[at] = k;
    l->off[at] = (uint32_t)(p - b);
    return true;
}

bool flow_list_find(flow_list_t *l, uint64_t key, const char *text, size_t len, uint32_t *at)
{
    const flow_row_t want = { .key = key, .len = (uint16_t)len, .text = text };
    flow_row_t r;
    uint32_t lo = 0, hi = l->t.marks;                                  /* pieces: those before lo begin before it, those from hi on don't */
    while (lo < hi) {
        const uint32_t m = lo + (hi - lo) / 2;
        bool before = l->marks[m].key < key;
        if (l->marks[m].key == key) {
            if (!flow_list_at(l, m * l->t.apart, &r)) return false;
            before = same_text(&r, &want) < 0;
        }
        if (before) lo = m + 1; else hi = m;
    }
    uint32_t i = lo ? (lo - 1) * l->t.apart : 0;
    const uint32_t end = lo < l->t.marks ? lo * l->t.apart : l->t.rows;
    for (; i < end; i++) {
        if (!flow_list_at(l, i, &r)) return false;
        if (same_text(&r, &want) >= 0) break;
    }
    *at = i;
    return true;
}

void flow_list_rest(flow_list_t *l) { if (l && l->f) { fclose(l->f); l->f = NULL; } }

void flow_list_free(flow_list_t *l)
{
    if (!l) return;
    flow_list_rest(l);
    free(l->piece[0]);
    free(l->piece[1]);
    free(l->marks);
    free(l);
}

/* ---- a grid -------------------------------------------------------------------------------------------------
 * After the head: blocks of `deep` rows. In a block one column stands after the other, each with its checksum, so what is asked of a column
 * is one read from each block. The last block has the rows that are left. Then grid_t */
typedef struct { uint32_t rows, cols, deep, from, check, magic; } grid_t;           /* from: where the blocks begin */
struct flow_grid_out { FILE *f; bool ok; grid_t t; uint32_t n; uint8_t *mem; char path[PATH], tmp[PATH + 4]; };
struct flow_grid { FILE *f; grid_t t; uint8_t *mem; uint32_t has; char path[PATH]; };          /* has: which piece is in mem, from 1 */

flow_grid_out_t *flow_grid_out(const char *path, const void *head, size_t head_len, uint32_t cols, size_t room)
{
    flow_grid_out_t *o = calloc(1, sizeof *o);
    if (!o) return NULL;
    const top_t top = { GRID, (uint32_t)head_len };
    uint32_t piece = 4096;                                             /* with its checksum */
    while (piece >= 64 && (uint64_t)piece * cols > room) piece /= 2;
    o->t = (grid_t){ .cols = cols, .deep = piece - 4, .from = (uint32_t)(sizeof top + head_len), .magic = GRID };
    if (!cols || piece < 64 || (size_t)snprintf(o->path, sizeof o->path, "%s", path) >= sizeof o->path || !(o->mem = ALLOC((size_t)piece * cols))) goto no;
    snprintf(o->tmp, sizeof o->tmp, "%s.tmp", o->path);
    if (!(o->f = fopen(o->tmp, "wb"))) goto no;
    o->ok = fwrite(&top, 1, sizeof top, o->f) == sizeof top && fwrite(head, 1, head_len, o->f) == head_len;
    return o;
no:
    free(o->mem);
    free(o);
    return NULL;
}

static bool block(flow_grid_out_t *o)
{
    for (uint32_t c = 0; o->ok && c < o->t.cols; c++) {
        uint8_t *p = o->mem + (size_t)c * (o->t.deep + 4);
        const uint32_t sum = check(~c, p, o->n);                       /* a column that stands in another's place doesn't fit either */
        memcpy(p + o->n, &sum, sizeof sum);
        o->ok = fwrite(p, 1, o->n + sizeof sum, o->f) == o->n + sizeof sum;
    }
    o->n = 0;
    return o->ok;
}

bool flow_grid_put(flow_grid_out_t *o, const uint8_t *row)
{
    for (uint32_t c = 0; c < o->t.cols; c++) o->mem[(size_t)c * (o->t.deep + 4) + o->n] = row[c];
    o->t.rows++;
    return ++o->n < o->t.deep ? o->ok : block(o);
}

bool flow_grid_done(flow_grid_out_t *o, bool keep)
{
    if (!o) return false;
    bool ok = keep && o->ok && (!o->n || block(o));
    o->t.check = check(~0u, &o->t, offsetof(grid_t, check));
    ok = replace(o->f, ok && fwrite(&o->t, 1, sizeof o->t, o->f) == sizeof o->t, o->tmp, o->path, false);
    free(o->mem);
    free(o);
    return ok;
}

static bool grid_file(flow_grid_t *g)
{
    if (!g->f && (g->f = table_open(g->path))) setvbuf(g->f, NULL, _IONBF, 0);       /* a piece is read at once, into its place */
    return g->f != NULL;
}

flow_grid_t *flow_grid(const char *path, void *head, size_t head_len)
{
    flow_grid_t *g = calloc(1, sizeof *g);
    if (!g) return NULL;
    grid_t *t = &g->t;
    top_t top;
    if ((size_t)snprintf(g->path, sizeof g->path, "%s", path) >= sizeof g->path || !grid_file(g)) goto no;
    if (fread(&top, 1, sizeof top, g->f) != sizeof top || top.magic != GRID || top.head != head_len || fread(head, 1, head_len, g->f) != head_len) goto no;
    if (fseek(g->f, -(long)sizeof *t, SEEK_END) || fread(t, 1, sizeof *t, g->f) != sizeof *t || t->magic != GRID ||
        t->check != check(~0u, t, offsetof(grid_t, check)) || !t->deep || !t->cols || t->from != sizeof top + head_len) goto no;
    const uint32_t blocks = (t->rows + t->deep - 1) / t->deep;         /* is it as long as it says? */
    if ((uint64_t)ftell(g->f) != t->from + ((uint64_t)t->rows + 4 * (uint64_t)blocks) * t->cols + sizeof *t || !(g->mem = ALLOC(t->deep + 4))) goto no;
    return g;
no:
    flow_grid_free(g);
    return NULL;
}

uint32_t flow_grid_rows(const flow_grid_t *g) { return g->t.rows; }
uint32_t flow_grid_cols(const flow_grid_t *g) { return g->t.cols; }

/* a column's part of a block */
static const uint8_t *grid_piece(flow_grid_t *g, uint32_t b, uint32_t col, uint32_t rows)
{
    const uint32_t which = b * g->t.cols + col + 1;
    if (g->has == which) return g->mem;
    g->has = 0;
    const uint64_t at = g->t.from + (uint64_t)b * g->t.cols * (g->t.deep + 4) + (uint64_t)col * (rows + 4);
    uint32_t sum;
    if (!grid_file(g) || fseek(g->f, (long)at, SEEK_SET) || fread(g->mem, 1, rows + 4, g->f) != rows + 4) return NULL;
    memcpy(&sum, g->mem + rows, sizeof sum);
    if (sum != check(~col, g->mem, rows)) return NULL;
    g->has = which;
    return g->mem;
}

static uint32_t rows_in(const flow_grid_t *g, uint32_t b) { const uint32_t left = g->t.rows - b * g->t.deep; return left < g->t.deep ? left : g->t.deep; }

bool flow_grid_read(flow_grid_t *g, uint32_t col, uint32_t from, uint32_t n, uint8_t *out)
{
    if (col >= g->t.cols || from > g->t.rows || n > g->t.rows - from) return false;
    while (n) {
        const uint32_t b = from / g->t.deep, at = from % g->t.deep, all = rows_in(g, b), k = n < all - at ? n : all - at;
        const uint8_t *p = grid_piece(g, b, col, all);
        if (!p) return false;
        memcpy(out, p + at, k);
        out += k; from += k; n -= k;
    }
    return true;
}

bool flow_grid_pick(flow_grid_t *g, uint32_t col, uint8_t least, uint8_t *set, bool keep, uint32_t *n)
{
    *n = 0;
    if (col >= g->t.cols) return false;
    for (uint32_t b = 0, row = 0; row < g->t.rows; b++) {
        const uint32_t all = rows_in(g, b), end = row + all;
        const uint8_t *p = NULL;
        for (uint32_t r = row; r < end; ) {
            if (r % 8 == 0 && !set[r / 8]) { r += 8; continue; }       /* what isn't in the set isn't looked at, or even read */
            if (set[r / 8] >> r % 8 & 1) {
                if (!p && !(p = grid_piece(g, b, col, all))) return false;
                if (p[r - row] >= least) ++*n; else if (keep) set[r / 8] &= (uint8_t)~(1 << r % 8);
            }
            r++;
        }
        row = end;
    }
    return true;
}

void flow_grid_rest(flow_grid_t *g) { if (g && g->f) { fclose(g->f); g->f = NULL; } }

void flow_grid_free(flow_grid_t *g)
{
    if (!g) return;
    flow_grid_rest(g);
    free(g->mem);
    free(g);
}

/* ---- a big grid and a small one beside it ------------------------------------------------------------- */
#define THING 12                            /* columns before yours: the key, and what the row was made of */
typedef struct { uint32_t kind, version, made; } pair_head_t;          /* made: which big one a small one belongs to */
struct flow_pair { flow_grid_t *big, *small; uint32_t nb, ns, made; };

static flow_grid_t *pair_grid(const char *path, uint32_t kind, uint32_t version, uint32_t cols, pair_head_t *h)
{
    flow_grid_t *g = flow_grid(path, h, sizeof *h);
    if (g && h->kind == kind && h->version == version && flow_grid_cols(g) == cols + THING) return g;
    flow_grid_free(g);
    return NULL;
}

/* the things of a grid, in its order, into t */
static bool pair_things(flow_grid_t *g, uint32_t n, flow_thing_t *t)
{
    uint8_t *col = ALLOC(n + 1);
    bool ok = col != NULL;
    if (ok && n) memset(t, 0, n * sizeof *t);
    for (uint32_t c = 0; ok && n && c < THING; c++) {
        ok = flow_grid_read(g, c, 0, n, col);
        for (uint32_t i = 0; ok && i < n; i++) {
            if (c < 8) t[i].key |= (uint64_t)col[i] << 8 * c;
            else t[i].of |= (uint32_t)col[i] << 8 * (c - 8);
        }
    }
    free(col);
    return ok;
}
static int by_thing(const void *a, const void *b) { const uint64_t x = ((const flow_thing_t *)a)->key, y = ((const flow_thing_t *)b)->key; return x < y ? -1 : x > y; }
static const flow_thing_t *thing_of(const flow_thing_t *t, uint32_t n, uint64_t key)
{
    const flow_thing_t k = { .key = key };
    return t && n ? bsearch(&k, t, n, sizeof *t, by_thing) : NULL;
}

flow_pair_t *flow_pair(const char *big, const char *small, uint32_t kind, uint32_t version, uint32_t cols)
{
    pair_head_t h, hs;
    flow_pair_t *p = calloc(1, sizeof *p);
    if (!p || !(p->big = pair_grid(big, kind, version, cols, &h))) { free(p); return NULL; }
    p->small = pair_grid(small, kind, version, cols, &hs);
    if (p->small && hs.made != h.made) { flow_grid_free(p->small); p->small = NULL; }
    p->nb = flow_grid_rows(p->big);
    p->ns = p->small ? flow_grid_rows(p->small) : 0;
    p->made = h.made;
    return p;
}
uint32_t flow_pair_rows(const flow_pair_t *p) { return p->nb + p->ns; }
uint32_t flow_pair_made(const flow_pair_t *p) { return p->made; }
void flow_pair_free(flow_pair_t *p) { if (p) { flow_grid_free(p->big); flow_grid_free(p->small); free(p); } }

bool flow_pair_things(flow_pair_t *p, flow_thing_t *out, uint8_t *old)
{
    if (!pair_things(p->big, p->nb, out) || (p->ns && !pair_things(p->small, p->ns, out + p->nb))) return false;
    if (!old) return true;
    memset(old, 0, (p->nb + p->ns + 7) / 8);
    if (!p->ns) return true;
    flow_thing_t *few = ALLOC(p->ns * sizeof *few);
    if (!few) return false;
    memcpy(few, out + p->nb, p->ns * sizeof *few);
    qsort(few, p->ns, sizeof *few, by_thing);
    for (uint32_t i = 0; i < p->nb; i++) if (thing_of(few, p->ns, out[i].key)) old[i / 8] |= (uint8_t)(1 << i % 8);
    free(few);
    return true;
}

bool flow_pair_read(flow_pair_t *p, uint32_t col, uint8_t *out)
{
    if (col + THING >= flow_grid_cols(p->big)) return false;
    return (!p->nb || flow_grid_read(p->big, col + THING, 0, p->nb, out)) && (!p->ns || flow_grid_read(p->small, col + THING, 0, p->ns, out + p->nb));
}

bool flow_pair_pick(flow_pair_t *p, uint32_t col, uint8_t least, uint8_t *set, bool keep, uint32_t *n)
{
    if (!flow_grid_pick(p->big, col + THING, least, set, keep, n)) return false;
    if (!p->ns) return true;
    uint8_t *v = ALLOC(p->ns);                                         /* the small one's rows don't begin at a whole byte of the set */
    const bool ok = v && flow_grid_read(p->small, col + THING, 0, p->ns, v);
    for (uint32_t i = 0, r = p->nb; ok && i < p->ns; i++, r++) {
        if (!(set[r / 8] >> r % 8 & 1)) continue;
        if (v[i] >= least) ++*n; else if (keep) set[r / 8] &= (uint8_t)~(1 << r % 8);
    }
    free(v);
    return ok;
}

static flow_grid_out_t *pair_out(const char *path, const pair_head_t *h, uint32_t cols)
{
    static const size_t EACH[] = { 4096, 1024, 256 };                  /* a column, with less and less memory */
    flow_grid_out_t *o = NULL;
    for (size_t i = 0; !o && i < sizeof EACH / sizeof *EACH; i++) o = flow_grid_out(path, h, sizeof *h, cols + THING, EACH[i] * (cols + THING));
    return o;
}
static bool pair_put(flow_grid_out_t *o, const flow_pair_of_t *of, const flow_thing_t *t, uint8_t *row)
{
    for (int i = 0; i < 8; i++) row[i] = (uint8_t)(t->key >> 8 * i);
    for (int i = 0; i < 4; i++) row[8 + i] = (uint8_t)(t->of >> 8 * i);
    return of->row(of->arg, t, row + THING) && flow_grid_put(o, row);
}
static bool pair_done(flow_grid_out_t *o, bool ok, const flow_pair_of_t *of, int *written)
{
    if (of->hold) of->hold(of->arg, true);
    ok = flow_grid_done(o, ok) && ok;
    if (ok) ++*written;
    if (of->hold) of->hold(of->arg, false);
    return ok;
}

bool flow_pair_update(const char *big, const char *small, uint32_t kind, uint32_t version, uint32_t cols, uint32_t least,
                      const flow_pair_of_t *of, uint32_t *rows, int *written)
{
    pair_head_t h = { 0 }, hs = { 0 };
    *written = 0;
    flow_grid_t *g = pair_grid(big, kind, version, cols, &h), *s = g ? pair_grid(small, kind, version, cols, &hs) : NULL;
    if (s && hs.made != h.made) { flow_grid_free(s); s = NULL; }
    const uint32_t nb = g ? flow_grid_rows(g) : 0, ns = s ? flow_grid_rows(s) : 0;
    flow_thing_t *all = ALLOC((nb + ns + 1) * sizeof *all), *few = all ? all + nb : NULL, t;
    uint8_t *row = ALLOC(cols + THING);
    bool ok = all && row, has = g != NULL, side = s != NULL;
    if (ok && g && !pair_things(g, nb, all)) has = side = false;       /* damaged: as if there were none */
    if (ok && side && !pair_things(s, ns, few)) side = false;
    flow_grid_free(g);
    flow_grid_free(s);
    if (ok && has) qsort(all, nb, sizeof *all, by_thing);
    if (ok && side) qsort(few, ns, sizeof *few, by_thing);
    #define IN_BIG(t)   (has && (q = thing_of(all, nb, (t).key)) && q->of == (t).of)
    #define IN_SMALL(t) (side && (q = thing_of(few, ns, (t).key)) && q->of == (t).of)
    #define NEWER(t)    (side && thing_of(few, ns, (t).key))
    const flow_thing_t *q;
    uint32_t n = 0, same = 0, fresh = 0;                               /* same: as in the big one. fresh: in neither, or made of something else now */
    int more = 0;
    for (bool first = true; ok && (more = of->next(of->arg, first, &t)) > 0; first = false, n++) {
        if (IN_BIG(t) && !NEWER(t)) same++;
        else if (!IN_SMALL(t)) fresh++;
    }
    const uint32_t most = nb / 8 > least ? nb / 8 : least, late = n - same, gone = nb > same ? nb - same : 0;
    if (!ok || more < 0) ok = false;
    else if (!has && !n) *rows = 0;
    else if (!has || late > most || gone > most) {                     /* all of it */
        const uint32_t now = (uint32_t)time(NULL);
        const pair_head_t nh = { kind, version, (has && h.made > now ? h.made : now) + 1 };
        flow_grid_out_t *o = pair_out(big, &nh, cols);
        uint32_t k = 0;
        ok = o != NULL;
        for (bool first = true; ok && (more = of->next(of->arg, first, &t)) > 0; first = false, k++) ok = pair_put(o, of, &t, row);
        if (o) ok = pair_done(o, ok && !more, of, written);
        if (ok) {
            remove(small);                                             /* it belongs to the one before; and wouldn't be taken */
            *rows = k;
        }
    } else {
        if (fresh) {
            flow_grid_out_t *o = pair_out(small, &h, cols);
            ok = o != NULL;
            for (bool first = true; ok && (more = of->next(of->arg, first, &t)) > 0; first = false)
                if (!IN_BIG(t) || NEWER(t)) ok = pair_put(o, of, &t, row);
            if (o) ok = pair_done(o, ok && !more, of, written);
        }
        if (ok) *rows = n;
    }
    free(all);
    free(row);
    return ok;
}

/* ---- changes -------------------------------------------------------------------------------------------- */
#define NOTE 0x5AA5
typedef struct { uint16_t magic; disk_t d; } __attribute__((packed)) note_t;
typedef struct { FILE *f; long at; char text[FLOW_TEXT]; } notes_t;

static bool note_put(FILE *f, const flow_row_t *r)
{
    const note_t t = { NOTE, { r->key, r->n, r->at, r->len } };
    const uint32_t c = check(check(~0u, &t, sizeof t), r->text, r->len);
    return r->len <= FLOW_TEXT && fwrite(&t, 1, sizeof t, f) == sizeof t && fwrite(r->text, 1, r->len, f) == r->len && fwrite(&c, 1, sizeof c, f) == sizeof c;
}
bool flow_note(const char *path, const flow_row_t *rows, int n)
{
    FILE *f = fopen(path, "ab");
    if (!f) return false;
    bool ok = true;
    for (int i = 0; ok && i < n; i++) ok = note_put(f, &rows[i]);
    ok = ok && fflush(f) == 0 && fsync(fileno(f)) == 0;
    return fclose(f) == 0 && ok;
}
bool flow_note_all(const char *path, flow_t *rows)
{
    FILE *f = rows ? fopen(path, "ab") : NULL;
    if (!f) { flow_free(rows); return false; }
    setvbuf(f, NULL, _IOFBF, BUFFER);
    bool ok = true;
    flow_row_t r;
    while (ok && flow_next(rows, &r)) ok = note_put(f, &r);
    ok = flow_ok(rows) && ok;
    flow_free(rows);
    ok = ok && fflush(f) == 0 && fsync(fileno(f)) == 0;
    return fclose(f) == 0 && ok;
}

static void notes_end(flow_t *f) { notes_t *o = f->own; if (o->f) fclose(o->f); }

static bool notes_next(flow_t *f, flow_row_t *r)
{
    notes_t *o = f->own;
    note_t t;
    uint32_t c;
    while (o->f && fread(&t, 1, sizeof t, o->f) == sizeof t) {
        if (t.magic == NOTE && t.d.len <= FLOW_TEXT && fread(o->text, 1, t.d.len, o->f) == t.d.len && fread(&c, 1, sizeof c, o->f) == sizeof c &&
            c == check(check(~0u, &t, sizeof t), o->text, t.d.len)) {
            o->at += (long)(sizeof t + t.d.len + sizeof c);
            *r = (flow_row_t){ t.d.key, t.d.n, t.d.at, t.d.len, o->text };
            return true;
        }
        if (ferror(o->f) || fseek(o->f, ++o->at, SEEK_SET)) break;     /* not a whole one: the next may begin anywhere after */
    }
    f->bad = o->f && ferror(o->f);
    notes_end(f);
    o->f = NULL;
    return false;
}

flow_t *flow_notes(const char *path)
{
    flow_t *f = step(notes_next, notes_end, sizeof(notes_t), NULL, NULL, 0);
    if (f) ((notes_t *)f->own)->f = fopen(path, "rb");
    return f;
}

static int by_key_at(const void *a, const void *b)
{
    const flow_noted_t *x = a, *y = b;
    return x->key != y->key ? (x->key < y->key ? -1 : 1) : x->at < y->at ? -1 : x->at > y->at;
}
static int by_key(const void *a, const void *b) { const flow_noted_t *x = a, *y = b; return x->key < y->key ? -1 : x->key > y->key; }

bool flow_noted(const char *notes, flow_noted_t **list, uint32_t *n)
{
    flow_noted_t *l = NULL;
    uint32_t k = 0, cap = 0;
    flow_row_t r;
    flow_t *f = flow_notes(notes);
    bool ok = f != NULL;
    while (ok && flow_next(f, &r)) {
        if (k == cap) {
            flow_noted_t *more = ALLOC((cap = cap ? cap * 2 : 256) * sizeof *more);
            if (!more) { ok = false; break; }
            if (k) memcpy(more, l, k * sizeof *l);
            free(l);
            l = more;
        }
        l[k++] = (flow_noted_t){ r.key, r.at };
    }
    flow_free(f);
    if (!ok) { free(l); l = NULL; k = 0; }
    if (k) qsort(l, k, sizeof *l, by_key_at);
    uint32_t w = 0;
    for (uint32_t i = 0; i < k; i++) if (i + 1 == k || l[i + 1].key != l[i].key) l[w++] = l[i];
    *list = l;
    *n = w;
    return ok;
}

flow_noted_t *flow_noted_of(flow_noted_t *list, uint32_t n, uint64_t key)
{
    const flow_noted_t want = { key, 0 };
    return n ? bsearch(&want, list, n, sizeof *list, by_key) : NULL;
}

flow_t *flow_now(flow_t *table, const char *notes, size_t room, const char *tmp)
{
    flow_t *f = flow_sort(flow_notes(notes), room, tmp);
    return flow_latest(table ? flow_merge(table, f) : f);
}

/* ---- rows from elsewhere, and two branches ---------------------------------------------------------- */
typedef struct { bool (*next)(void *, flow_row_t *); bool (*also)(void *, const flow_row_t *); void *arg; } call_t;

static bool calls_next(flow_t *f, flow_row_t *r) { const call_t *c = f->own; return c->next(c->arg, r); }

flow_t *flow_calls(bool (*next)(void *, flow_row_t *), void *arg)
{
    flow_t *f = step(calls_next, NULL, sizeof(call_t), NULL, NULL, 0);
    if (f) *(call_t *)f->own = (call_t){ .next = next, .arg = arg };
    return f;
}

static bool tee_next(flow_t *f, flow_row_t *r)
{
    const call_t *c = f->own;
    if (!flow_next(f->in[0], r)) return false;
    if (!c->also(c->arg, r)) { f->bad = true; return false; }
    return true;
}

flow_t *flow_tee(flow_t *in, bool (*also)(void *, const flow_row_t *), void *arg)
{
    flow_t *f = step(tee_next, NULL, sizeof(call_t), in, NULL, 1);
    if (f) *(call_t *)f->own = (call_t){ .also = also, .arg = arg };
    return f;
}

static bool pick_next(flow_t *f, flow_row_t *r)
{
    const call_t *c = f->own;
    while (flow_next(f->in[0], r)) if (c->also(c->arg, r)) return true;
    return false;
}

flow_t *flow_pick(flow_t *in, bool (*want)(void *, const flow_row_t *), void *arg)
{
    flow_t *f = step(pick_next, NULL, sizeof(call_t), in, NULL, 1);
    if (f) *(call_t *)f->own = (call_t){ .also = want, .arg = arg };
    return f;
}

typedef struct {
    bool (*map)(void *, const flow_row_t *, flow_new_t *);
    bool (*join)(void *, const flow_row_t *, const flow_row_t *, flow_new_t *);
    void *arg;
    bool begun, more;
    flow_row_t b;
    flow_new_t out;
} make_t;

static bool made(flow_t *f, flow_row_t *r)
{
    const make_t *m = f->own;
    if (m->out.full) { f->bad = true; return false; }
    *r = m->out.r;
    return true;
}

static bool map_next(flow_t *f, flow_row_t *r)
{
    make_t *m = f->own;
    flow_row_t a;
    while (flow_next(f->in[0], &a)) {
        flow_new(&m->out, a.key, a.n, a.at);
        if (m->map(m->arg, &a, &m->out)) return made(f, r);
    }
    return false;
}

flow_t *flow_map(flow_t *in, bool (*to)(void *, const flow_row_t *, flow_new_t *), void *arg)
{
    flow_t *f = step(map_next, NULL, sizeof(make_t), in, NULL, 1);
    if (f) { make_t *m = f->own; m->map = to; m->arg = arg; }
    return f;
}

static bool join_next(flow_t *f, flow_row_t *r)
{
    make_t *m = f->own;
    flow_row_t a;
    if (!m->begun) { m->begun = true; m->more = flow_next(f->in[1], &m->b); }
    while (flow_next(f->in[0], &a)) {
        while (m->more && m->b.key < a.key) m->more = flow_next(f->in[1], &m->b);
        if (!m->more && !flow_ok(f->in[1])) { f->bad = true; return false; }       /* not "there is none" */
        flow_new(&m->out, a.key, a.n, a.at);
        if (m->join(m->arg, &a, m->more && m->b.key == a.key ? &m->b : NULL, &m->out)) return made(f, r);
    }
    while (m->more) m->more = flow_next(f->in[1], &m->b);              /* to its checksum */
    return false;
}

flow_t *flow_join(flow_t *a, flow_t *b, bool (*to)(void *, const flow_row_t *, const flow_row_t *, flow_new_t *), void *arg)
{
    flow_t *f = step(join_next, NULL, sizeof(make_t), a, b, 2);
    if (f) { make_t *m = f->own; m->join = to; m->arg = arg; }
    return f;
}

/* ---- merge and sum ---------------------------------------------------------------------------------- */
typedef struct { bool begun, has[RUNS]; int last; flow_row_t row[RUNS]; } merge_t;

/* A row's text lies in the step it came from and is good until that one is asked again: so it is asked only when the next
 * row is wanted. */
static bool merge_next(flow_t *f, flow_row_t *r)
{
    merge_t *m = f->own;
    int w = -1;
    for (int i = 0; i < f->ins; i++) {
        if (!m->begun || i == m->last) {
            m->has[i] = flow_next(f->in[i], &m->row[i]);
            if (!m->has[i] && !flow_ok(f->in[i])) { f->bad = true; return false; }
        }
        if (m->has[i] && (w < 0 || flow_order(&m->row[i], &m->row[w]) < 0)) w = i;
    }
    m->begun = true;
    m->last = w;
    if (w < 0) return false;
    *r = m->row[w];
    return true;
}

flow_t *flow_merge(flow_t *a, flow_t *b) { return step(merge_next, NULL, sizeof(merge_t), a, b, 2); }

typedef struct { bool begun, more; held_t now; flow_row_t next; } sum_t;

static bool sum_next(flow_t *f, flow_row_t *r)
{
    sum_t *s = f->own;
    if (!s->begun) { s->begun = true; s->more = flow_next(f->in[0], &s->next); }
    if (!s->more) return false;
    hold(&s->now, &s->next);
    while ((s->more = flow_next(f->in[0], &s->next)) && !same_text(&s->now.r, &s->next)) add(&s->now.r, &s->next);
    if (!s->more && !flow_ok(f->in[0])) { f->bad = true; return false; }
    *r = s->now.r;
    return true;
}

flow_t *flow_sum(flow_t *in) { return step(sum_next, NULL, sizeof(sum_t), in, NULL, 1); }

static bool latest_next(flow_t *f, flow_row_t *r)
{
    sum_t *s = f->own;
    if (!s->begun) { s->begun = true; s->more = flow_next(f->in[0], &s->next); }
    while (s->more) {
        hold(&s->now, &s->next);
        while ((s->more = flow_next(f->in[0], &s->next)) && s->next.key == s->now.r.key) if (s->next.at >= s->now.r.at) hold(&s->now, &s->next);
        if (!s->more && !flow_ok(f->in[0])) { f->bad = true; return false; }       /* there may have been a later one */
        if (s->now.r.n) { *r = s->now.r; return true; }
    }
    return false;
}

flow_t *flow_latest(flow_t *in) { return step(latest_next, NULL, sizeof(sum_t), in, NULL, 1); }

/* ---- sort --------------------------------------------------------------------------------------------- */
/* Rows are laid from the front of the memory, where they are from its end. Full: they are sorted, put together and written to a
 * file, a run. As soon as there are RUNS of these they become one of the next size. */
typedef struct {
    size_t   room, used;
    uint32_t rows, given;
    bool     begun;
    int      runs;
    uint8_t  size[64];                      /* of each run: how often it was merged */
    uint32_t name[64], names;
    flow_t  *out;                           /* the runs, merged */
    char     tmp[PATH - 12];
    _Alignas(8) char mem[];
} sort_t;

static flow_row_t **slot(sort_t *s, uint32_t i) { return (flow_row_t **)(s->mem + s->room) - 1 - i; }
static int by_order(const void *a, const void *b) { return flow_order(*(flow_row_t *const *)a, *(flow_row_t *const *)b); }

static void in_order(sort_t *s)
{
    if (!s->rows) return;
    flow_row_t **p = slot(s, s->rows - 1);
    qsort(p, s->rows, sizeof *p, by_order);
    uint32_t k = 0;
    for (uint32_t i = 1; i < s->rows; i++) if (same_text(p[k], p[i])) p[++k] = p[i]; else add(p[k], p[i]);
    s->rows = k + 1;
    /* p[0] is the first now; the slots are counted from the end: keep where they begin */
    memmove(slot(s, k), p, (k + 1) * sizeof *p);
}
static const flow_row_t *sorted(sort_t *s, uint32_t i) { return *slot(s, s->rows - 1 - i); }

static void run_name(const sort_t *s, int i, char out[PATH]) { snprintf(out, PATH, "%s%u", s->tmp, (unsigned)s->name[i]); }

/* the last n runs as one flow; their files go with it */
static flow_t *runs_of(sort_t *s, int n)
{
    flow_t *m = step(merge_next, NULL, sizeof(merge_t), NULL, NULL, 0);
    bool ok = m != NULL;
    for (int i = s->runs - n; i < s->runs; i++) {
        char p[PATH];
        run_name(s, i, p);
        flow_t *t = ok ? flow_table(p, NULL, 0) : NULL;
        if (t) { ((table_t *)t->own)->scratch = true; m->in[m->ins++] = t; } else { ok = false; remove(p); }
    }
    s->runs -= n;
    if (!ok) { flow_free(m); return NULL; }
    return flow_sum(m);
}

static bool run_from(sort_t *s, flow_t *from, uint8_t size)            /* from: NULL: what is in the memory */
{
    char p[PATH];
    if (s->runs == 64) { flow_free(from); return false; }
    s->name[s->runs] = s->names++;
    s->size[s->runs] = size;
    run_name(s, s->runs, p);
    flow_out_t *o = flow_out(p, NULL, 0);
    bool ok = o != NULL;
    flow_row_t r;
    if (o) o->passing = true;               /* nobody wants it after a power cut */
    if (from) while (ok && flow_next(from, &r)) ok = flow_put(o, &r);
    else for (uint32_t i = 0; ok && i < s->rows; i++) ok = flow_put(o, sorted(s, i));
    if (from) { ok = ok && flow_ok(from); flow_free(from); }
    ok = flow_done(o, ok);
    if (ok) s->runs++;
    return ok;
}

static bool spill(sort_t *s)
{
    in_order(s);
    if (!run_from(s, NULL, 0)) return false;
    s->used = s->rows = 0;
    while (s->runs >= RUNS && s->size[s->runs - 1] == s->size[s->runs - RUNS]) {
        const uint8_t size = s->size[s->runs - 1] + 1;
        flow_t *m = runs_of(s, RUNS);
        if (!m || !run_from(s, m, size)) return false;
    }
    return true;
}

static bool sort_next(flow_t *f, flow_row_t *r)
{
    sort_t *s = f->own;
    if (!s->begun) {
        s->begun = true;
        while (flow_next(f->in[0], r)) {
            const size_t need = (sizeof *r + r->len + 7) & ~(size_t)7;
            if (s->used + need + (s->rows + 1) * sizeof(void *) > s->room && !spill(s)) goto bad;
            flow_row_t *to = (flow_row_t *)(s->mem + s->used);
            *to = *r;
            memcpy(to + 1, r->text, r->len);
            to->text = (const char *)(to + 1);
            *slot(s, s->rows++) = to;
            s->used += need;
        }
        if (!flow_ok(f->in[0])) goto bad;
        if (!s->runs) in_order(s);                                     /* the usual case: no files at all */
        else {
            if (s->rows && !spill(s)) goto bad;
            while (s->runs > RUNS) {
                const uint8_t size = s->size[s->runs - 1];
                const int n = s->runs < RUNS ? s->runs : RUNS;
                flow_t *m = runs_of(s, n);
                if (!m || !run_from(s, m, size)) goto bad;
            }
            if (!(s->out = runs_of(s, s->runs))) goto bad;
        }
    }
    if (s->out) {
        if (flow_next(s->out, r)) return true;
        if (!flow_ok(s->out)) goto bad;
        return false;
    }
    if (s->given == s->rows) return false;
    *r = *sorted(s, s->given++);
    return true;
bad:
    f->bad = true;
    return false;
}

static void sort_end(flow_t *f)
{
    sort_t *s = f->own;
    flow_free(s->out);
    for (int i = 0; i < s->runs; i++) { char p[PATH]; run_name(s, i, p); remove(p); }
}

flow_t *flow_sort(flow_t *in, size_t room, const char *tmp)
{
    room = (room < 4 * FLOW_TEXT ? 4 * FLOW_TEXT : room) & ~(size_t)7;
    flow_t *f = step(sort_next, sort_end, sizeof(sort_t) + room, in, NULL, 1);
    if (!f) return NULL;
    sort_t *s = f->own;
    s->room = room;
    snprintf(s->tmp, sizeof s->tmp, "%s", tmp);
    return f;
}

/* ---- a table of files that grow ------------------------------------------------------------------- */
#define NEAR 64                             /* bytes before where reading ended: changed, if the file was */
typedef struct { uint64_t name; uint32_t to, near; } log_at_t;         /* a file, as far as it is in the table */
typedef struct { uint32_t version, n; log_at_t f[]; } logs_head_t;
struct flow_logs {
    char        path[PATH];
    flow_log_t *files;
    uint32_t    n, version, more;
    bool        anew, tried;
    flow_t     *table;
    flow_out_t *out;
};
static size_t logs_size(uint32_t n) { return sizeof(logs_head_t) + n * sizeof(log_at_t); }

static uint32_t near_end(const char *path, uint32_t to)
{
    char b[NEAR];
    const size_t n = to < NEAR ? to : NEAR;
    FILE *f = n ? fopen(path, "rb") : NULL;
    const bool ok = f && fseek(f, (long)(to - n), SEEK_SET) == 0 && fread(b, 1, n, f) == n;
    if (f) fclose(f);
    return ok ? (uint32_t)flow_key(b, n) : 0;
}

/* where to go on in each file. false: one that is in the table isn't what it was */
static bool logs_same(flow_logs_t *l, const logs_head_t *h)
{
    uint32_t found = 0;
    for (uint32_t i = 0; i < l->n; i++) {
        flow_log_t *t = &l->files[i];
        const uint64_t name = flow_key(t->name, strlen(t->name));
        for (uint32_t k = 0; k < h->n; k++) {
            if (h->f[k].name != name) continue;
            if (t->size < h->f[k].to || (h->f[k].to && near_end(t->path, h->f[k].to) != h->f[k].near)) return false;
            t->from = h->f[k].to;
            found++;
            break;
        }
    }
    return found == h->n;
}

flow_logs_t *flow_logs(const char *table, uint32_t version, flow_log_t *files, uint32_t n, bool anew)
{
    flow_logs_t *l = calloc(1, sizeof *l);
    if (!l) return NULL;
    snprintf(l->path, sizeof l->path, "%s", table);
    l->files = files;
    l->n = n;
    l->version = version;
    l->anew = anew;
    for (uint32_t i = 0; i < n; i++) files[i].from = 0;
    if (!anew) {
        top_t top;
        uint32_t v[2];                                                 /* version and n: how long the head is */
        FILE *f = fopen(table, "rb");
        bool ok = f && fread(&top, 1, sizeof top, f) == sizeof top && fread(v, 1, sizeof v, f) == sizeof v && top.magic == MAGIC &&
                  v[0] == version && v[1] <= n && top.head == logs_size(v[1]);
        if (f) fclose(f);
        logs_head_t *h = ok ? calloc(1, top.head) : NULL;
        l->table = h ? flow_table(table, h, top.head) : NULL;
        ok = l->table && logs_same(l, h);
        free(h);
        if (!ok) { flow_free(l->table); free(l); return NULL; }
    }
    for (uint32_t i = 0; i < n; i++) { files[i].to = files[i].from; l->more += files[i].size - files[i].from; }
    return l;
}

uint32_t flow_logs_more(const flow_logs_t *l) { return l->more; }

/* The new table can begin only when all new lines have been read, for it begins with how far that was. The sorting reads them all before it
 * gives the first row; so the first row that comes by here is early enough. */
static bool logs_save(void *arg, const flow_row_t *r)
{
    flow_logs_t *l = arg;
    if (!l->tried) {
        l->tried = true;
        logs_head_t *h = calloc(1, logs_size(l->n));
        if (h) {
            h->version = l->version;
            h->n = l->n;
            for (uint32_t i = 0; i < l->n; i++) {
                const flow_log_t *t = &l->files[i];
                h->f[i] = (log_at_t){ flow_key(t->name, strlen(t->name)), t->to, near_end(t->path, t->to) };
            }
            l->out = flow_out(l->path, h, logs_size(l->n));
            free(h);
        }
    }
    if (l->out && !flow_put(l->out, r)) { flow_done(l->out, false); l->out = NULL; }        /* a full card: the rows are right all the same */
    return true;
}

flow_t *flow_logs_rows(flow_logs_t *l, bool (*added)(void *arg, flow_row_t *r), void *arg, size_t room, const char *tmp, uint32_t worth)
{
    flow_t *f = l->table;
    l->table = NULL;
    if (!l->anew && !l->more) return f;
    flow_t *more = flow_sort(flow_calls(added, arg), room, tmp);
    f = flow_sum(f ? flow_merge(f, more) : more);
    return l->anew || l->more >= worth ? flow_tee(f, logs_save, l) : f;
}

bool flow_logs_done(flow_logs_t *l, bool ok)
{
    flow_free(l->table);
    const bool written = l->out && flow_done(l->out, ok);
    free(l);
    return written;
}
