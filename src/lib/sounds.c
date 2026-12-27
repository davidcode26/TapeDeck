#include "lib/sounds.h"
#include "audiofiles/bigfile.h"
#include "lib/device.h"
#include "lib/library.h"
#include "songparts/record.h"

#include <dirent.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* In front of each record. Little endian, as all devices are */
typedef struct { uint32_t mark, ms; uint64_t song; uint32_t size, model, sum, check; } head_t;
_Static_assert(sizeof(head_t) == 32, "goes to other devices");
#define MARK  0x32444e53u                                    /* "SND2" */
#define MOST  (256 * 1024)                                   /* a record is far smaller */
#define PIECE (64 * 1024)
#define DEVICES SOUNDS_DEVICES

typedef struct { uint64_t song; uint32_t at, size; uint16_t model; uint8_t dev; } entry_t;      /* song: as the library calls it now */
static struct {
    bool     open;
    char    *path[DEVICES];                                  /* the first is this one's */
    bool     wrote[DEVICES];                                 /* there is something of that one */
    int      devs;
    entry_t *e;                                              /* by song */
    uint32_t n, cap;
} s;

static uint32_t sum_of(const void *p, size_t n)
{
    uint32_t h = 2166136261u;
    for (const uint8_t *b = p; n--; b++) h = (h ^ *b) * 16777619u;
    return h;
}
static bool good(const head_t *h) { return h->mark == MARK && h->size <= MOST && h->song && h->check == sum_of(h, offsetof(head_t, check)); }

static uint32_t place(uint64_t song)
{
    uint32_t lo = 0, hi = s.n;
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (s.e[mid].song < song) lo = mid + 1;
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
    s.wrote[dev] = in.size != 0;
    bool ok = true;
    head_t h, next;
    for (uint64_t pos = 0; ok && pos + sizeof h <= in.size && pos < UINT32_MAX;) {
        if (!head_at(&in, pos, &h)) { if (!in.have) break; pos++; continue; }
        const uint64_t end = pos + sizeof h + h.size;
        if (end > in.size || (end < in.size && !head_at(&in, end, &next) && !whole(&in, pos, &h))) { pos++; continue; }
        if ((h.size || !dev) && (ok = room())) s.e[s.n++] = (entry_t){ library_song_now(h.song), (uint32_t)pos, h.size, (uint16_t)h.model, (uint8_t)dev };
        pos = end;
    }
    bf_close(in.f);
    return ok;
}

/* the one that counts last: a newer model, a record rather than none, this device's own, the latest */
static int in_order(const void *pa, const void *pb)
{
    const entry_t *a = pa, *b = pb;
    if (a->song != b->song) return a->song < b->song ? -1 : 1;
    if (a->model != b->model) return a->model < b->model ? -1 : 1;
    if (!a->size != !b->size) return a->size ? 1 : -1;
    if (a->dev != b->dev) return a->dev < b->dev ? 1 : -1;
    return a->at < b->at ? -1 : 1;
}

/* this device's folder in Sync/, and then the others': each is shown to fn */
static bool each_dir(const char *root, void (*fn)(const char *file, void *arg), void *arg)
{
    char p[400], me[80];
    if (!device_dir(root, p, sizeof p - 12)) return false;
    snprintf(me, sizeof me, "%s", strrchr(p, '/') + 1);
    strcat(p, "/sounds.rec");
    fn(p, arg);
    snprintf(p, sizeof p, "%s/Sync", root);
    DIR *d = opendir(p);
    for (struct dirent *e; d && (e = readdir(d));) {
        if (e->d_name[0] == '.' || strlen(e->d_name) > 60 || !strcmp(e->d_name, me)) continue;
        snprintf(p, sizeof p, "%s/Sync/%s/sounds.rec", root, e->d_name);
        fn(p, arg);
    }
    if (d) closedir(d);
    return true;
}
static void take(const char *file, void *arg) { (void)arg; if (s.devs < DEVICES) s.path[s.devs++] = strdup(file); }

typedef struct { bool own; uint64_t bytes; } sizes_t;
static void add_size(const char *file, void *arg)
{
    sizes_t *z = arg;
    bf_t *f = z->own ? NULL : bf_open(file, BF_READ);        /* the first is this one's */
    z->own = false;
    if (!f) return;
    z->bytes += bf_size(f);
    bf_close(f);
}
uint64_t sounds_others(const char *root) { sizes_t z = { .own = true }; each_dir(root, add_size, &z); return z.bytes; }
static _Atomic uint32_t s_arrivals;
void     sounds_arrived(void) { s_arrivals++; }
uint32_t sounds_arrivals(void) { return s_arrivals; }

bool sounds_open(const char *root)
{
    if (s.open) return true;
    uint8_t *buf = malloc(PIECE);
    if (!buf || !each_dir(root, take, NULL)) { free(buf); return false; }
    s.open = true;
    bool ok = true;
    for (int i = 0; ok && i < s.devs; i++) ok = s.path[i] && read_one(i, buf);
    free(buf);
    if (!ok) { sounds_close(); return false; }
    qsort(s.e, s.n, sizeof *s.e, in_order);
    uint32_t n = 0;
    for (uint32_t i = 0; i < s.n; i++) if (i + 1 == s.n || s.e[i].song != s.e[i + 1].song) s.e[n++] = s.e[i];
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
int sounds_devices(uint64_t who[SOUNDS_DEVICES], int *me)
{
    uint64_t mine = 0;
    int n = 0;
    for (int i = 0; i < s.devs; i++) {
        if (i && !s.wrote[i]) continue;
        const char *end = strrchr(s.path[i], '/'), *c = end;
        while (c[-1] != '/') c--;                            /* the name of its folder */
        uint64_t h = 14695981039346656037u;
        for (; c < end; c++) h = (h ^ (uint8_t)*c) * 1099511628211u;
        if (!i) mine = h;
        int k = n++;
        for (; k && who[k - 1] > h; k--) who[k] = who[k - 1];
        who[k] = h;
    }
    for (int i = 0; i < n; i++) if (who[i] == mine) *me = i;
    return n;
}

static const entry_t *find(uint64_t song, uint16_t model)
{
    const uint32_t i = place(song);
    return i < s.n && s.e[i].song == song && s.e[i].model == model ? &s.e[i] : NULL;
}
bool sounds_has(uint64_t song, uint16_t model, bool *none)
{
    const entry_t *e = find(song, model);
    if (e && none) *none = !e->size;
    return e != NULL;
}

uint8_t *sounds_get(uint64_t song, uint16_t model)
{
    const entry_t *e = find(song, model);
    if (!e || !e->size) return NULL;
    head_t h;
    uint8_t *rec = malloc(e->size);
    bf_t *f = rec ? bf_open(s.path[e->dev], BF_READ) : NULL;
    const bool ok = f && !bf_seek(f, e->at) && bf_read(f, &h, sizeof h) == sizeof h && good(&h) && library_song_now(h.song) == song && h.size == e->size
        && bf_read(f, rec, h.size) == h.size && sum_of(rec, h.size) == h.sum && songparts_record_ok(rec, h.size);
    if (f) bf_close(f);
    if (ok) return rec;
    free(rec);
    return NULL;
}

bool sounds_add(uint64_t song, uint32_t ms, uint16_t model, const uint8_t *rec, size_t size)
{
    if (!s.open || !song || size > MOST || (size && !songparts_record_ok(rec, size))) return false;
    uint32_t i = place(song);
    const bool is = i < s.n && s.e[i].song == song;
    if (!is && !room()) return false;
    bf_t *f = bf_open(s.path[0], BF_UPDATE);
    if (!f) f = bf_open(s.path[0], BF_CREATE);
    if (!f) return false;
    head_t h = { .mark = MARK, .ms = ms, .song = song, .size = (uint32_t)size, .model = model, .sum = sum_of(rec, size) };
    h.check = sum_of(&h, offsetof(head_t, check));
    const uint64_t at = bf_size(f);
    /* only added to, also after a write that failed: what other devices have of the file stays as it is */
    bool ok = at < UINT32_MAX - MOST && !bf_seek(f, at) && bf_write(f, &h, sizeof h) == sizeof h && bf_write(f, rec, size) == size && !bf_sync(f);
    ok = !bf_close(f) && ok;
    if (!ok) return false;
    if (!is) { memmove(s.e + i + 1, s.e + i, (s.n - i) * sizeof *s.e); s.n++; }
    s.e[i] = (entry_t){ song, (uint32_t)at, (uint32_t)size, model, 0 };
    return true;
}
