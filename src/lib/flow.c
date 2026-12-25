#include "lib/flow.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#define ALLOC(n) heap_caps_malloc_prefer(n, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_DEFAULT)
#else
#define ALLOC(n) malloc(n)
#endif

#define MAGIC   0x31544454u                 /* "TDT1" */
#define BUFFER  4096
#define END     0xFFFF                      /* in place of a length: the table ends here */
#define PATH    300

typedef struct { uint64_t key; uint32_t n, at; uint16_t len; } __attribute__((packed)) disk_t;
typedef struct { uint32_t magic, head; } top_t;
typedef struct { uint16_t end; uint32_t rows, check; } __attribute__((packed)) tail_t;
typedef struct { flow_row_t r; char text[FLOW_TEXT]; } held_t;        /* a row that stays while others are drawn */

struct flow {
    bool  (*next)(flow_t *f, flow_row_t *r);
    void  (*end)(flow_t *f);
    flow_t *in[FLOW_IN];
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
    if (a->len != b->len) return a->len < b->len ? -1 : 1;
    return memcmp(a->text, b->text, a->len);
}

int flow_order(const flow_row_t *a, const flow_row_t *b)
{
    const int c = same_text(a, b);
    return c ? c : a->at < b->at ? -1 : a->at > b->at;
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
static uint32_t check(uint32_t c, const void *p, size_t n)             /* CRC-32, four bits at a time */
{
    static const uint32_t t[16] = { 0, 0x1DB71064, 0x3B6E20C8, 0x26D930AC, 0x76DC4190, 0x6B6B51F4, 0x4DB26158, 0x5005713C,
                                    0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C, 0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C };
    for (const uint8_t *b = p; n--; b++) { c ^= *b; c = c >> 4 ^ t[c & 15]; c = c >> 4 ^ t[c & 15]; }
    return c;
}

typedef struct { FILE *f; bool scratch; uint32_t rows, sum; char path[PATH], text[FLOW_TEXT]; } table_t;

static bool table_next(flow_t *f, flow_row_t *r)
{
    table_t *t = f->own;
    disk_t d;
    if (fread(&d.key, 1, 2, t->f) != 2) goto bad;                      /* the length comes first */
    uint16_t len;
    memcpy(&len, &d.key, 2);
    if (len == END) {
        tail_t e;
        if (fread((char *)&e + 2, 1, sizeof e - 2, t->f) != sizeof e - 2 || e.rows != t->rows || e.check != t->sum) goto bad;
        return false;
    }
    if (len > FLOW_TEXT || fread(&d, 1, sizeof d - 2, t->f) != sizeof d - 2 || fread(t->text, 1, len, t->f) != len) goto bad;
    d.len = len;
    t->sum = check(check(t->sum, &d, sizeof d), t->text, len);
    t->rows++;
    *r = (flow_row_t){ d.key, d.n, d.at, len, t->text };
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
}

flow_t *flow_table(const char *path, void *head, size_t head_len)
{
    flow_t *f = step(table_next, table_end, sizeof(table_t), NULL, NULL, 0);
    if (!f) return NULL;
    table_t *t = f->own;
    top_t top;
    snprintf(t->path, sizeof t->path, "%s", path);
    if ((t->f = fopen(path, "rb"))) setvbuf(t->f, NULL, _IOFBF, BUFFER);
    if (!t->f || fread(&top, 1, sizeof top, t->f) != sizeof top || top.magic != MAGIC || top.head != head_len ||
        fread(head, 1, head_len, t->f) != head_len) { flow_free(f); return NULL; }
    t->sum = check(check(~0u, &top, sizeof top), head, head_len);
    return f;
}

struct flow_out { FILE *f; bool ok; uint32_t rows, sum; char path[PATH], tmp[PATH + 4]; };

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
    return o;
}

bool flow_put(void *out, const flow_row_t *r)
{
    flow_out_t *o = out;
    const disk_t d = { r->key, r->n, r->at, r->len };
    o->ok = o->ok && r->len <= FLOW_TEXT && fwrite(&d.len, 1, 2, o->f) == 2 && fwrite(&d, 1, sizeof d - 2, o->f) == sizeof d - 2 &&
            fwrite(r->text, 1, r->len, o->f) == r->len;
    o->sum = check(check(o->sum, &d, sizeof d), r->text, r->len);
    o->rows++;
    return o->ok;
}

bool flow_done(flow_out_t *o, bool keep)
{
    if (!o) return false;
    const tail_t e = { END, o->rows, o->sum };
    bool ok = keep && o->ok && fwrite(&e, 1, sizeof e, o->f) == sizeof e && fflush(o->f) == 0 && fsync(fileno(o->f)) == 0;
    ok = fclose(o->f) == 0 && ok;
    if (ok) { remove(o->path); ok = rename(o->tmp, o->path) == 0; }    /* FAT doesn't rename over a file */
    if (!ok) remove(o->tmp);
    free(o);
    return ok;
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

/* ---- merge and sum ---------------------------------------------------------------------------------- */
typedef struct { bool begun, has[FLOW_IN]; int last; flow_row_t row[FLOW_IN]; } merge_t;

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

/* ---- sort --------------------------------------------------------------------------------------------- */
/* Rows are laid from the front of the memory, where they are from its end. Full: they are sorted, put together and written to a
 * file, a run. As soon as there are FLOW_IN of these they become one of the next size. */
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
    while (s->runs >= FLOW_IN - 1 && s->size[s->runs - 1] == s->size[s->runs - (FLOW_IN - 1)]) {
        const uint8_t size = s->size[s->runs - 1] + 1;
        flow_t *m = runs_of(s, FLOW_IN - 1);                           /* one file less: the new one is open, too */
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
            while (s->runs > FLOW_IN - 2) {                            /* what comes after may have two files of its own */
                const uint8_t size = s->size[s->runs - 1];
                const int n = s->runs < FLOW_IN - 1 ? s->runs : FLOW_IN - 1;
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
