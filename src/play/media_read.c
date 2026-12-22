#include "media_read.h"
#include "mp3_file.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* ---- shared helpers ------------------------------------------------------------- */
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static uint64_t be64(const uint8_t *p) { return (uint64_t)be32(p) << 32 | be32(p + 4); }
static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t le64(const uint8_t *p) { return le32(p) | (uint64_t)le32(p + 4) << 32; }

static void copy_str(char *dst, size_t cap, const uint8_t *src, size_t n)
{
    if (n >= cap) {
        n = cap - 1;
        while (n && (src[n] & 0xC0) == 0x80) n--;      /* don't split a UTF-8 sequence */
    }
    memcpy(dst, src, n);
    dst[n] = 0;
}

media_fmt_t media_fmt_from_path(const char *path)
{
    const char *dot = strrchr(path, '.');
    if (!dot) return MF_UNKNOWN;
    if (!strcasecmp(dot, ".m4a") || !strcasecmp(dot, ".mp4") || !strcasecmp(dot, ".aac")) return MF_M4A;
    if (!strcasecmp(dot, ".opus") || !strcasecmp(dot, ".ogg")) return MF_OPUS;
    if (!strcasecmp(dot, ".mp3")) return MF_MP3;
    return MF_UNKNOWN;
}

/* ================================ MP4 ============================================ */
typedef struct { uint32_t first_chunk, per_chunk; } stsc_t;

typedef struct {
    uint8_t  *moov;          /* whole moov box */
    size_t    moov_len;
    long      moov_off;      /* file offset of moov */
    uint32_t *sizes;         /* stsz */
    uint32_t  nsamples, fixed_size;
    stsc_t   *stsc;          uint32_t nstsc;
    uint64_t *chunks;        uint32_t nchunks;
    uint32_t  timescale;
    uint64_t  cover_off;     size_t cover_len;
} mp4_t;

/* finds child box `type` in [start, end) of buf; returns body offset, sets *body_end */
static long box_find(const uint8_t *buf, size_t start, size_t end, const char *type, size_t *body_end)
{
    size_t p = start;
    while (p + 8 <= end) {
        uint64_t size = be32(buf + p);
        size_t hdr = 8;
        if (size == 1) {
            if (p + 16 > end) return -1;
            size = be64(buf + p + 8);
            hdr = 16;
        } else if (size == 0) {
            size = end - p;
        }
        if (size < hdr || p + size > end) return -1;
        if (!memcmp(buf + p + 4, type, 4)) {
            *body_end = p + (size_t)size;
            return (long)(p + hdr);
        }
        p += (size_t)size;
    }
    return -1;
}

/* path like "trak/mdia/minf/stbl" */
static long box_path(const uint8_t *buf, size_t start, size_t end, const char *path, size_t *body_end)
{
    long pos = (long)start;
    size_t e = end;
    while (*path) {
        char t[5];
        memcpy(t, path, 4);
        t[4] = 0;
        pos = box_find(buf, (size_t)pos, e, t, &e);
        if (pos < 0) return -1;
        path += 4;
        if (*path == '/') path++;
    }
    *body_end = e;
    return pos;
}

static int read_desc_len(const uint8_t *p, const uint8_t *end, uint32_t *len)
{
    *len = 0;
    for (int i = 0; i < 4 && p + i < end; i++) {
        *len = *len << 7 | (p[i] & 0x7F);
        if (!(p[i] & 0x80)) return i + 1;
    }
    return -1;
}

static uint32_t take_bits(uint32_t bits, int *pos, int n)
{
    uint32_t v = (bits >> (32 - *pos - n)) & ((1u << n) - 1);
    *pos += n;
    return v;
}

static void parse_asc(media_info_t *mi)
{
    static const uint32_t rates[] = { 96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050,
                                      16000, 12000, 11025, 8000, 7350 };
    if (mi->asc_len < 2) return;
    uint32_t bits = (uint32_t)mi->asc[0] << 24 | (uint32_t)mi->asc[1] << 16 |
                    (mi->asc_len > 2 ? mi->asc[2] << 8 : 0) | (mi->asc_len > 3 ? mi->asc[3] : 0);
    int pos = 0;
    uint32_t obj = take_bits(bits, &pos, 5);
    if (obj == 31) obj = 32 + take_bits(bits, &pos, 6);
    uint32_t fi = take_bits(bits, &pos, 4);
    if (fi == 15) return;                      /* explicit 24-bit rate: unusual for music, keep mp4a value */
    uint32_t ch = take_bits(bits, &pos, 4);
    mi->aac_object = (uint8_t)obj;
    if (fi < 13) mi->sample_rate = rates[fi];
    if (ch >= 1 && ch <= 2) mi->channels = (uint8_t)ch;
}

static void parse_esds(const uint8_t *p, const uint8_t *end, media_info_t *mi)
{
    p += 4;                                    /* version/flags */
    while (p + 2 <= end) {
        uint8_t tag = *p++;
        uint32_t len;
        int n = read_desc_len(p, end, &len);
        if (n < 0) return;
        p += n;
        if (tag == 0x03) {                     /* ES_Descriptor */
            if (p + 3 > end) return;
            uint8_t flags = p[2];
            p += 3;
            if (flags & 0x80) p += 2;
            if (flags & 0x40) p += 1 + (p < end ? *p : 0);
            if (flags & 0x20) p += 2;
        } else if (tag == 0x04) {              /* DecoderConfigDescriptor */
            p += 13;
        } else if (tag == 0x05) {              /* DecoderSpecificInfo = AudioSpecificConfig */
            mi->asc_len = (uint8_t)(len > sizeof mi->asc ? sizeof mi->asc : len);
            if (p + mi->asc_len > end) { mi->asc_len = 0; return; }
            memcpy(mi->asc, p, mi->asc_len);
            parse_asc(mi);
            return;
        } else {
            p += len;
        }
    }
}

static void parse_ilst(mp4_t *m, size_t start, size_t end, media_info_t *mi)
{
    const uint8_t *b = m->moov;
    size_t p = start;
    while (p + 8 <= end) {
        uint32_t size = be32(b + p);
        if (size < 8 || p + size > end) break;
        const uint8_t *type = b + p + 4;
        size_t de;
        long d = box_find(b, p + 8, p + size, "data", &de);
        if (d >= 0 && (size_t)d + 8 <= de) {
            const uint8_t *v = b + d + 8;      /* skip type indicator + locale */
            size_t vl = de - (size_t)d - 8;
            if (!memcmp(type, "\xA9nam", 4)) copy_str(mi->title, sizeof mi->title, v, vl);
            else if (!memcmp(type, "\xA9" "ART", 4)) copy_str(mi->artist, sizeof mi->artist, v, vl);
            else if (!memcmp(type, "aART", 4) && !mi->artist[0]) copy_str(mi->artist, sizeof mi->artist, v, vl);
            else if (!memcmp(type, "\xA9" "alb", 4)) copy_str(mi->album, sizeof mi->album, v, vl);
            else if (!memcmp(type, "\xA9gen", 4)) copy_str(mi->genre, sizeof mi->genre, v, vl);
            else if (!memcmp(type, "trkn", 4) && vl >= 6) { mi->track_no = be16(v + 2); mi->track_total = be16(v + 4); }
            else if (!memcmp(type, "covr", 4) && vl > 4) {
                mi->has_cover = true;
                m->cover_off = (uint64_t)m->moov_off + (uint64_t)(d + 8);
                m->cover_len = vl;
            } else if (!memcmp(type, "----", 4)) {
                size_t ne;
                long n = box_find(b, p + 8, p + size, "name", &ne);
                if (n >= 0 && ne - (size_t)n == 4 + 7 && !memcmp(b + n + 4, "partial", 7)) mi->partial = vl && v[0] == '1';
            }
        }
        p += size;
    }
}

static void mp4_free(mp4_t *m)
{
    free(m->moov);
    free(m->sizes);
    free(m->stsc);
    free(m->chunks);
    memset(m, 0, sizeof *m);
}

/* Loads moov and parses it; tables only when want_tables. */
static int mp4_parse(FILE *f, mp4_t *m, media_info_t *mi, bool want_tables)
{
    memset(m, 0, sizeof *m);
    /* walk top-level boxes to find moov (it may follow a large mdat) */
    long pos = 0;
    for (;;) {
        uint8_t h[16];
        if (fseek(f, pos, SEEK_SET) || fread(h, 1, 8, f) != 8) return -1;
        uint64_t size = be32(h);
        size_t hdr = 8;
        if (size == 1) {
            if (fread(h + 8, 1, 8, f) != 8) return -1;
            size = be64(h + 8);
            hdr = 16;
        }
        if (size == 0) {                       /* to end of file */
            fseek(f, 0, SEEK_END);
            size = (uint64_t)(ftell(f) - pos);
        }
        if (size < hdr) return -1;
        if (!memcmp(h + 4, "moov", 4)) {
            if (size > 16u * 1024 * 1024) return -1;
            m->moov_len = (size_t)size;
            m->moov_off = pos;
            m->moov = malloc(m->moov_len);
            if (!m->moov || fseek(f, pos, SEEK_SET) || fread(m->moov, 1, m->moov_len, f) != m->moov_len) return -1;
            break;
        }
        pos += (long)size;
    }

    const uint8_t *b = m->moov;
    size_t mend = m->moov_len, e;
    /* first trak whose handler is 'soun' */
    size_t p = 8;
    long trak = -1;
    size_t trak_end = 0;
    while ((trak = box_find(b, p, mend, "trak", &trak_end)) >= 0) {
        size_t he;
        long hd = box_path(b, (size_t)trak, trak_end, "mdia/hdlr", &he);
        if (hd >= 0 && (size_t)hd + 12 <= he && !memcmp(b + hd + 8, "soun", 4)) break;
        p = trak_end;
    }
    if (trak < 0) return -1;

    long mdhd = box_path(b, (size_t)trak, trak_end, "mdia/mdhd", &e);
    if (mdhd < 0) return -1;
    uint64_t dur;
    if (b[mdhd] == 1) { m->timescale = be32(b + mdhd + 20); dur = be64(b + mdhd + 24); }
    else { m->timescale = be32(b + mdhd + 12); dur = be32(b + mdhd + 16); }
    if (!m->timescale) return -1;

    size_t stbl_end;
    long stbl = box_path(b, (size_t)trak, trak_end, "mdia/minf/stbl", &stbl_end);
    if (stbl < 0) return -1;

    long stsd = box_find(b, (size_t)stbl, stbl_end, "stsd", &e);
    if (stsd < 0 || (size_t)stsd + 8 + 36 > e) return -1;
    size_t ent = (size_t)stsd + 8, ent_end = ent + be32(b + ent);
    if (memcmp(b + ent + 4, "mp4a", 4) || ent_end > e) return -1;
    uint16_t ver = be16(b + ent + 16);
    mi->channels = (uint8_t)be16(b + ent + 24);
    mi->sample_rate = be32(b + ent + 32) >> 16;
    size_t kids = ent + 36 + (ver == 1 ? 16 : ver == 2 ? 36 : 0);
    size_t ee;
    long esds = box_find(b, kids, ent_end, "esds", &ee);
    if (esds < 0) {                                       /* QuickTime: mp4a/wave/esds */
        size_t we;
        long wave = box_find(b, kids, ent_end, "wave", &we);
        if (wave >= 0) esds = box_find(b, (size_t)wave, we, "esds", &ee);
    }
    if (esds >= 0) parse_esds(b + esds, b + ee, mi);

    long stts = box_find(b, (size_t)stbl, stbl_end, "stts", &e);
    if (stts >= 0) {
        uint32_t n = be32(b + stts + 4);
        uint64_t total = 0;
        for (uint32_t i = 0; i < n && (size_t)stts + 8 + i * 8 + 8 <= e; i++)
            total += (uint64_t)be32(b + stts + 8 + i * 8) * be32(b + stts + 12 + i * 8);
        mi->total_samples = m->timescale == mi->sample_rate ? total : total * mi->sample_rate / m->timescale;
    }
    mi->duration_ms = (uint32_t)(dur * 1000 / m->timescale);

    long stsz = box_find(b, (size_t)stbl, stbl_end, "stsz", &e);
    if (stsz < 0) return -1;
    m->fixed_size = be32(b + stsz + 4);
    m->nsamples = be32(b + stsz + 8);
    mi->frame_count = m->nsamples;
    if (!m->fixed_size && (size_t)stsz + 12 + (size_t)m->nsamples * 4 > e) return -1;
    uint32_t mx = m->fixed_size;
    for (uint32_t i = 0; !m->fixed_size && i < m->nsamples; i++) {
        uint32_t s = be32(b + stsz + 12 + i * 4);
        if (s > mx) mx = s;
    }
    mi->max_frame = mx;

    if (want_tables) {
        if (!m->fixed_size) {
            m->sizes = malloc((size_t)m->nsamples * 4 + 4);
            if (!m->sizes) return -1;
            for (uint32_t i = 0; i < m->nsamples; i++) m->sizes[i] = be32(b + stsz + 12 + i * 4);
        }
        long stsc = box_find(b, (size_t)stbl, stbl_end, "stsc", &e);
        if (stsc < 0) return -1;
        m->nstsc = be32(b + stsc + 4);
        if ((size_t)stsc + 8 + (size_t)m->nstsc * 12 > e || !m->nstsc) return -1;
        m->stsc = malloc(m->nstsc * sizeof(stsc_t));
        if (!m->stsc) return -1;
        for (uint32_t i = 0; i < m->nstsc; i++) {
            m->stsc[i].first_chunk = be32(b + stsc + 8 + i * 12);
            m->stsc[i].per_chunk = be32(b + stsc + 12 + i * 12);
        }
        bool co64 = false;
        long stco = box_find(b, (size_t)stbl, stbl_end, "stco", &e);
        if (stco < 0) { stco = box_find(b, (size_t)stbl, stbl_end, "co64", &e); co64 = true; }
        if (stco < 0) return -1;
        m->nchunks = be32(b + stco + 4);
        if ((size_t)stco + 8 + (size_t)m->nchunks * (co64 ? 8 : 4) > e || !m->nchunks) return -1;
        m->chunks = malloc(m->nchunks * sizeof(uint64_t));
        if (!m->chunks) return -1;
        for (uint32_t i = 0; i < m->nchunks; i++)
            m->chunks[i] = co64 ? be64(b + stco + 8 + i * 8) : be32(b + stco + 8 + i * 4);
    }

    /* tags: moov/udta/meta/ilst; meta is a full box in iTunes files, a plain box in QuickTime ones */
    size_t me;
    long meta = box_path(b, 8, mend, "udta/meta", &me);
    if (meta >= 0) {
        /* plain box: first child's type at +4; full box: 4 bytes version/flags first */
        size_t kids_at = (size_t)meta + ((size_t)meta + 8 <= me && !memcmp(b + meta + 4, "hdlr", 4) ? 0 : 4);
        size_t ie;
        long ilst = box_find(b, kids_at, me, "ilst", &ie);
        if (ilst >= 0) parse_ilst(m, (size_t)ilst, ie, mi);
    }
    return 0;
}

/* ================================ Ogg ============================================ */
typedef struct {
    uint8_t  hdr[27 + 255];
    int      nseg;
    uint8_t  flags;
    uint64_t granule;
    long     off, body_off;
    size_t   body_len;
} ogg_page_t;

static int ogg_read_page(FILE *f, long off, ogg_page_t *pg)
{
    if (fseek(f, off, SEEK_SET) || fread(pg->hdr, 1, 27, f) != 27) return -1;
    if (memcmp(pg->hdr, "OggS", 4) || pg->hdr[4] != 0) return -1;
    pg->nseg = pg->hdr[26];
    if (fread(pg->hdr + 27, 1, (size_t)pg->nseg, f) != (size_t)pg->nseg) return -1;
    pg->flags = pg->hdr[5];
    pg->granule = le64(pg->hdr + 6);
    pg->off = off;
    pg->body_off = off + 27 + pg->nseg;
    pg->body_len = 0;
    for (int i = 0; i < pg->nseg; i++) pg->body_len += pg->hdr[27 + i];
    return 0;
}

/* Reads one complete packet starting at the current lacing position. Generic packet assembler. */
typedef struct {
    FILE      *f;
    ogg_page_t pg;
    bool       have_page;
    int        seg;           /* next lacing index in pg */
    long       read_off;      /* file offset of the next body byte */
    long       next_page;     /* offset of the page after pg */
} ogg_cursor_t;

static int ogg_cursor_page(ogg_cursor_t *c, long off)
{
    if (ogg_read_page(c->f, off, &c->pg)) { c->have_page = false; return -1; }
    c->have_page = true;
    c->seg = 0;
    c->read_off = c->pg.body_off;
    c->next_page = c->pg.body_off + (long)c->pg.body_len;
    return 0;
}

/* returns 1 = packet (len may exceed cap: then truncated & flagged by *len > cap), 0 = EOF */
static int ogg_next_packet(ogg_cursor_t *c, uint8_t *buf, size_t cap, size_t *len, uint64_t *end_granule)
{
    size_t n = 0;
    for (;;) {
        if (!c->have_page || c->seg >= c->pg.nseg) {
            if (!c->have_page && n == 0) return 0;
            if (ogg_cursor_page(c, c->next_page)) return 0;
            if (n == 0 && (c->pg.flags & 1)) {
                /* continuation of a packet we didn't start: skip it */
                while (c->seg < c->pg.nseg) {
                    uint8_t l = c->pg.hdr[27 + c->seg++];
                    c->read_off += l;
                    if (l < 255) break;
                }
                continue;
            }
        }
        uint8_t l = c->pg.hdr[27 + c->seg++];
        if (n + l <= cap) {
            if (fseek(c->f, c->read_off, SEEK_SET) || fread(buf + n, 1, l, c->f) != l) return 0;
        }
        n += l;
        c->read_off += l;
        if (l < 255) {
            *len = n;
            if (end_granule) *end_granule = (c->seg == c->pg.nseg) ? c->pg.granule : UINT64_MAX;
            return 1;
        }
    }
}

typedef struct {
    uint8_t  *tags;           /* OpusTags packet */
    size_t    tags_len;
    long      audio_off;      /* first page after the headers */
    uint64_t  last_granule;
} oggi_t;

static int b64v(int c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static size_t b64_decode(uint8_t *out, const uint8_t *in, size_t n)
{
    uint32_t acc = 0;
    int bits = 0;
    size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        int v = b64v(in[i]);
        if (v < 0) continue;
        acc = acc << 6 | (uint32_t)v;
        bits += 6;
        if (bits >= 8) { bits -= 8; out[o++] = (uint8_t)(acc >> bits); }
    }
    return o;
}

/* walks OpusTags; picture != NULL extracts the first picture block's image */
static void parse_opustags(const uint8_t *t, size_t n, media_info_t *mi, uint8_t **picture, size_t *pic_len)
{
    if (n < 16 || memcmp(t, "OpusTags", 8)) return;
    size_t p = 8;
    uint32_t vl = le32(t + p);
    p += 4 + vl;
    if (p + 4 > n) return;
    uint32_t count = le32(t + p);
    p += 4;
    for (uint32_t i = 0; i < count && p + 4 <= n; i++) {
        uint32_t l = le32(t + p);
        p += 4;
        if (p + l > n) return;
        const uint8_t *c = t + p, *eq = memchr(c, '=', l);
        p += l;
        if (!eq) continue;
        size_t kl = (size_t)(eq - c), val_len = l - kl - 1;
        const uint8_t *v = eq + 1;
#define KEY(k) (kl == sizeof(k) - 1 && !strncasecmp((const char *)c, k, kl))
        if (KEY("TITLE")) copy_str(mi->title, sizeof mi->title, v, val_len);
        else if (KEY("ARTIST")) copy_str(mi->artist, sizeof mi->artist, v, val_len);
        else if (KEY("ALBUMARTIST") && !mi->artist[0]) copy_str(mi->artist, sizeof mi->artist, v, val_len);
        else if (KEY("ALBUM")) copy_str(mi->album, sizeof mi->album, v, val_len);
        else if (KEY("GENRE")) copy_str(mi->genre, sizeof mi->genre, v, val_len);
        else if (KEY("TRACKNUMBER") || KEY("TRACKTOTAL") || KEY("TOTALTRACKS")) {
            char b[16];
            copy_str(b, sizeof b, v, val_len);
            unsigned a = (unsigned)strtoul(b, NULL, 10);
            const char *slash = strchr(b, '/');
            if (KEY("TRACKNUMBER")) { mi->track_no = (uint16_t)a; if (slash) mi->track_total = (uint16_t)strtoul(slash + 1, NULL, 10); }
            else mi->track_total = (uint16_t)a;
        } else if (KEY("TAPEDECK_PARTIAL")) mi->partial = val_len && v[0] == '1';
        else if (KEY("METADATA_BLOCK_PICTURE")) {
            mi->has_cover = true;
            if (picture && !*picture) {
                uint8_t *raw = malloc(val_len * 3 / 4 + 4);
                if (!raw) continue;
                size_t rl = b64_decode(raw, v, val_len);
                /* type, mime len, mime, desc len, desc, w, h, depth, colours, data len, data */
                size_t q = 4;
                if (q + 4 <= rl) { q += 4 + be32(raw + q); }
                if (q + 4 <= rl) { q += 4 + be32(raw + q); }
                q += 16;
                if (q + 4 <= rl) {
                    uint32_t dl = be32(raw + q);
                    q += 4;
                    if (q + dl <= rl) {
                        memmove(raw, raw + q, dl);
                        *picture = raw;
                        *pic_len = dl;
                        continue;
                    }
                }
                free(raw);
            }
        }
#undef KEY
    }
}

static int ogg_parse(FILE *f, oggi_t *o, media_info_t *mi)
{
    memset(o, 0, sizeof *o);
    ogg_cursor_t c = { .f = f };
    if (ogg_cursor_page(&c, 0)) return -1;
    uint8_t head[64];
    size_t hl;
    if (ogg_next_packet(&c, head, sizeof head, &hl, NULL) != 1 || hl < 19 || hl > sizeof head ||
        memcmp(head, "OpusHead", 8))
        return -1;
    mi->channels = head[9];
    mi->pre_skip = (uint16_t)(head[10] | head[11] << 8);
    mi->sample_rate = 48000;

    /* OpusTags can be big (cover art): size it first by walking the lacing */
    size_t cap = 0;
    {
        ogg_cursor_t probe = c;
        size_t n;
        if (ogg_next_packet(&probe, NULL, 0, &n, NULL) != 1) return -1;
        cap = n;
    }
    o->tags = malloc(cap ? cap : 1);
    if (!o->tags || ogg_next_packet(&c, o->tags, cap, &o->tags_len, NULL) != 1) return -1;
    o->audio_off = c.next_page;                          /* audio starts on a fresh page */
    parse_opustags(o->tags, o->tags_len, mi, NULL, NULL);

    /* duration: granule of the last page */
    fseek(f, 0, SEEK_END);
    long size = ftell(f), from = size > 65536 + 27 ? size - 65536 - 27 : 0;
    uint8_t *tail = malloc((size_t)(size - from));
    if (tail && fseek(f, from, SEEK_SET) == 0 && fread(tail, 1, (size_t)(size - from), f) == (size_t)(size - from)) {
        for (long i = size - from - 27; i >= 0; i--) {
            if (!memcmp(tail + i, "OggS", 4) && tail[i + 4] == 0) {
                uint64_t g = le64(tail + i + 6);
                if (g != UINT64_MAX) { o->last_granule = g; break; }
            }
        }
    }
    free(tail);
    if (o->last_granule > mi->pre_skip) {
        mi->total_samples = o->last_granule - mi->pre_skip;
        mi->duration_ms = (uint32_t)(mi->total_samples * 1000 / 48000);
    }
    return 0;
}

/* ================================ public ========================================== */
int media_probe(const char *path, media_info_t *mi)
{
    memset(mi, 0, sizeof *mi);
    mi->fmt = media_fmt_from_path(path);
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    int rc = -1;
    if (mi->fmt == MF_M4A) {
        mp4_t m;
        rc = mp4_parse(f, &m, mi, false);
        mp4_free(&m);
    } else if (mi->fmt == MF_OPUS) {
        oggi_t o;
        rc = ogg_parse(f, &o, mi);
        free(o.tags);
    } else if (mi->fmt == MF_MP3) {
        mp3_t m;
        rc = mp3_open(&m, f, mi);
        mp3_close(&m);
    }
    fclose(f);
    return rc;
}

int media_cover(const char *path, uint8_t **img, size_t *len)
{
    *img = NULL;
    *len = 0;
    media_info_t mi = { .fmt = media_fmt_from_path(path) };
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    int rc = -1;
    if (mi.fmt == MF_M4A) {
        mp4_t m;
        if (mp4_parse(f, &m, &mi, false) == 0 && m.cover_len) {
            *img = malloc(m.cover_len);
            if (*img && fseek(f, (long)m.cover_off, SEEK_SET) == 0 && fread(*img, 1, m.cover_len, f) == m.cover_len) {
                *len = m.cover_len;
                rc = 0;
            } else {
                free(*img);
                *img = NULL;
            }
        }
        mp4_free(&m);
    } else if (mi.fmt == MF_OPUS) {
        oggi_t o;
        if (ogg_parse(f, &o, &mi) == 0) {
            media_info_t tmp = { 0 };
            parse_opustags(o.tags, o.tags_len, &tmp, img, len);
            rc = *img ? 0 : -1;
        }
        free(o.tags);
    } else if (mi.fmt == MF_MP3) {
        rc = mp3_cover(f, img, len);
    }
    fclose(f);
    return rc;
}

uint32_t opus_packet_samples(const uint8_t *pkt, size_t len)
{
    if (!len) return 0;
    uint8_t toc = pkt[0], cfg = toc >> 3;
    uint32_t fs;
    if (cfg < 12) { static const uint32_t s[] = { 480, 960, 1920, 2880 }; fs = s[cfg & 3]; }
    else if (cfg < 16) fs = (cfg & 1) ? 960 : 480;
    else { static const uint32_t s[] = { 120, 240, 480, 960 }; fs = s[cfg & 3]; }
    uint32_t count;
    switch (toc & 3) {
    case 0: count = 1; break;
    case 1: case 2: count = 2; break;
    default: count = len >= 2 ? (pkt[1] & 0x3F) : 0; break;
    }
    return fs * count;
}

struct media_reader {
    FILE        *f;
    media_info_t mi;
    /* m4a */
    mp4_t        m;
    uint32_t     sample, chunk, in_chunk, stsc_i;
    uint64_t     off;
    /* opus */
    oggi_t       o;
    ogg_cursor_t c;
    /* mp3 */
    mp3_t        p;
    uint64_t     pos_samples;   /* m4a: decoded samples; opus: 48 kHz incl. pre-skip */
};

static uint32_t per_chunk(media_reader_t *r)
{
    while (r->stsc_i + 1 < r->m.nstsc && r->chunk + 1 >= r->m.stsc[r->stsc_i + 1].first_chunk) r->stsc_i++;
    return r->m.stsc[r->stsc_i].per_chunk;
}

static void m4a_rewind(media_reader_t *r)
{
    r->sample = r->chunk = r->in_chunk = r->stsc_i = 0;
    r->off = r->m.chunks[0];
    r->pos_samples = 0;
}

media_reader_t *mr_open(const char *path, media_info_t *mi_out)
{
    media_reader_t *r = calloc(1, sizeof *r);
    if (!r) return NULL;
    r->mi.fmt = media_fmt_from_path(path);
    r->f = fopen(path, "rb");
    if (!r->f) goto fail;
    if (r->mi.fmt == MF_M4A) {
        if (mp4_parse(r->f, &r->m, &r->mi, true)) goto fail;
        m4a_rewind(r);
    } else if (r->mi.fmt == MF_OPUS) {
        if (ogg_parse(r->f, &r->o, &r->mi)) goto fail;
        r->c.f = r->f;
        if (ogg_cursor_page(&r->c, r->o.audio_off)) goto fail;
    } else if (r->mi.fmt == MF_MP3) {
        if (mp3_open(&r->p, r->f, &r->mi)) goto fail;
    } else {
        goto fail;
    }
    if (mi_out) *mi_out = r->mi;
    return r;
fail:
    mr_close(r);
    return NULL;
}

int mr_read(media_reader_t *r, uint8_t *buf, size_t cap, size_t *len, uint32_t *samples)
{
    if (r->mi.fmt == MF_MP3) return mp3_read(&r->p, buf, cap, len, samples);
    if (r->mi.fmt == MF_M4A) {
        if (r->sample >= r->m.nsamples) return 0;
        uint32_t sz = r->m.fixed_size ? r->m.fixed_size : r->m.sizes[r->sample];
        *len = sz;
        if (sz <= cap && (fseek(r->f, (long)r->off, SEEK_SET) || fread(buf, 1, sz, r->f) != sz)) return -1;
        *samples = 1024;
        r->off += sz;
        r->sample++;
        r->pos_samples += 1024;
        if (++r->in_chunk >= per_chunk(r)) {
            r->in_chunk = 0;
            if (++r->chunk < r->m.nchunks) r->off = r->m.chunks[r->chunk];
        }
        return 1;
    }
    if (r->mi.fmt == MF_OPUS) {
        uint64_t g;
        if (ogg_next_packet(&r->c, buf, cap, len, &g) != 1) return 0;
        *samples = *len <= cap ? opus_packet_samples(buf, *len) : 960;
        r->pos_samples += *samples;
        if (g != UINT64_MAX) r->pos_samples = g;          /* resync on page ends */
        return 1;
    }
    return -1;
}

int mr_seek_ms(media_reader_t *r, uint32_t ms)
{
    if (r->mi.fmt == MF_MP3) return mp3_seek(&r->p, (uint64_t)ms * r->mi.sample_rate / 1000 + r->mi.pre_skip);
    if (r->mi.fmt == MF_M4A) {
        uint64_t target = (uint64_t)ms * r->mi.sample_rate / 1000 / 1024;
        if (target >= r->m.nsamples) target = r->m.nsamples ? r->m.nsamples - 1 : 0;
        m4a_rewind(r);
        while (r->sample < target) {
            uint32_t sz = r->m.fixed_size ? r->m.fixed_size : r->m.sizes[r->sample];
            r->off += sz;
            r->sample++;
            r->pos_samples += 1024;
            if (++r->in_chunk >= per_chunk(r)) {
                r->in_chunk = 0;
                if (++r->chunk < r->m.nchunks) r->off = r->m.chunks[r->chunk];
            }
        }
        return 0;
    }
    if (r->mi.fmt == MF_OPUS) {
        /* start on the page after the last one ending ≥ 80 ms before the target (decoder pre-roll) */
        uint64_t target = (uint64_t)ms * 48 + r->mi.pre_skip;
        uint64_t want = target > 3840 ? target - 3840 : 0;
        long off = r->o.audio_off, start = off;
        uint64_t start_g = 0;
        ogg_page_t pg;
        while (ogg_read_page(r->f, off, &pg) == 0) {
            long next = pg.body_off + (long)pg.body_len;
            if (pg.granule != UINT64_MAX && pg.granule <= want) { start = next; start_g = pg.granule; }
            if (pg.granule != UINT64_MAX && pg.granule > want) break;
            off = next;
        }
        if (ogg_cursor_page(&r->c, start)) return -1;
        r->pos_samples = start_g;
        return 0;
    }
    return -1;
}

uint64_t mr_raw_samples(const media_reader_t *r) { return r->mi.fmt == MF_MP3 ? r->p.pos : r->pos_samples; }
bool mr_pos_exact(const media_reader_t *r) { return r->mi.fmt != MF_MP3 || r->p.exact; }

uint32_t mr_pos_ms(const media_reader_t *r)
{
    if (r->mi.fmt == MF_MP3) {
        uint64_t s = r->p.pos > r->mi.pre_skip ? r->p.pos - r->mi.pre_skip : 0;
        return (uint32_t)(s * 1000 / r->mi.sample_rate);
    }
    if (r->mi.fmt == MF_OPUS) {
        uint64_t s = r->pos_samples > r->mi.pre_skip ? r->pos_samples - r->mi.pre_skip : 0;
        return (uint32_t)(s / 48);
    }
    return r->mi.sample_rate ? (uint32_t)(r->pos_samples * 1000 / r->mi.sample_rate) : 0;
}

void mr_close(media_reader_t *r)
{
    if (!r) return;
    if (r->f) fclose(r->f);
    mp3_close(&r->p);
    mp4_free(&r->m);
    free(r->o.tags);
    free(r);
}
