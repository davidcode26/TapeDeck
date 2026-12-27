#include "lib/sounds.h"
#include "audiofiles/bigfile.h"
#include "lib/device.h"
#include "songparts/record.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* In front of each record. Little endian, as all devices are */
typedef struct { uint32_t mark, ms; uint64_t file; uint32_t size, model, sum, check; } head_t;
_Static_assert(sizeof(head_t) == 32, "goes to other devices");
#define MARK  0x31444e53u                                    /* "SND1" */
#define MOST  (256 * 1024)                                   /* a record is far smaller */
#define PIECE (64 * 1024)
#define DEVICES 32

typedef struct { uint64_t file; uint32_t ms, at, size; uint16_t model; uint8_t dev; } entry_t;
static struct {
    bool     open;
    char     root[128];
    char    *path[DEVICES];                                  /* the first is this one's */
    int      devs;
    entry_t *e;                                              /* by file and length */
    uint32_t n, cap;
} s;

static uint32_t sum_of(const void *p, size_t n)
{
    uint32_t h = 2166136261u;
    for (const uint8_t *b = p; n--; b++) h = (h ^ *b) * 16777619u;
    return h;
}
static bool good(const head_t *h) { return h->mark == MARK && h->size <= MOST && h->file && h->check == sum_of(h, offsetof(head_t, check)); }

static int by_file(const entry_t *a, uint64_t file, uint32_t ms) { return a->file != file ? (a->file < file ? -1 : 1) : a->ms != ms ? (a->ms < ms ? -1 : 1) : 0; }
static uint32_t place(uint64_t file, uint32_t ms)
{
    uint32_t lo = 0, hi = s.n;
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (by_file(&s.e[mid], file, ms) < 0) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}
static bool room(void)
{
    if (s.n < s.cap) return true;
    const uint32_t cap = s.cap ? s.cap + s.cap / 2 : 1024;
    entry_t *e = realloc(s.e, cap * sizeof *e);
    if (!e) return false;
    s.e = e;
    s.cap = cap;
    return true;
}

/* a file read from front to back */
typedef struct { bf_t *f; uint8_t *buf; uint64_t at, size; size_t have; } in_t;
static bool head_at(in_t *in, uint64_t pos, head_t *h)
{
    if (pos + sizeof *h > in->size) return false;
    if (pos < in->at || pos + sizeof *h > in->at + in->have) {
        in->at = pos;
        in->have = bf_seek(in->f, pos) ? 0 : bf_read(in->f, in->buf, PIECE);
        if (in->have < sizeof *h) return false;
    }
    memcpy(h, in->buf + (pos - in->at), sizeof *h);
    return good(h);
}

static bool whole(in_t *in, uint64_t pos, const head_t *h)
{
    uint8_t *rec = malloc(h->size + 1);
    const bool ok = rec && !bf_seek(in->f, pos + sizeof *h) && bf_read(in->f, rec, h->size) == h->size && sum_of(rec, h->size) == h->sum;
    free(rec);
    return ok;
}

/* All that is in it goes to the end of the list. A record that the power cut short has another one behind it where its rest should be: so one that
 * doesn't end where the file does, or where the next begins, is looked at more closely */
static bool read_one(int dev, uint8_t *buf)
{
    in_t in = { .f = bf_open(s.path[dev], BF_READ), .buf = buf };
    if (!in.f) return true;
    in.size = bf_size(in.f);
    bool ok = true;
    head_t h, next;
    for (uint64_t pos = 0; ok && pos + sizeof h <= in.size && pos < UINT32_MAX;) {
        if (!head_at(&in, pos, &h)) { if (!in.have) break; pos++; continue; }
        const uint64_t end = pos + sizeof h + h.size;
        if (end > in.size || (end < in.size && !head_at(&in, end, &next) && !whole(&in, pos, &h))) { pos++; continue; }
        if ((ok = room())) s.e[s.n++] = (entry_t){ h.file, h.ms, (uint32_t)pos, h.size, (uint16_t)h.model, (uint8_t)dev };
        pos = end;
    }
    bf_close(in.f);
    return ok;
}

/* the one that counts last: a newer model, a record rather than none, this device's own, the latest */
static int in_order(const void *pa, const void *pb)
{
    const entry_t *a = pa, *b = pb;
    const int c = by_file(a, b->file, b->ms);
    if (c) return c;
    if (a->model != b->model) return a->model < b->model ? -1 : 1;
    if (!a->size != !b->size) return a->size ? 1 : -1;
    if (a->dev != b->dev) return a->dev < b->dev ? 1 : -1;
    return a->at < b->at ? -1 : 1;
}

bool sounds_open(const char *root)
{
    if (s.open) return true;
    char p[400];
    snprintf(s.root, sizeof s.root, "%s", root);
    uint8_t *buf = malloc(PIECE);
    if (!buf || !device_dir(root, p, sizeof p - 12)) { free(buf); return false; }
    const char *own = strrchr(p, '/') + 1;
    char me[80];
    snprintf(me, sizeof me, "%s", own);
    strcat(p, "/sounds.bin");
    s.open = true;
    s.path[s.devs++] = strdup(p);
    snprintf(p, sizeof p, "%s/Sync", root);
    DIR *d = opendir(p);
    for (struct dirent *e; d && s.devs < DEVICES && (e = readdir(d));) {
        if (e->d_name[0] == '.' || strlen(e->d_name) > 60 || !strcmp(e->d_name, me)) continue;
        snprintf(p, sizeof p, "%s/Sync/%s/sounds.bin", root, e->d_name);
        s.path[s.devs++] = strdup(p);
    }
    if (d) closedir(d);
    bool ok = true;
    for (int i = 0; ok && i < s.devs; i++) ok = s.path[i] && read_one(i, buf);
    free(buf);
    if (!ok) { sounds_close(); return false; }
    qsort(s.e, s.n, sizeof *s.e, in_order);
    uint32_t n = 0;
    for (uint32_t i = 0; i < s.n; i++) if (i + 1 == s.n || by_file(&s.e[i], s.e[i + 1].file, s.e[i + 1].ms)) s.e[n++] = s.e[i];
    s.n = n;
    return true;
}
void sounds_close(void)
{
    for (int i = 0; i < s.devs; i++) free(s.path[i]);
    free(s.e);
    memset(&s, 0, sizeof s);
}
uint32_t sounds_count(void) { return s.n; }

static const entry_t *find(uint64_t file, uint32_t ms, uint16_t model)
{
    const uint32_t i = place(file, ms);
    return i < s.n && !by_file(&s.e[i], file, ms) && s.e[i].model == model ? &s.e[i] : NULL;
}
bool sounds_has(uint64_t file, uint32_t ms, uint16_t model, bool *none)
{
    const entry_t *e = find(file, ms, model);
    if (e && none) *none = !e->size;
    return e != NULL;
}

uint8_t *sounds_get(uint64_t file, uint32_t ms, uint16_t model)
{
    const entry_t *e = find(file, ms, model);
    if (!e || !e->size) return NULL;
    head_t h;
    uint8_t *rec = malloc(e->size);
    bf_t *f = rec ? bf_open(s.path[e->dev], BF_READ) : NULL;
    const bool ok = f && !bf_seek(f, e->at) && bf_read(f, &h, sizeof h) == sizeof h && good(&h) && h.file == file && h.size == e->size
        && bf_read(f, rec, h.size) == h.size && sum_of(rec, h.size) == h.sum && songparts_record_ok(rec, h.size);
    if (f) bf_close(f);
    if (ok) return rec;
    free(rec);
    return NULL;
}

bool sounds_add(uint64_t file, uint32_t ms, uint16_t model, const uint8_t *rec, size_t size)
{
    if (!s.open || !file || size > MOST || (size && !songparts_record_ok(rec, size))) return false;
    uint32_t i = place(file, ms);
    const bool is = i < s.n && !by_file(&s.e[i], file, ms);
    if (!is && !room()) return false;
    bf_t *f = bf_open(s.path[0], BF_UPDATE);
    if (!f) f = bf_open(s.path[0], BF_CREATE);
    if (!f) return false;
    head_t h = { .mark = MARK, .ms = ms, .file = file, .size = (uint32_t)size, .model = model, .sum = sum_of(rec, size) };
    h.check = sum_of(&h, offsetof(head_t, check));
    const uint64_t at = bf_size(f);
    /* only added to, also after a write that failed: what other devices have of the file stays as it is */
    bool ok = at < UINT32_MAX - MOST && !bf_seek(f, at) && bf_write(f, &h, sizeof h) == sizeof h && bf_write(f, rec, size) == size && !bf_sync(f);
    ok = !bf_close(f) && ok;
    if (!ok) return false;
    if (!is) { memmove(s.e + i + 1, s.e + i, (s.n - i) * sizeof *s.e); s.n++; }
    s.e[i] = (entry_t){ file, ms, (uint32_t)at, (uint32_t)size, model, 0 };
    return true;
}
