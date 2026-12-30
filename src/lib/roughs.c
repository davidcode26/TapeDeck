#include "lib/roughs.h"
#include "app/psram.h"
#include "audiofiles/bigfile.h"
#include "lib/prints.h"
#define AUDIOPRINTS_OLD_PRINTS                /* still in use here, knowingly: audioprints/old.h */
#include "audioprints/rough.h"

#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#define BIG(p, n) heap_caps_realloc(p, n, MALLOC_CAP_SPIRAM)
#else
#define BIG(p, n) realloc(p, n)
#endif

#define MAGIC 0x32475254u                                    /* "TRG2" */
#define PIECE 65536u                                         /* read at once of thin.tbl, some 200 songs; or written */
#define EACH  64                                             /* songs between two places that are remembered */

/* In thin.tbl before each song's bytes. at: where its print is in prints.tbl, which tells whether it is still the same one. In rough.tbl there
 * is only the check, to tell whether the two files belong together */
typedef struct { uint64_t file; uint32_t at, steps, check, none; } head_t;
typedef struct { uint32_t thin, rough; } at_t;               /* where a song's bytes are in the two files */
typedef struct {
    char     path[220];
    bf_t    *f;
    uint8_t *some;                          /* a piece of the file, from `at` on, n long. While something is added: its end */
    uint32_t at, n, end;                    /* end: of the file, with what is still to be written */
} file_t;

static struct {
    bool     known, adding, bad, wrong;     /* bad: they can't be written. wrong: they don't belong together, and are made again */
    uint32_t age, n, room;
    uint16_t *steps;                        /* of each song: all there is in memory for it */
    at_t    *mark;                          /* of every 64th. The others are counted on from there */
    uint32_t last;                          /* the song asked for before, and where it is */
    at_t     last_at;
    file_t   thin, rough;
    uint8_t  one[4 + ROUGHS_LONGEST];
} r IN_PSRAM;

static uint32_t check(const head_t *h) { return (uint32_t)(h->file ^ h->file >> 32) * 2654435761u ^ h->at * 40503u ^ h->steps ^ MAGIC; }

static void shut(file_t *o) { if (o->f) bf_close(o->f); o->f = NULL; }
static bool opened(file_t *o) { return o->f || (o->f = bf_open(o->path, BF_READ)); }

void roughs_forget(void)
{
    shut(&r.thin);
    shut(&r.rough);
    free(r.steps);
    free(r.mark);
    free(r.thin.some);
    free(r.rough.some);
    memset(&r, 0, sizeof r);
}

static void on(at_t *a, uint32_t steps) { a->thin += (uint32_t)sizeof(head_t) + steps / 2; a->rough += 4 + (uint32_t)ROUGH_LEN(steps); }

static bool note(uint32_t steps)
{
    if (r.n == r.room) {
        uint16_t *p = BIG(r.steps, (r.room + 1024) * sizeof *p);
        if (!p) return false;
        r.steps = p;
        at_t *m = BIG(r.mark, (r.room + 1024) / EACH * sizeof *m);
        if (!m) return false;
        r.mark = m;
        r.room += 1024;
    }
    at_t a = { r.thin.end, r.rough.end };
    if (r.n % EACH == 0) r.mark[r.n / EACH] = a;
    r.steps[r.n++] = (uint16_t)steps;
    on(&a, steps);
    r.thin.end = a.thin;
    r.rough.end = a.rough;
    return true;
}

static at_t where(uint32_t i)
{
    if (!r.n || i < r.last || r.last / EACH != i / EACH || !r.last_at.thin) { r.last = i / EACH * EACH; r.last_at = r.mark[r.last / EACH]; }
    for (; r.last < i; r.last++) on(&r.last_at, r.steps[r.last]);
    return r.last_at;
}

static bool has(const file_t *o, uint32_t at, uint32_t n) { return at >= o->at && at + n <= o->at + o->n; }

/* n bytes of the file at `at`, from what is read of it in large pieces */
static const uint8_t *from_card(file_t *o, uint32_t at, uint32_t n)
{
    if (!has(o, at, n)) {
        if (r.adding || !opened(o)) return NULL;
        o->at = at;
        o->n = bf_seek(o->f, at) ? 0 : (uint32_t)bf_read(o->f, o->some, PIECE);
        if (o->n < n) return NULL;
    }
    return o->some + (at - o->at);
}

static bool begins_right(file_t *o)
{
    uint32_t magic = 0;
    return opened(o) && bf_seek(o->f, 0) == 0 && bf_read(o->f, &magic, 4) == 4 && magic == MAGIC;
}
static void make(file_t *o)
{
    const uint32_t magic = MAGIC;
    shut(o);
    bf_t *f = bf_open(o->path, BF_CREATE);
    const bool ok = f && bf_write(f, &magic, 4) == 4;
    if ((f && bf_close(f)) || !ok) r.bad = true;
}

/* Reads thin.tbl, as far as it fits the prints; what comes after that is written anew */
static void read_all(uint32_t age)
{
    const bool wrong = r.wrong;
    roughs_forget();
    r.known = true;
    r.age = age;
    r.thin.end = r.rough.end = 4;
    if (!(r.thin.some = BIG(NULL, PIECE)) || !(r.rough.some = BIG(NULL, PIECE)) || !prints_table("thin.tbl", r.thin.path, sizeof r.thin.path)
        || !prints_table("rough.tbl", r.rough.path, sizeof r.rough.path)) { r.bad = true; return; }
    if (wrong || !begins_right(&r.thin) || !begins_right(&r.rough)) { make(&r.thin); make(&r.rough); return; }
    const uint64_t rough = bf_size(r.rough.f);
    shut(&r.rough);
    for (const uint32_t count = prints_count(); r.n < count; ) {
        head_t h;
        print_info_t s;
        const uint8_t *p = from_card(&r.thin, r.thin.end, sizeof h);
        if (!p) break;
        memcpy(&h, p, sizeof h);
        if (h.check != check(&h) || h.steps > PRINTS_LONG) break;
        if (prints_get(r.n, &s) && (s.file != h.file || s.at != h.at || s.steps != h.steps)) break;
        if (r.rough.end + 4 + (uint64_t)ROUGH_LEN(h.steps) > rough || !from_card(&r.thin, r.thin.end, (uint32_t)sizeof h + h.steps / 2) || !note(h.steps)) break;
    }
    shut(&r.thin);
}

uint32_t roughs_count(void)
{
    const uint32_t age = prints_age();
    if (!r.known || r.age != age || r.wrong) read_all(age);
    return r.n;
}

bool roughs_near(uint32_t i) { return i < r.n && has(&r.thin, where(i).thin + sizeof(head_t), r.steps[i] / 2); }

const uint8_t *roughs_thin(uint32_t i, int *steps)
{
    if (i >= r.n || !r.steps[i]) return NULL;
    *steps = r.steps[i];
    return from_card(&r.thin, where(i).thin + sizeof(head_t), r.steps[i] / 2);
}

const uint8_t *roughs_get(uint32_t i, int *steps)
{
    if (i >= r.n || !r.steps[i] || r.adding) return NULL;
    head_t h = { .steps = r.steps[i] };
    print_info_t s;
    if (!prints_get(i, &s)) return NULL;
    h.file = s.file;
    h.at = s.at;
    const uint32_t sum = check(&h), len = 4 + (uint32_t)ROUGH_LEN(h.steps);
    *steps = (int)h.steps;
    if (!opened(&r.rough) || bf_seek(r.rough.f, where(i).rough) || bf_read(r.rough.f, r.one, len) != len) return NULL;
    if (memcmp(r.one, &sum, 4)) { r.wrong = true; return NULL; }
    return r.one + 4;
}

static bool write_one(file_t *o)
{
    shut(o);
    bf_t *f = bf_open(o->path, BF_UPDATE);
    bool ok = f && bf_seek(f, o->at) == 0 && bf_write(f, o->some, o->n) == o->n;
    if (f && bf_close(f)) ok = false;
    o->n = 0;
    return ok;
}
/* the rough ones first: what is in thin.tbl is in both */
static bool write_down(void)
{
    if (!r.adding) return true;
    r.adding = false;
    if (!write_one(&r.rough) || !write_one(&r.thin)) r.bad = true;
    return !r.bad;
}

bool roughs_add(uint32_t i, const uint8_t *steps, int n)
{
    if (!r.known || r.bad || i != r.n || n > PRINTS_LONG) return false;
    print_info_t s = { 0 };
    if (!prints_get(i, &s) || !steps) n = 0;
    const uint32_t thin = (uint32_t)n / 2, rough = (uint32_t)ROUGH_LEN(n);
    if (r.adding && (r.thin.n + sizeof(head_t) + thin > PIECE || r.rough.n + 4 + rough > PIECE) && !write_down()) return false;
    if (!r.adding) {
        r.adding = true;
        r.thin.at = r.thin.end;
        r.rough.at = r.rough.end;
        r.thin.n = r.rough.n = 0;
    }
    head_t h = { .file = s.file, .at = s.at, .steps = (uint32_t)n };
    h.check = check(&h);
    if (!note(h.steps)) return false;
    uint8_t *a = r.thin.some + r.thin.n, *b = r.rough.some + r.rough.n;
    memcpy(a, &h, sizeof h);
    memcpy(b, &h.check, 4);
    rough_make(steps, n, b + 4);
    for (uint32_t t = 0; t < thin; t++) a[sizeof h + t] = b[4 + t * ROUGH_STEP];
    r.thin.n += (uint32_t)sizeof h + thin;
    r.rough.n += 4 + rough;
    return true;
}

void roughs_rest(void) { write_down(); shut(&r.thin); shut(&r.rough); }
