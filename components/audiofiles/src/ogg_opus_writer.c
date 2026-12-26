#include "audiofiles/ogg_opus_writer.h"
#include "audiofiles/bigfile.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define PAGE_TARGET   4096          /* flush an audio page once its body reaches this */
#define MAX_LACING    255
#define HDR_PAGE0_LEN (27 + 1 + 19) /* OpusHead page is always 47 bytes */
#define VENDOR        "Tape Deck (libopus)"

struct oo_writer {
    bf_t    *f;
    char    *path;
    uint32_t serial, seq;
    uint8_t  channels;
    uint16_t pre_skip;
    size_t   head_len;              /* the OpusHead page */
    size_t   tags_len;              /* padded OpusTags packet size */
    uint64_t granule;               /* 48 kHz samples incl. pre-skip at the end of the last packet */
    uint64_t audio_bytes;
    bool     io_error;
    int64_t  last_page_off;         /* -1 until the first audio page */
    /* page under construction */
    uint8_t  lacing[MAX_LACING];
    int      nlacing;
    uint8_t *body;
    size_t   body_len, body_cap;
};

/* ---- little helpers -------------------------------------------------------------- */
static uint32_t s_crc[256];
static void crc_init(void)
{
    if (s_crc[1]) return;
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t r = i << 24;
        for (int j = 0; j < 8; j++) r = (r & 0x80000000u) ? (r << 1) ^ 0x04C11DB7u : r << 1;
        s_crc[i] = r;
    }
}
static uint32_t crc_update(uint32_t c, const uint8_t *p, size_t n)
{
    while (n--) c = (c << 8) ^ s_crc[((c >> 24) ^ *p++) & 0xFF];
    return c;
}
static void le16(uint8_t *p, uint16_t v) { p[0] = v; p[1] = v >> 8; }
static void le32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = v >> (8 * i); }
static void le64(uint8_t *p, uint64_t v) { for (int i = 0; i < 8; i++) p[i] = v >> (8 * i); }
static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t rd64(const uint8_t *p) { return rd32(p) | (uint64_t)rd32(p + 4) << 32; }
static void be32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }

/* Writes one page. flags: 1 = continued packet, 2 = BOS, 4 = EOS. */
static int write_page(bf_t *f, uint32_t serial, uint32_t seq, uint8_t flags, uint64_t granule,
                      const uint8_t *lacing, int nlacing, const uint8_t *body, size_t body_len)
{
    uint8_t h[27 + MAX_LACING];
    memcpy(h, "OggS", 4);
    h[4] = 0;
    h[5] = flags;
    le64(h + 6, granule);
    le32(h + 14, serial);
    le32(h + 18, seq);
    le32(h + 22, 0);
    h[26] = (uint8_t)nlacing;
    memcpy(h + 27, lacing, nlacing);
    uint32_t c = crc_update(0, h, 27 + nlacing);
    c = crc_update(c, body, body_len);
    le32(h + 22, c);
    if (bf_write(f, h, 27 + nlacing) != (size_t)(27 + nlacing)) return -1;
    if (body_len && bf_write(f, body, body_len) != body_len) return -1;
    return 0;
}

/* Writes a whole packet as its own run of pages (header packets). Returns pages used, -1 on error. */
static int write_packet_pages(bf_t *f, uint32_t serial, uint32_t seq0, uint8_t first_flags,
                              const uint8_t *pkt, size_t len)
{
    size_t total_lacing = len / 255 + 1;
    size_t done = 0, lace_done = 0;
    int pages = 0;
    uint8_t lacing[MAX_LACING];
    while (lace_done < total_lacing) {
        int n = (int)((total_lacing - lace_done) > MAX_LACING ? MAX_LACING : total_lacing - lace_done);
        size_t body = 0;
        for (int i = 0; i < n; i++) {
            size_t li = lace_done + i;
            lacing[i] = (li == total_lacing - 1) ? (uint8_t)(len % 255) : 255;
            body += lacing[i];
        }
        uint8_t flags = (pages == 0 ? first_flags : 1);
        /* Header pages carry granule 0; a page where no packet ends would carry -1,
         * but RFC 7845 requires granule 0 on all header pages. */
        if (write_page(f, serial, seq0 + pages, flags, 0, lacing, n, pkt + done, body)) return -1;
        done += body;
        lace_done += n;
        pages++;
    }
    return pages;
}

/* ---- OpusTags ----------------------------------------------------------------------- */
static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static size_t b64_len(size_t n) { return (n + 2) / 3 * 4; }
static size_t b64_encode(uint8_t *out, const uint8_t *in, size_t n)
{
    size_t o = 0;
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = in[i] << 16 | (i + 1 < n ? in[i + 1] << 8 : 0) | (i + 2 < n ? in[i + 2] : 0);
        out[o++] = B64[v >> 18 & 63];
        out[o++] = B64[v >> 12 & 63];
        out[o++] = i + 1 < n ? B64[v >> 6 & 63] : '=';
        out[o++] = i + 2 < n ? B64[v & 63] : '=';
    }
    return o;
}

/* Builds (out != NULL) or measures (out == NULL) the comment packet. */
typedef struct { uint8_t *out; size_t len; uint32_t count; } tagbuf_t;

static void tb_raw(tagbuf_t *t, const void *p, size_t n)
{
    if (t->out) memcpy(t->out + t->len, p, n);
    t->len += n;
}
static void tb_u32(tagbuf_t *t, uint32_t v) { uint8_t b[4]; le32(b, v); tb_raw(t, b, 4); }
static void tb_field(tagbuf_t *t, const char *key, const char *val)
{
    if (!val || !val[0]) return;
    size_t kl = strlen(key), vl = strlen(val);
    tb_u32(t, (uint32_t)(kl + 1 + vl));
    tb_raw(t, key, kl);
    tb_raw(t, "=", 1);
    tb_raw(t, val, vl);
    t->count++;
}
static void tb_num(tagbuf_t *t, const char *key, unsigned v)
{
    if (!v) return;
    char b[12];
    snprintf(b, sizeof b, "%u", v);
    tb_field(t, key, b);
}

/* FLAC METADATA_BLOCK_PICTURE, base64'd (front cover, JPEG). */
static void tb_picture(tagbuf_t *t, const uint8_t *jpeg, size_t n)
{
    static const char key[] = "METADATA_BLOCK_PICTURE=", mime[] = "image/jpeg";
    enum { PIC_HEAD = 4 + 4 + (sizeof mime - 1) + 4 + 4 * 4 + 4 };
    _Static_assert(PIC_HEAD % 3 == 0, "padding in the middle of the base64");
    size_t raw = PIC_HEAD + n;
    tb_u32(t, (uint32_t)(sizeof key - 1 + b64_len(raw)));
    tb_raw(t, key, sizeof key - 1);
    if (t->out) {
        uint8_t blk[PIC_HEAD];                                     /* a multiple of 3: the image's base64 just follows */
        uint32_t w = 0, h = 0;
        oo_jpeg_size(jpeg, n, &w, &h);
        size_t o = 0;
        be32(blk + o, 3); o += 4;                                  /* front cover */
        be32(blk + o, sizeof mime - 1); o += 4;
        memcpy(blk + o, mime, sizeof mime - 1); o += sizeof mime - 1;
        be32(blk + o, 0); o += 4;                                  /* description */
        be32(blk + o, w); o += 4;
        be32(blk + o, h); o += 4;
        be32(blk + o, 24); o += 4;                                 /* colour depth */
        be32(blk + o, 0); o += 4;                                  /* palette */
        be32(blk + o, (uint32_t)n);
        b64_encode(t->out + t->len, blk, PIC_HEAD);
        b64_encode(t->out + t->len + b64_len(PIC_HEAD), jpeg, n);
    }
    t->len += b64_len(raw);
    t->count++;
}

static size_t build_tags(uint8_t *out, const rec_tags_t *g)
{
    tagbuf_t t = { .out = out };
    tb_raw(&t, "OpusTags", 8);
    tb_u32(&t, sizeof VENDOR - 1);
    tb_raw(&t, VENDOR, sizeof VENDOR - 1);
    size_t count_at = t.len;
    tb_u32(&t, 0);
    if (g) {
        tb_field(&t, "TITLE", g->title);
        tb_field(&t, "ARTIST", g->artist);
        tb_field(&t, "ALBUMARTIST", g->artist);
        tb_field(&t, "ALBUM", g->album);
        tb_field(&t, "GENRE", g->genre);
        tb_num(&t, "TRACKNUMBER", g->track_no);
        tb_num(&t, "TRACKTOTAL", g->track_total);
        tb_field(&t, "COMMENT", g->comment);
        tb_field(&t, "ENCODER", g->encoder);
        tb_field(&t, "TAPEDECK_ID", g->track_id);
        tb_field(&t, "TAPEDECK_RECORDED", g->recorded);
        tb_field(&t, "TAPEDECK_SOURCE", g->source);
        tb_field(&t, "TAPEDECK_FROM", g->from);
        tb_field(&t, "LOCATION", g->place);
        if (g->stems) tb_field(&t, "TAPEDECK_STEMS", "music,vocals");
        tb_field(&t, "LYRICS", g->lyrics);
        if (g->partial) tb_field(&t, "TAPEDECK_PARTIAL", "1");
        if (g->cover_jpeg && g->cover_len) tb_picture(&t, g->cover_jpeg, g->cover_len);
    }
    if (out) le32(out + count_at, t.count);
    return t.len;
}

size_t oo_tags_size(const rec_tags_t *tags) { return build_tags(NULL, tags); }

/* Writes the OpusTags packet padded to exactly `padded` bytes at the current offset. */
static int write_tags(bf_t *f, uint32_t serial, const rec_tags_t *tags, size_t padded, int *pages)
{
    size_t need = oo_tags_size(tags);
    if (need > padded) return 1;
    uint8_t *pkt = calloc(1, padded);       /* zero padding: LSB 0 = discardable (RFC 7845 §5.2) */
    if (!pkt) return -1;
    build_tags(pkt, tags);
    int n = write_packet_pages(f, serial, 1, 0, pkt, padded);
    free(pkt);
    if (n < 0) return -1;
    if (pages) *pages = n;
    return 0;
}

/* Sets EOS (and optionally the granule) on an already written page. */
static int patch_page(bf_t *f, uint64_t off, bool set_granule, uint64_t granule);

/* ---- writing ----------------------------------------------------------------------------- */
oo_writer_t *oo_open(const char *path, uint8_t channels, uint32_t input_rate, uint16_t pre_skip,
                     const rec_tags_t *tags, size_t tags_reserve)
{
    crc_init();
    oo_writer_t *w = calloc(1, sizeof *w);
    if (!w) return NULL;
    w->f = bf_open(path, BF_CREATE);
    w->path = strdup(path);
    if (!w->f || !w->path) goto fail;
    w->channels = channels;
    w->pre_skip = pre_skip;
    w->granule = pre_skip;
    w->serial = (uint32_t)rand() ^ (uint32_t)(uintptr_t)w ^ 0x54445043u;
    w->body_cap = 8192;
    w->body = malloc(w->body_cap);
    if (!w->body) goto fail;

    uint8_t head[21 + 255];
    size_t hn = 19;
    memcpy(head, "OpusHead", 8);
    head[8] = 1;
    head[9] = channels;
    le16(head + 10, pre_skip);
    le32(head + 12, input_rate);
    le16(head + 16, 0);
    head[18] = 0;                            /* mapping family 0: mono/stereo */
    if (channels > 2) {
        const bool two = tags && tags->stems && channels == 4;       /* what doesn't know that tag plays them as four speakers: all of it is heard */
        head[18] = two ? 1 : 255;
        head[19] = two ? 2 : channels;       /* streams */
        head[20] = two ? 2 : 0;              /* of which stereo */
        for (int i = 0; i < channels; i++) head[21 + i] = (uint8_t)i;
        hn = 21u + channels;
    }
    if (write_packet_pages(w->f, w->serial, 0, 2, head, hn) != 1) goto fail;
    w->head_len = 27 + hn / 255 + 1 + hn;

    size_t need = oo_tags_size(tags);
    w->tags_len = (need > tags_reserve ? need : tags_reserve) + OO_LABEL_ROOM;
    int pages = 0;
    if (write_tags(w->f, w->serial, tags, w->tags_len, &pages) != 0) goto fail;
    w->seq = 1 + pages;
    w->last_page_off = -1;
    if (bf_flush(w->f) != 0) goto fail;
    return w;
fail:
    if (w->f) { bf_close(w->f); remove(path); }
    free(w->body);
    free(w->path);
    free(w);
    return NULL;
}

static int flush_page(oo_writer_t *w, uint8_t extra_flags, uint64_t granule)
{
    if (!w->nlacing) return 0;
    w->last_page_off = (int64_t)bf_tell(w->f);
    if (write_page(w->f, w->serial, w->seq++, extra_flags, granule, w->lacing, w->nlacing, w->body, w->body_len)) {
        w->io_error = true;
        return -1;
    }
    w->nlacing = 0;
    w->body_len = 0;
    return 0;
}

size_t oo_join(uint8_t *dst, const uint8_t *pkt, size_t len, bool last)
{
    if (!len || (!last && (pkt[0] & 3))) return 0;
    if (last) { memcpy(dst, pkt, len); return len; }
    size_t n = len - 1, o = 0;
    if (n > 1275) return 0;
    dst[o++] = pkt[0];
    if (n < 252) dst[o++] = (uint8_t)n;
    else { dst[o] = (uint8_t)(252 + (n & 3)); dst[o + 1] = (uint8_t)((n - dst[o]) >> 2); o += 2; }
    memcpy(dst + o, pkt + 1, n);
    return o + n;
}

int oo_write_packet(oo_writer_t *w, const uint8_t *pkt, size_t len, uint32_t samples)
{
    if (w->io_error) return -1;
    int lace = (int)(len / 255 + 1);
    if (lace > MAX_LACING) return -1;                     /* > 64 KB: not an Opus packet */
    if (w->nlacing + lace > MAX_LACING && flush_page(w, 0, w->granule)) return -1;
    if (w->body_len + len > w->body_cap) {
        size_t cap = (w->body_len + len) * 2;
        uint8_t *nb = realloc(w->body, cap);
        if (!nb) return -1;
        w->body = nb;
        w->body_cap = cap;
    }
    for (int i = 0; i < lace; i++) w->lacing[w->nlacing++] = (i == lace - 1) ? (uint8_t)(len % 255) : 255;
    memcpy(w->body + w->body_len, pkt, len);
    w->body_len += len;
    w->granule += samples;
    w->audio_bytes += len;
    if (w->body_len >= PAGE_TARGET) return flush_page(w, 0, w->granule);
    return 0;
}

int oo_sync(oo_writer_t *w)
{
    if (flush_page(w, 0, w->granule)) return -1;
    if (bf_sync(w->f) != 0) { w->io_error = true; return -1; }
    return 0;
}

uint64_t oo_samples(const oo_writer_t *w) { return w->granule - w->pre_skip; }
uint32_t oo_duration_ms(const oo_writer_t *w) { return (uint32_t)(oo_samples(w) * 1000 / OO_RATE); }
uint64_t oo_bytes(const oo_writer_t *w) { return w->audio_bytes; }
size_t   oo_tags_capacity(const oo_writer_t *w) { return w->tags_len; }
uint64_t oo_room(const oo_writer_t *w)
{
    uint64_t max = bf_max_size(w->f), at = bf_tell(w->f) + w->body_len;
    return at < max ? max - at : 0;
}

static void writer_free(oo_writer_t *w)
{
    free(w->body);
    free(w->path);
    free(w);
}

int oo_close(oo_writer_t *w, const rec_tags_t *tags, uint64_t end_samples, bool *tags_fit)
{
    uint64_t end = w->granule;
    if (end_samples && w->pre_skip + end_samples < end) end = w->pre_skip + end_samples;
    int rc;
    if (w->nlacing) {
        rc = flush_page(w, 4, end);
    } else if (w->last_page_off >= 0) {
        /* Everything already flushed (sync just ran): mark the last page instead of
         * writing an empty one, which would need granule -1. */
        rc = (bf_flush(w->f) == 0 && patch_page(w->f, (uint64_t)w->last_page_off, true, end) == 0) ? 0 : -1;
    } else {
        rc = -1;                              /* no audio at all */
    }
    if (rc == 0 && tags) {
        rc = bf_seek(w->f, w->head_len) ? -1 : write_tags(w->f, w->serial, tags, w->tags_len, NULL);
        if (tags_fit) *tags_fit = rc == 0;
        if (rc == 1) rc = 0;                 /* didn't fit: keep the tags written at open */
    }
    if (bf_sync(w->f) != 0) rc = -1;
    if (bf_close(w->f) != 0) rc = -1;
    writer_free(w);
    return rc;
}

void oo_abort(oo_writer_t *w)
{
    bf_close(w->f);
    remove(w->path);
    writer_free(w);
}

/* ---- recovery ------------------------------------------------------------------------------ */
typedef struct { uint64_t off; size_t len, body; uint64_t granule; uint8_t flags; uint8_t last_lace; } page_info_t;

/* Reads the page at `off`; fills info and (optionally) the whole page into *buf. 0 = valid page. */
static int read_page(bf_t *f, uint64_t off, page_info_t *pi, uint8_t **buf)
{
    uint8_t h[27 + MAX_LACING];
    if (bf_seek(f, off) || bf_read(f, h, 27) != 27) return -1;
    if (memcmp(h, "OggS", 4) || h[4] != 0) return -1;
    int n = h[26];
    if (bf_read(f, h + 27, n) != (size_t)n) return -1;
    size_t body = 0;
    for (int i = 0; i < n; i++) body += h[27 + i];
    size_t total = 27 + n + body;
    uint8_t *p = malloc(total);
    if (!p) return -1;
    memcpy(p, h, 27 + n);
    if (bf_read(f, p + 27 + n, body) != body) { free(p); return -1; }
    uint32_t want = rd32(p + 22);
    le32(p + 22, 0);
    uint32_t got = crc_update(0, p, total);
    le32(p + 22, want);
    if (got != want) { free(p); return -1; }
    pi->off = off;
    pi->len = total;
    pi->body = body;
    pi->granule = rd64(p + 6);
    pi->flags = p[5];
    pi->last_lace = n ? h[27 + n - 1] : 0;
    if (buf) *buf = p; else free(p);
    return 0;
}

/* A good page of this stream within the last TAIL bytes, or 0. */
#define TAIL (1024 * 1024)
static uint64_t find_tail(bf_t *f, uint64_t from, uint32_t serial)
{
    uint64_t size = bf_size(f);
    if (size < from + 2 * TAIL) return 0;
    uint8_t *b = malloc(TAIL);
    uint64_t at = size - TAIL, found = 0;
    size_t n = b && bf_seek(f, at) == 0 ? bf_read(f, b, TAIL) : 0;
    page_info_t pi;
    for (size_t i = 0; !found && i + 27 <= n; i++) {
        if (!memcmp(b + i, "OggS", 4) && rd32(b + i + 14) == serial && read_page(f, at + i, &pi, NULL) == 0) found = at + i;
    }
    free(b);
    return found;
}

int oo_recover(const char *path, const rec_tags_t *tags, uint32_t *duration_ms)
{
    crc_init();
    bf_t *f = bf_open(path, BF_UPDATE);
    if (!f) return -1;
    int rc = -1;
    page_info_t pi, last = { 0 };
    uint8_t *page0 = NULL;
    uint16_t pre_skip = 0;
    uint32_t serial = 0;
    size_t tags_len = 0;
    bool tags_done = false;
    int audio_pages = 0;

    if (read_page(f, 0, &pi, &page0) || pi.len != HDR_PAGE0_LEN || memcmp(page0 + 28, "OpusHead", 8)) goto out;
    pre_skip = page0[28 + 10] | page0[28 + 11] << 8;
    serial = rd32(page0 + 14);
    uint64_t off = pi.len;
    /* Everything before the last sync is whole, so a long recording is checked only near its end:
     * reading gigabytes would hold up the start for many minutes. */
    bool jumped = false;
    while (read_page(f, off, &pi, NULL) == 0) {
        if (!tags_done) {
            tags_len += pi.body;
            if (pi.last_lace != 255) tags_done = true;
        } else {
            audio_pages++;
            last = pi;
        }
        off = pi.off + pi.len;
        if (tags_done && !jumped) {
            jumped = true;
            uint64_t tail = find_tail(f, off, serial);
            if (tail) off = tail;
        }
    }
    if (!audio_pages) goto out;

    uint64_t end = last.off + last.len;
    if (bf_truncate(f, end) != 0) goto out;
    if (!(last.flags & 4) && patch_page(f, last.off, false, 0)) goto out;   /* mark EOS */
    if (tags) {
        if (bf_seek(f, HDR_PAGE0_LEN) == 0) write_tags(f, serial, tags, tags_len, NULL);
    }
    if (duration_ms) *duration_ms = last.granule > pre_skip ? (uint32_t)((last.granule - pre_skip) * 1000 / OO_RATE) : 0;
    rc = bf_sync(f) == 0 ? 0 : -1;
out:
    free(page0);
    bf_close(f);
    return rc;
}

static int patch_page(bf_t *f, uint64_t off, bool set_granule, uint64_t granule)
{
    page_info_t pi;
    uint8_t *p = NULL;
    if (read_page(f, off, &pi, &p)) return -1;
    p[5] |= 4;
    if (set_granule) le64(p + 6, granule);
    le32(p + 22, 0);
    le32(p + 22, crc_update(0, p, pi.len));
    bool ok = bf_seek(f, off) == 0 && bf_write(f, p, pi.len) == pi.len;
    free(p);
    return ok ? 0 : -1;
}

/* ---- the tags alone, for tag_edit ------------------------------------------------------------- */
uint8_t *oo_tags_read(bf_t *f, uint64_t *at, size_t *len)
{
    crc_init();
    page_info_t pi;
    if (read_page(f, 0, &pi, NULL)) return NULL;
    uint64_t off = *at = pi.len;
    uint8_t *pkt = NULL, *pg = NULL;
    *len = 0;
    do {
        uint8_t *t = NULL;
        if (*len > 4u * 1024 * 1024 || read_page(f, off, &pi, &pg)) { free(pkt); return NULL; }
        t = realloc(pkt, *len + pi.body + 1);
        if (!t) { free(pg); free(pkt); return NULL; }
        pkt = t;
        memcpy(pkt + *len, pg + (pi.len - pi.body), pi.body);
        *len += pi.body;
        /* pages as we make them: full but for the last, which holds nothing else */
        bool ours = pi.last_lace != 255 || pg[26] == MAX_LACING;
        for (int i = 0; ours && i + 1 < pg[26]; i++) ours = pg[27 + i] == 255;
        free(pg);
        if (!ours) { free(pkt); return NULL; }
        off += pi.len;
    } while (pi.last_lace == 255);
    return pkt;
}

uint8_t *oo_tags_pages(bf_t *f, const uint8_t *pkt, size_t len, size_t *total)
{
    page_info_t pi;
    uint8_t *pg = NULL;
    if (read_page(f, 0, &pi, &pg)) return NULL;
    const uint32_t serial = rd32(pg + 14);
    free(pg);
    size_t laces = len / 255 + 1, n = 0, done = 0;
    uint8_t *out = malloc(len + laces + (laces / MAX_LACING + 1) * 27);
    for (uint32_t seq = 1; out && laces; seq++) {
        const size_t k = laces > MAX_LACING ? MAX_LACING : laces, body = laces > MAX_LACING ? MAX_LACING * 255u : len - done;
        uint8_t *h = out + n;
        memset(h, 0, 27);
        memcpy(h, "OggS", 4);
        h[5] = seq > 1;
        le32(h + 14, serial);
        le32(h + 18, seq);
        h[26] = (uint8_t)k;
        memset(h + 27, 255, k);
        laces -= k;
        if (!laces) h[27 + k - 1] = (uint8_t)(len % 255);
        memcpy(h + 27 + k, pkt + done, body);
        done += body;
        le32(h + 22, crc_update(0, h, 27 + k + body));
        n += 27 + k + body;
    }
    *total = n;
    return out;
}

/* ---- JPEG size --------------------------------------------------------------------------------- */
bool oo_jpeg_size(const uint8_t *p, size_t n, uint32_t *w, uint32_t *h)
{
    *w = *h = 0;
    if (n < 4 || p[0] != 0xFF || p[1] != 0xD8) return false;
    size_t i = 2;
    while (i + 9 < n) {
        if (p[i] != 0xFF) { i++; continue; }
        uint8_t m = p[i + 1];
        if (m == 0xFF) { i++; continue; }
        if (m == 0xD8 || m == 0x01 || (m >= 0xD0 && m <= 0xD7)) { i += 2; continue; }
        size_t seg = (size_t)p[i + 2] << 8 | p[i + 3];
        if ((m >= 0xC0 && m <= 0xC3) || (m >= 0xC5 && m <= 0xC7) || (m >= 0xC9 && m <= 0xCB) || (m >= 0xCD && m <= 0xCF)) {
            *h = (uint32_t)p[i + 5] << 8 | p[i + 6];
            *w = (uint32_t)p[i + 7] << 8 | p[i + 8];
            return true;
        }
        if (m == 0xDA || m == 0xD9) break;
        i += 2 + seg;
    }
    return false;
}
