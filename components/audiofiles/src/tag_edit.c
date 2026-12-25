#include "audiofiles/tag_edit.h"
#include "audiofiles/bigfile.h"
#include "audiofiles/media_read.h"
#include "audiofiles/flac_file.h"
#include "audiofiles/mp3_writer.h"
#include "audiofiles/ogg_opus_writer.h"
#include "audiofiles/wav_file.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include <sys/stat.h>
#define FNV64_INIT 0xcbf29ce484222325ULL
static uint64_t fnv1a64(uint64_t h, const void *data, size_t len)
{
    const uint8_t *p = data;
    for (size_t i = 0; i < len; i++) { h ^= p[i]; h *= 0x100000001b3ULL; }
    return h;
}
static bool exists(const char *path) { struct stat st; return stat(path, &st) == 0; }

#define PART_MAX (8u * 1024 * 1024)         /* tags with a cover are far smaller */

/* ---- what is to be written ---- */
#define PATCHES 2
typedef struct {
    int      n;
    struct { uint64_t at; uint8_t *p; uint32_t len; } w[PATCHES];
    uint64_t size;                          /* of the file afterwards */
} plan_t;

static void plan_free(plan_t *p) { for (int i = 0; i < p->n; i++) free(p->w[i].p); p->n = 0; }
static void plan_add(plan_t *p, uint64_t at, uint8_t *b, size_t len) { p->w[p->n].at = at; p->w[p->n].p = b; p->w[p->n++].len = (uint32_t)len; }

typedef struct { uint8_t *p; size_t n, cap; bool bad; } out_t;
static void put(out_t *o, const void *p, size_t n)
{
    if (o->bad) return;
    if (o->n + n > o->cap) {
        size_t cap = (o->n + n) * 2;
        uint8_t *t = realloc(o->p, cap);
        if (!t) { o->bad = true; return; }
        o->p = t;
        o->cap = cap;
    }
    if (n) memcpy(o->p + o->n, p, n);
    o->n += n;
}
static uint32_t rl(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t rb(const uint8_t *p) { return p[3] | (uint32_t)p[2] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[0] << 24; }
static void wl(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static void wb(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (24 - 8 * i)); }

static uint8_t *part(bf_t *f, uint64_t at, uint64_t len)
{
    uint8_t *b = len && len <= PART_MAX ? malloc((size_t)len) : NULL;
    if (b && (bf_seek(f, at) || bf_read(f, b, (size_t)len) != len)) { free(b); b = NULL; }
    return b;
}

/* ---- the comments of Opus and FLAC ---- */
static void comment(out_t *o, const char *key, const char *v, uint32_t *count)
{
    if (!v[0]) return;
    uint8_t l[4];
    wl(l, (uint32_t)(strlen(key) + strlen(v)));
    put(o, l, 4);
    put(o, key, strlen(key));
    put(o, v, strlen(v));
    ++*count;
}

/* the same with another title and place */
static bool comments(out_t *o, const uint8_t *t, size_t n, const char *title, const char *place)
{
    static const char kt[] = "TITLE=", kp[] = "LOCATION=";
    if (n < 8 || rl(t) > n - 8) return false;
    size_t p = 4 + rl(t);
    const uint32_t count = rl(t + p);
    put(o, t, p);
    const size_t count_at = o->n;
    uint32_t made = 0;
    put(o, "\0\0\0", 4);
    comment(o, kt, title, &made);
    comment(o, kp, place, &made);
    p += 4;
    for (uint32_t i = 0; i < count; i++) {
        if (p + 4 > n || rl(t + p) > n - p - 4) return false;
        const uint32_t l = rl(t + p);
        const char *c = (const char *)t + p + 4;
        if (!(l >= sizeof kt - 1 && !strncasecmp(c, kt, sizeof kt - 1)) && !(l >= sizeof kp - 1 && !strncasecmp(c, kp, sizeof kp - 1))) {
            put(o, t + p, 4 + l);
            made++;
        }
        p += 4 + l;
    }
    if (!o->bad) wl(o->p + count_at, made);
    return !o->bad;
}

static te_result_t plan_opus(bf_t *f, plan_t *pl, const char *title, const char *place)
{
    uint64_t at = 0;
    size_t len = 0, have = 0;
    uint8_t *tags = oo_tags_read(f, &at, &len);
    if (!tags) return TE_NOT_OURS;
    out_t o = { 0 };
    te_result_t rc = TE_NOT_OURS;
    if (len > 8 && !memcmp(tags, "OpusTags", 8)) {
        put(&o, tags, 8);
        if (comments(&o, tags + 8, len - 8, title, place) && o.n <= len) {
            memset(tags, 0, len);                   /* what is left over is room for the next time */
            memcpy(tags, o.p, o.n);
            uint8_t *pages = oo_tags_pages(f, tags, len, &have);
            if (pages) { plan_add(pl, at, pages, have); rc = TE_OK; }
            else rc = TE_ERROR;
        }
    }
    if (o.bad) rc = TE_ERROR;
    free(o.p);
    free(tags);
    return rc;
}

static te_result_t plan_mp3(bf_t *f, plan_t *pl, const char *title, const char *place)
{
    uint8_t *t = part(f, 0, MP3W_TAG);
    if (!t) return TE_ERROR;
    if (!mp3w_retag(t, title, place)) { free(t); return TE_NOT_OURS; }
    plan_add(pl, 0, t, MP3W_TAG);
    return TE_OK;
}

static te_result_t plan_flac(bf_t *f, plan_t *pl, const char *title, const char *place)
{
    flac_info_t fi;
    if (flac_parse(f, &fi) || fi.tags_at < 8 || !fi.tags_len || fi.start <= fi.tags_at) return TE_NOT_OURS;
    const uint64_t from = fi.tags_at - 4;                                 /* that block and all after it */
    uint8_t *b = part(f, from, fi.start - from);
    const size_t n = (size_t)(fi.start - from);
    if (!b) return TE_ERROR;
    out_t o = { 0 };
    bool ok = true, last = false;
    size_t last_at = 0;
    for (size_t p = 0; ok && !last;) {
        if (p + 4 > n) { ok = false; break; }
        const uint8_t type = b[p] & 0x7F;
        const size_t l = rb(b + p) & 0xFFFFFF;
        last = b[p] & 0x80;
        if (l > n - p - 4) { ok = false; break; }
        if (type != 1) {                                                  /* the room is counted again below */
            const size_t head = last_at = o.n;
            put(&o, "\0\0\0", 4);
            if (type == 4) ok = comments(&o, b + p + 4, l, title, place);
            else put(&o, b + p + 4, l);
            if (ok && !o.bad) { wb(o.p + head, (uint32_t)(o.n - head - 4)); o.p[head] = type; }
        }
        p += 4 + l;
    }
    ok = ok && !o.bad && (o.n == n || o.n + 4 <= n);
    if (ok) {
        memset(b, 0, n);
        memcpy(b, o.p, o.n);
        if (o.n == n) b[last_at] |= 0x80;
        else { wb(b + o.n, (uint32_t)(n - o.n - 4)); b[o.n] = 0x80 | 1; }
        plan_add(pl, from, b, n);
    } else free(b);
    const bool bad = o.bad;
    free(o.p);
    return ok ? TE_OK : bad ? TE_ERROR : TE_NOT_OURS;
}

/* ---- .m4a: moov is the last box, udta the last in it ---- */
static size_t box(const uint8_t *b, size_t p, size_t end, const char *type)       /* where it starts, 0 = not there */
{
    while (p + 8 <= end) {
        const uint32_t l = rb(b + p);
        if (l < 8 || l > end - p) return 0;
        if (!memcmp(b + p + 4, type, 4)) return p;
        p += l;
    }
    return 0;
}

static size_t open_box(out_t *o, const char *type) { const size_t at = o->n; put(o, "\0\0\0", 4); put(o, type, 4); return at; }
static void shut_box(out_t *o, size_t at) { if (!o->bad) wb(o->p + at, (uint32_t)(o->n - at)); }
static void data_box(out_t *o, const char *v) { const size_t d = open_box(o, "data"); put(o, "\0\0\0\1\0\0\0", 8); put(o, v, strlen(v)); shut_box(o, d); }

static bool is_place(const uint8_t *b, size_t p, size_t end)
{
    const size_t n = box(b, p + 8, end, "name");
    return n && rb(b + n) == 12 + 5 && !memcmp(b + n + 12, "place", 5);
}

static te_result_t plan_m4a(bf_t *f, plan_t *pl, const char *title, const char *place)
{
    const uint64_t size = bf_size(f);
    uint64_t at = 0;
    uint8_t h[8];
    for (;;) {
        if (bf_seek(f, at) || bf_read(f, h, 8) != 8 || rb(h) < 8) return TE_NOT_OURS;
        if (!memcmp(h + 4, "moov", 4)) break;
        at += rb(h);
    }
    const uint32_t len = rb(h);
    if (at + len != size) return TE_NOT_OURS;
    uint8_t *m = part(f, at, len);
    if (!m) return TE_ERROR;
    te_result_t rc = TE_NOT_OURS;
    out_t o = { 0 };
    const size_t udta = box(m, 8, len, "udta");
    const size_t meta = udta && udta + rb(m + udta) == len ? box(m, udta + 8, len, "meta") : 0;
    const size_t mend = meta ? meta + rb(m + meta) : 0, ilst = meta ? box(m, meta + 12, mend, "ilst") : 0;
    if (ilst && mend == len && ilst + rb(m + ilst) == mend) {
        const size_t u = open_box(&o, "udta"), me = open_box(&o, "meta");
        put(&o, m + meta + 8, ilst - meta - 8);                           /* its version, hdlr */
        const size_t il = open_box(&o, "ilst");
        size_t it = open_box(&o, "\xA9nam");
        data_box(&o, title);
        shut_box(&o, it);
        if (place[0]) {
            it = open_box(&o, "----");
            size_t s = open_box(&o, "mean"); put(&o, "\0\0\0", 4); put(&o, "com.tapedeck", 12); shut_box(&o, s);
            s = open_box(&o, "name"); put(&o, "\0\0\0", 4); put(&o, "place", 5); shut_box(&o, s);
            data_box(&o, place);
            shut_box(&o, it);
        }
        size_t p = ilst + 8;
        while (p + 8 <= mend && rb(m + p) >= 8 && rb(m + p) <= mend - p) {
            const size_t l = rb(m + p);
            if (memcmp(m + p + 4, "\xA9nam", 4) && !(!memcmp(m + p + 4, "----", 4) && is_place(m, p, p + l))) put(&o, m + p, l);
            p += l;
        }
        shut_box(&o, il); shut_box(&o, me); shut_box(&o, u);
        uint8_t *l = malloc(4);
        if (o.bad || !l) { rc = TE_ERROR; free(l); }
        else if (p == mend) {
            wb(l, (uint32_t)(udta + o.n));
            plan_add(pl, at, l, 4);
            plan_add(pl, at + udta, o.p, o.n);
            pl->size = at + udta + o.n;
            o.p = NULL;
            rc = TE_OK;
        } else free(l);
    }
    free(o.p);
    free(m);
    return rc;
}

/* ---- .wav: LIST/INFO is the last chunk ---- */
static void info(out_t *o, const char *id, const char *v)
{
    if (!v[0]) return;
    uint8_t l[4];
    const size_t n = strlen(v) + 1;
    wl(l, (uint32_t)n);
    put(o, id, 4);
    put(o, l, 4);
    put(o, v, n);
    if (n & 1) put(o, "", 1);
}

static te_result_t plan_wav(bf_t *f, plan_t *pl, const char *title, const char *place)
{
    wav_info_t wi;
    if (wav_parse(f, &wi)) return TE_NOT_OURS;
    const uint64_t data = wi.frames * wav_frame_bytes(&wi.fmt), at = wi.data_off + data + (data & 1), size = bf_size(f);
    uint8_t h[24];
    if (at + 12 > size || size - at > PART_MAX || bf_seek(f, 0) || bf_read(f, h, 24) != 24) return TE_NOT_OURS;
    const bool big = !memcmp(h, "RF64", 4);
    if (big && memcmp(h + 12, "ds64", 4)) return TE_NOT_OURS;
    uint8_t *b = part(f, at, size - at);
    if (!b) return TE_ERROR;
    const size_t n = (size_t)(size - at);
    out_t o = { 0 };
    te_result_t rc = TE_NOT_OURS;
    if (!memcmp(b, "LIST", 4) && rl(b + 4) == n - 8 && !memcmp(b + 8, "INFO", 4)) {
        put(&o, b, 12);
        info(&o, "INAM", title);
        info(&o, "ILOC", place);
        size_t p = 12;
        while (p + 8 <= n && rl(b + p + 4) <= n - p - 8) {
            const size_t l = 8 + rl(b + p + 4) + (rl(b + p + 4) & 1);
            if (l > n - p) break;
            if (memcmp(b + p, "INAM", 4) && memcmp(b + p, "ILOC", 4)) put(&o, b + p, l);
            p += l;
        }
        const uint64_t riff = at + o.n - 8;
        uint8_t *s = malloc(8);
        if (o.bad || !s) { rc = TE_ERROR; free(s); }
        else if (p == n && (big || riff < 0xFFFFFFFFu)) {
            wl(o.p + 4, (uint32_t)(o.n - 8));
            wl(s, (uint32_t)riff);
            wl(s + 4, (uint32_t)(riff >> 32));
            plan_add(pl, big ? 20 : 4, s, big ? 8 : 4);
            plan_add(pl, at, o.p, o.n);
            pl->size = at + o.n;
            o.p = NULL;
            rc = TE_OK;
        } else free(s);
    }
    free(o.p);
    free(b);
    return rc;
}

/* ---- the journal: head, bytes, a sum over everything ---- */
#define MAGIC 0x45544454u               /* "TDTE" */
typedef struct {
    uint32_t magic, n;
    uint64_t size;
    struct { uint64_t at; uint32_t len, zero; } w[PATCHES];
    char     path[256];
} head_t;

static bool journal_write(const char *journal, const char *path, const plan_t *p)
{
    head_t h = { .magic = MAGIC, .n = (uint32_t)p->n, .size = p->size };
    if (strlen(path) >= sizeof h.path) return false;
    strcpy(h.path, path);
    for (int i = 0; i < p->n; i++) { h.w[i].at = p->w[i].at; h.w[i].len = p->w[i].len; }
    FILE *f = fopen(journal, "wb");
    if (!f) return false;
    uint64_t sum = fnv1a64(FNV64_INIT, &h, sizeof h);
    bool ok = fwrite(&h, sizeof h, 1, f) == 1;
    for (int i = 0; ok && i < p->n; i++) {
        ok = fwrite(p->w[i].p, 1, p->w[i].len, f) == p->w[i].len;
        sum = fnv1a64(sum, p->w[i].p, p->w[i].len);
    }
    ok = ok && fwrite(&sum, sizeof sum, 1, f) == 1;
    if (fflush(f) != 0 || fsync(fileno(f)) != 0) ok = false;
    if (fclose(f) != 0) ok = false;
    if (!ok) remove(journal);
    return ok;
}

static bool carry_out(bf_t *f, const plan_t *p)
{
    bool ok = true;
    for (int i = 0; ok && i < p->n; i++) ok = bf_seek(f, p->w[i].at) == 0 && bf_write(f, p->w[i].p, p->w[i].len) == p->w[i].len;
    if (ok && p->size < bf_size(f)) ok = bf_truncate(f, p->size) == 0;
    return bf_sync(f) == 0 && ok;
}

void tag_edit_resume(const char *journal)
{
    FILE *f = fopen(journal, "rb");
    if (!f) return;
    head_t h;
    plan_t p = { 0 };
    uint64_t sum, want;
    bool ok = fread(&h, sizeof h, 1, f) == 1 && h.magic == MAGIC && h.n >= 1 && h.n <= PATCHES && memchr(h.path, 0, sizeof h.path);
    sum = ok ? fnv1a64(FNV64_INIT, &h, sizeof h) : 0;
    for (uint32_t i = 0; ok && i < h.n; i++) {
        const uint32_t len = h.w[i].len;
        uint8_t *b = len && len <= PART_MAX ? malloc(len) : NULL;
        ok = b && fread(b, 1, len, f) == len;
        if (ok) sum = fnv1a64(sum, b, len);
        if (b) plan_add(&p, h.w[i].at, b, len);
    }
    ok = ok && fread(&want, sizeof want, 1, f) == 1 && want == sum;       /* half a journal: the file wasn't begun */
    fclose(f);
    bool done = true;
    if (ok) {
        p.size = h.size;
        bf_t *t = exists(h.path) ? bf_open(h.path, BF_UPDATE) : NULL;
        if (t) { done = carry_out(t, &p); if (bf_close(t)) done = false; }
        else done = !exists(h.path);
    }
    plan_free(&p);
    if (done) remove(journal);
}

te_result_t tag_edit(const char *path, const char *journal, const char *title, const char *place)
{
    media_info_t *mi = malloc(sizeof *mi);
    if (!mi) return TE_ERROR;
    const bool readable = title[0] && media_probe(path, mi) == 0, ours = readable && mi->ours;
    const media_fmt_t fmt = readable ? mi->fmt : MF_UNKNOWN;
    free(mi);
    if (!ours) return TE_NOT_OURS;
    char t[TE_NAME], pl[TE_PLACE];
    snprintf(t, sizeof t, "%s", title);
    snprintf(pl, sizeof pl, "%s", place);
    if (exists(journal)) tag_edit_resume(journal);
    if (exists(journal)) return TE_BUSY;                               /* the one before isn't finished */
    bf_t *f = bf_open(path, BF_UPDATE);
    if (!f) return TE_BUSY;
    plan_t p = { .size = bf_size(f) };
    te_result_t rc = fmt == MF_OPUS ? plan_opus(f, &p, t, pl) : fmt == MF_FLAC ? plan_flac(f, &p, t, pl)
                   : fmt == MF_M4A || fmt == MF_ALAC ? plan_m4a(f, &p, t, pl) : fmt == MF_WAV ? plan_wav(f, &p, t, pl)
                   : fmt == MF_MP3 ? plan_mp3(f, &p, t, pl) : TE_NOT_OURS;
    if (rc == TE_OK && !journal_write(journal, path, &p)) rc = TE_ERROR;
    bool wrote = false;
    if (rc == TE_OK) wrote = carry_out(f, &p);
    if (bf_close(f)) wrote = false;
    if (rc == TE_OK) { if (wrote) remove(journal); else rc = TE_ERROR; }  /* the journal stays: tried again */
    plan_free(&p);
    return rc;
}
