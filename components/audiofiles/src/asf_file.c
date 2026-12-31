#include "audiofiles/asf_file.h"
#include <stdlib.h>
#include <string.h>

#define PACKET_MAX 65536u
#define OBJECT_MAX 65536u
#define TEXT_MAX   2048u          /* bytes of a name that are looked at */

static uint32_t le16(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return le16(p) | le16(p + 2) << 16; }
static uint64_t le64(const uint8_t *p) { return le32(p) | (uint64_t)le32(p + 4) << 32; }
static bool rd(bf_t *f, uint64_t at, void *b, size_t n) { return !bf_seek(f, at) && bf_read(f, b, n) == n; }

/* as they are in a file */
#define GUID(name, ...) static const uint8_t name[16] = { __VA_ARGS__ }
GUID(G_HEADER,   0x30, 0x26, 0xB2, 0x75, 0x8E, 0x66, 0xCF, 0x11, 0xA6, 0xD9, 0x00, 0xAA, 0x00, 0x62, 0xCE, 0x6C);
GUID(G_DATA,     0x36, 0x26, 0xB2, 0x75, 0x8E, 0x66, 0xCF, 0x11, 0xA6, 0xD9, 0x00, 0xAA, 0x00, 0x62, 0xCE, 0x6C);
GUID(G_FILE,     0xA1, 0xDC, 0xAB, 0x8C, 0x47, 0xA9, 0xCF, 0x11, 0x8E, 0xE4, 0x00, 0xC0, 0x0C, 0x20, 0x53, 0x65);
GUID(G_STREAM,   0x91, 0x07, 0xDC, 0xB7, 0xB7, 0xA9, 0xCF, 0x11, 0x8E, 0xE6, 0x00, 0xC0, 0x0C, 0x20, 0x53, 0x65);
GUID(G_SOUND,    0x40, 0x9E, 0x69, 0xF8, 0x4D, 0x5B, 0xCF, 0x11, 0xA8, 0xFD, 0x00, 0x80, 0x5F, 0x5C, 0x44, 0x2B);
GUID(G_SPREAD,   0x50, 0xCD, 0xC3, 0xBF, 0x8F, 0x61, 0xCF, 0x11, 0x8B, 0xB2, 0x00, 0xAA, 0x00, 0xB4, 0xE2, 0x20);
GUID(G_ABOUT,    0x33, 0x26, 0xB2, 0x75, 0x8E, 0x66, 0xCF, 0x11, 0xA6, 0xD9, 0x00, 0xAA, 0x00, 0x62, 0xCE, 0x6C);
GUID(G_MORE,     0x40, 0xA4, 0xD0, 0xD2, 0x07, 0xE3, 0xD2, 0x11, 0x97, 0xF0, 0x00, 0xA0, 0xC9, 0x5E, 0xA8, 0x50);
GUID(G_EXTRA,    0xB5, 0x03, 0xBF, 0x5F, 0x2E, 0xA9, 0xCF, 0x11, 0x8E, 0xE3, 0x00, 0xC0, 0x0C, 0x20, 0x53, 0x65);
GUID(G_LIBRARY,  0x94, 0x1C, 0x23, 0x44, 0x98, 0x94, 0xD1, 0x49, 0xA1, 0x41, 0x1D, 0x13, 0x4E, 0x45, 0x70, 0x54);
GUID(G_LOCK,     0xFB, 0xB3, 0x11, 0x22, 0x23, 0xBD, 0xD2, 0x11, 0xB4, 0xB7, 0x00, 0xA0, 0xC9, 0x55, 0xFC, 0x6E);
GUID(G_LOCK_NEW, 0x14, 0xE6, 0x8A, 0x29, 0x22, 0x26, 0x17, 0x4C, 0xB9, 0x35, 0xDA, 0xE0, 0x7E, 0xE9, 0x28, 0x9C);

/* ---- the header ---- */
typedef struct { bf_t *f; asf_t *a; uint64_t play; asf_text_t text; void *ctx; uint8_t *b; } head_t;

/* a name in UTF-16 is this one? */
static bool named(const uint8_t *u, size_t bytes, const char *name)
{
    size_t i = 0;
    for (; name[i]; i++) if (2 * i + 2 > bytes || u[2 * i] != (uint8_t)name[i] || u[2 * i + 1]) return false;
    return 2 * i >= bytes || (2 * i + 2 <= bytes && !u[2 * i] && !u[2 * i + 1]);
}
static size_t wide_len(const uint8_t *u, size_t bytes) { size_t i = 0; while (i + 2 <= bytes && (u[i] || u[i + 1])) i += 2; return i + 2 <= bytes ? i + 2 : bytes; }      /* with its 0 */

/* kind 0 text, 1 bytes, 2 yes or no, 3 32 bits, 4 64 bits, 5 16 bits */
static void one_value(head_t *h, const uint8_t *name, size_t name_len, uint32_t kind, uint64_t at, uint32_t len)
{
    static const char *const want[] = { "WM/AlbumTitle", "WM/TrackNumber", "WM/Track", "WM/Genre", "WM/Year" };
    if (named(name, name_len, "WM/Picture")) {               /* which side, length, kind and words in UTF-16, the picture */
        uint8_t p[512];
        const size_t n = len < sizeof p ? len : sizeof p;
        if (kind != 1 || n < 9 || !rd(h->f, at, p, n) || (h->a->cover && p[0] != 3)) return;
        const size_t a = wide_len(p + 5, n - 5), b = wide_len(p + 5 + a, n - 5 - a), skip = 5 + a + b;
        const uint32_t size = le32(p + 1);
        if (skip < len && size && size <= len - skip) { h->a->cover = at + skip; h->a->cover_len = size; }
        return;
    }
    if (named(name, name_len, "WM/Lyrics") && !kind && len > 2) { h->a->lyrics = at; h->a->lyrics_len = len; return; }
    for (size_t i = 0; h->text && i < sizeof want / sizeof *want; i++) {
        if (!named(name, name_len, want[i])) continue;
        const size_t n = len < TEXT_MAX ? len : TEXT_MAX;
        if (!rd(h->f, at, h->b, n)) return;
        if (!kind) h->text(h->ctx, want[i], h->b, n, 0, false);
        else if (kind == 3 || kind == 4 || kind == 5) h->text(h->ctx, want[i], NULL, 0, n >= 4 ? le32(h->b) : n >= 2 ? le16(h->b) : 0, true);
        return;
    }
}

static void objects(head_t *h, uint64_t at, uint64_t end, int deep)
{
    uint8_t b[96];
    for (int i = 0; i < 256 && at + 24 <= end && rd(h->f, at, b, 24); i++) {
        const uint64_t size = le64(b + 16), in = at + 24, stop = at + size;
        if (size < 24 || stop > end) return;
        uint8_t *g = b;
        if (!memcmp(g, G_FILE, 16)) {
            if (size >= 104 && rd(h->f, in, b, 80)) {
                h->play = le64(b + 40);
                h->a->preroll = le64(b + 56) > 600000 ? 600000 : le32(b + 56);
                h->a->packet = le32(b + 68) == le32(b + 72) ? le32(b + 68) : 0;
            }
        } else if (!memcmp(g, G_STREAM, 16)) {
            if (size >= 78 && !h->a->stream && rd(h->f, in, b, 54) && !memcmp(b, G_SOUND, 16)) {
                const uint32_t n = le32(b + 40), fixes = le32(b + 44);
                const bool spread = !memcmp(b + 16, G_SPREAD, 16);
                h->a->fmt_len = n < sizeof h->a->fmt ? (uint8_t)n : sizeof h->a->fmt;
                h->a->stream = b[48] & 127;
                h->a->locked |= (b[49] & 0x80) != 0;
                if (!rd(h->f, in + 54, h->a->fmt, h->a->fmt_len)) h->a->fmt_len = 0;
                h->a->span = 1;
                if (spread && fixes >= 5 && rd(h->f, in + 54 + n, b, 5) && b[0] > 1 && le16(b + 1) && le16(b + 3) && le16(b + 1) % le16(b + 3) == 0) {
                    h->a->span = b[0];
                    h->a->spread = (uint16_t)le16(b + 1);
                    h->a->piece = (uint16_t)le16(b + 3);
                }
            }
        } else if (!memcmp(g, G_ABOUT, 16)) {
            if (size >= 34 && h->text && rd(h->f, in, b, 10)) {
                uint64_t p = in + 10;
                for (int k = 0; k < 2; k++) {                /* title, author */
                    const uint32_t len = le16(b + 2 * k), n = len < TEXT_MAX ? len : TEXT_MAX;
                    if (p + len <= stop && rd(h->f, p, h->b, n)) h->text(h->ctx, k ? "Author" : "Title", h->b, n, 0, false);
                    p += len;
                }
            }
        } else if (!memcmp(g, G_MORE, 16) || !memcmp(g, G_LIBRARY, 16)) {
            const bool lib = g[0] == G_LIBRARY[0];
            uint64_t p = in + 2;
            uint32_t count = rd(h->f, in, b, 2) ? le16(b) : 0;
            for (; count && p + 12 <= stop; count--) {
                uint8_t name[96], v[12];
                uint32_t name_len, kind, len;
                if (!rd(h->f, p, v, lib ? 12 : 2)) break;
                name_len = le16(v + (lib ? 4 : 0));
                p += lib ? 12 : 2;
                const uint32_t n = name_len < sizeof name ? name_len : sizeof name;
                if (p + name_len > stop || !rd(h->f, p, name, n)) break;
                p += name_len;
                if (lib) { kind = le16(v + 6); len = le32(v + 8); }
                else { if (!rd(h->f, p, v, 4)) break; kind = le16(v); len = le16(v + 2); p += 4; }
                if (len > stop - p) break;
                if (name_len == n) one_value(h, name, n, kind, p, len);
                p += len;
            }
        } else if (!memcmp(g, G_EXTRA, 16)) {
            if (!deep && size >= 46) objects(h, in + 22, stop, 1);
        } else if (!memcmp(g, G_LOCK, 16) || !memcmp(g, G_LOCK_NEW, 16)) {
            h->a->locked = true;
        }
        at = stop;
    }
}

int asf_parse(bf_t *f, asf_t *a, uint64_t *ms, asf_text_t text, void *ctx)
{
    uint8_t b[50];
    memset(a, 0, sizeof *a);
    if (!rd(f, 0, b, 30) || memcmp(b, G_HEADER, 16)) return -1;
    const uint64_t head = le64(b + 16), all = bf_size(f);
    if (head < 30 || head > all) return -1;
    head_t h = { f, a, 0, text, ctx, malloc(TEXT_MAX) };
    if (!h.b) return -1;
    objects(&h, 30, head, 0);
    free(h.b);
    if (!a->stream || a->fmt_len < 18 || a->packet < 32 || a->packet > PACKET_MAX || !rd(f, head, b, 50) || memcmp(b, G_DATA, 16)) return -1;
    a->data = head + 50;
    const uint64_t there = all > a->data ? (all - a->data) / a->packet : 0, said = le64(b + 40);
    a->packets = (uint32_t)(said && said < there ? said : there > UINT32_MAX ? UINT32_MAX : there);
    *ms = h.play / 10000 > a->preroll ? h.play / 10000 - a->preroll : 0;
    return a->packets ? 0 : -1;
}

/* ---- the packets ---- */
int asf_start(asf_reader_t *r, bf_t *f, const asf_t *a)
{
    memset(r, 0, sizeof *r);
    r->f = f;
    r->a = a;
    return (r->pkt = malloc(a->packet)) ? 0 : -1;
}
void asf_stop(asf_reader_t *r) { free(r->pkt); free(r->obj); r->pkt = r->obj = NULL; }

/* a number whose length is said elsewhere: 0, 1, 2 or 4 bytes */
static bool number(asf_reader_t *r, int kind, uint32_t *v)
{
    static const uint8_t len[4] = { 0, 1, 2, 4 };
    const uint32_t n = len[kind & 3];
    *v = 0;
    if (r->at + n > r->end) return false;
    for (uint32_t i = 0; i < n; i++) *v |= (uint32_t)r->pkt[r->at + i] << (8 * i);
    r->at += n;
    return true;
}

/* 1; 0: the end. One that is damaged has nothing in it */
static int packet(asf_reader_t *r)
{
    r->at = r->end = r->sub_end = 0;
    r->left = 0;
    if (r->next >= r->a->packets || !rd(r->f, r->a->data + (uint64_t)r->next * r->a->packet, r->pkt, r->a->packet)) return 0;
    r->next++;
    r->end = r->a->packet;
    if (r->pkt[0] & 0x80) r->at = (r->pkt[0] & 0x60) ? r->end : 1u + (r->pkt[0] & 15);
    if (r->at + 8 > r->end) { r->end = 0; return 1; }
    const uint8_t kinds = r->pkt[r->at++];
    r->prop = r->pkt[r->at++];
    uint32_t len, no, pad;
    if (!number(r, kinds >> 5, &len) || !number(r, kinds >> 1, &no) || !number(r, kinds >> 3, &pad) || r->at + 7 > r->end) { r->end = 0; return 1; }
    r->at += 6;                                              /* when it is to be sent, and for how long */
    r->many = kinds & 1;
    r->left = 1;
    if (r->many) { r->left = r->pkt[r->at] & 63; r->len_kind = r->pkt[r->at++] >> 6; }
    if (!len || len > r->a->packet) len = r->a->packet;
    r->end = pad < len && len - pad > r->at ? len - pad : 0;
    return 1;
}

/* A block that is spread over several: each piece back to where it belongs */
static bool gather(asf_reader_t *r)
{
    const asf_t *a = r->a;
    if (a->span < 2) return true;
    const uint32_t n = (uint32_t)a->spread * a->span, pieces = a->spread / a->piece;
    if (r->size != n || pieces < 2) return true;
    uint8_t *to = malloc(r->cap);
    if (!to) return false;
    for (uint32_t i = 0; i < n / a->piece; i++) memcpy(to + i * a->piece, r->obj + (i / a->span + i % a->span * pieces) * a->piece, a->piece);
    free(r->obj);
    r->obj = to;
    return true;
}

static bool room(asf_reader_t *r, uint32_t n)
{
    if (n <= r->cap) return true;
    uint8_t *b = realloc(r->obj, n);
    if (!b) return false;
    r->obj = b;
    r->cap = n;
    return true;
}

/* Until some blocks that belong together are whole. 1, 0 at the end, -1: no memory */
static int object(asf_reader_t *r)
{
    r->size = r->have = r->given = 0;
    for (;;) {
        if (r->at < r->sub_end) {                            /* a small one: its length in a byte, and itself */
            const uint32_t n = r->pkt[r->at++];
            if (!n || r->at + n > r->sub_end) { r->at = r->sub_end; continue; }
            if (!room(r, n)) return -1;
            memcpy(r->obj, r->pkt + r->at, n);
            r->at += n;
            r->time = r->sub_time;
            r->sub_time += r->sub_step;
            r->size = r->have = n;
            return 1;
        }
        if (r->left <= 0 || r->at + 1 > r->end) {
            if (!packet(r)) return 0;
            continue;
        }
        r->left--;
        const uint8_t stream = r->pkt[r->at++] & 127;
        uint32_t no, from, more, len;
        if (!number(r, r->prop >> 4, &no) || !number(r, r->prop >> 2, &from) || !number(r, r->prop, &more)) { r->end = 0; continue; }
        if (more == 1) {                                     /* small ones: from is their time */
            if (r->at >= r->end) { r->end = 0; continue; }
            r->sub_step = r->pkt[r->at++];
            r->sub_time = from;
            if (!r->many) len = r->end - r->at;
            else if (!number(r, r->len_kind, &len) || len > r->end - r->at) { r->end = 0; continue; }
            if (stream == r->a->stream) r->sub_end = r->at + len; else r->at += len;
            continue;
        }
        if (more > r->end - r->at) { r->end = 0; continue; }
        const uint32_t size = more >= 8 ? le32(r->pkt + r->at) : 0, time = more >= 8 ? le32(r->pkt + r->at + 4) : 0;
        r->at += more;
        if (!r->many) len = r->end - r->at;
        else if (!number(r, r->len_kind, &len) || len > r->end - r->at) { r->end = 0; continue; }
        const uint8_t *data = r->pkt + r->at;
        r->at += len;
        if (stream != r->a->stream || !size || size > OBJECT_MAX || !len) continue;
        if (!from) { r->size = size; r->have = 0; r->no = no; r->time = time; }
        if (r->size != size || r->no != no || from != r->have || len > size - from) { r->size = r->have = 0; continue; }     /* its beginning is missing */
        if (!room(r, size)) return -1;
        memcpy(r->obj + from, data, len);
        r->have += len;
        if (r->have == size) return gather(r) ? 1 : -1;
    }
}

int asf_block(asf_reader_t *r, uint32_t align, const uint8_t **block, uint32_t *ms)
{
    *ms = UINT32_MAX;
    while (r->given + align > r->have || r->have != r->size || !r->size) {
        const int k = object(r);
        if (k != 1) return k;
        *ms = r->time > r->a->preroll ? r->time - r->a->preroll : 0;
    }
    *block = r->obj + r->given;
    r->given += align;
    return 1;
}

/* The time of the first block that begins in packet n. false: none does */
static bool time_of(asf_reader_t *r, uint32_t n, uint32_t *ms)
{
    r->next = n;
    r->left = 0;
    r->at = r->end = r->sub_end = 0;
    if (!packet(r)) return false;
    for (; r->left > 0 && r->at < r->end; r->left--) {
        const uint8_t stream = r->pkt[r->at++] & 127;
        uint32_t no, from, more, len;
        if (!number(r, r->prop >> 4, &no) || !number(r, r->prop >> 2, &from) || !number(r, r->prop, &more)) return false;
        const bool small = more == 1;
        if (more > r->end - r->at) return false;
        const uint32_t time = small ? from : more >= 8 ? le32(r->pkt + r->at + 4) : 0;
        r->at += more;
        if (!r->many) len = r->end - r->at;
        else if (!number(r, r->len_kind, &len) || len > r->end - r->at) return false;
        r->at += len;
        if (stream != r->a->stream || (!small && (from || more < 8))) continue;
        *ms = time > r->a->preroll ? time - r->a->preroll : 0;
        return true;
    }
    return false;
}

int asf_seek(asf_reader_t *r, uint32_t want)
{
    uint32_t lo = 0, hi = r->a->packets;                     /* lo is good, hi isn't */
    while (hi - lo > 1) {
        const uint32_t mid = lo + (hi - lo) / 2;
        uint32_t ms = 0, k = mid;
        while (k < hi && k < mid + 16 && !time_of(r, k, &ms)) k++;
        if (k < hi && k < mid + 16 && ms <= want) lo = k; else hi = mid;
    }
    r->next = lo;
    r->left = 0;
    r->at = r->end = r->sub_end = 0;
    r->size = r->have = r->given = 0;
    return 0;
}
