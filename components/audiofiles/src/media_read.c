#include "audiofiles/media_read.h"
#include "audiofiles/mp3_file.h"
#include "audiofiles/asf_file.h"
#include "audiofiles/bigfile.h"
#include "audiofiles/pcm_conv.h"
#include "audiofiles/flac_file.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* ---- sound that is made, not read ------------------------------------------------ */
static const media_made_t *s_made;
void media_read_made(const media_made_t *made) { s_made = made; }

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

static bool is_ours(const uint8_t *encoder, size_t n) { return n >= 9 && !memcmp(encoder, "Tape Deck", 9); }

static void from_tag(media_info_t *mi, const char *v, size_t n)
{
    for (int i = 1; i < FROM_KINDS; i++) if (strlen(media_from_word(i)) == n && !memcmp(media_from_word(i), v, n)) mi->from = (uint8_t)i;
}
/* Recordings from before there was that tag: only the radio's have the address of a stream, and only the microphones' that genre */
static void from_guess(media_info_t *mi)
{
    if (mi->from) return;
    mi->from = !mi->ours ? FROM_IMPORTED : !strcmp(mi->genre, "Field Recording") ? FROM_LIVE : mi->source[0] ? FROM_BLUETOOTH : FROM_IMPORTED;
}

media_fmt_t media_fmt_from_path(const char *path)
{
    const char *dot = strrchr(path, '.');
    if (!dot) return MF_UNKNOWN;
    if (!strcasecmp(dot, ".m4a") || !strcasecmp(dot, ".mp4") || !strcasecmp(dot, ".aac")) return MF_M4A;
    if (!strcasecmp(dot, ".opus") || !strcasecmp(dot, ".ogg")) return MF_OPUS;
    if (!strcasecmp(dot, ".mp3")) return MF_MP3;
    if (!strcasecmp(dot, ".wav")) return MF_WAV;
    if (!strcasecmp(dot, ".aif") || !strcasecmp(dot, ".aiff") || !strcasecmp(dot, ".aifc")) return MF_AIFF;
    if (!strcasecmp(dot, ".flac")) return MF_FLAC;
    if (!strcasecmp(dot, ".wma")) return MF_WMA;
    if (s_made && !strcasecmp(dot, s_made->ext)) return MF_SCAPE;
    return MF_UNKNOWN;
}

/* ================================ MP4 ============================================ */
typedef struct { uint32_t first_chunk, per_chunk; } stsc_t;

typedef struct {
    uint8_t  *moov;          /* whole moov box */
    size_t    moov_len;
    uint64_t  moov_off;      /* file offset of moov */
    uint32_t *sizes;         /* stsz */
    uint32_t  nsamples, fixed_size;
    stsc_t   *stsc;          uint32_t nstsc;
    uint64_t *chunks;        uint32_t nchunks;
    uint32_t  timescale;
    uint64_t  cover_off;     size_t cover_len;
    size_t    lyr_at, lyr_len;                 /* in moov */
    uint32_t  per;                             /* samples a frame, as they come out */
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
    if (ch >= 1 && ch <= 7) mi->channels = ch == 7 ? 8 : (uint8_t)ch;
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

static uint16_t kbps_of(uint64_t bytes, uint32_t ms)
{
    const uint64_t k = ms ? (bytes * 8 + ms / 2) / ms : 0;
    return k > UINT16_MAX ? UINT16_MAX : (uint16_t)k;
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
            else if (!memcmp(type, "\xA9" "day", 4)) copy_str(mi->date, sizeof mi->date, v, vl);
            else if (!memcmp(type, "\xA9gen", 4)) copy_str(mi->genre, sizeof mi->genre, v, vl);
            else if (!memcmp(type, "\xA9too", 4)) mi->ours = is_ours(v, vl);
            else if (!memcmp(type, "\xA9lyr", 4)) { m->lyr_at = (size_t)d + 8; m->lyr_len = vl; }
            else if (!memcmp(type, "trkn", 4) && vl >= 6) { mi->track_no = be16(v + 2); mi->track_total = be16(v + 4); }
            else if (!memcmp(type, "covr", 4) && vl > 4) {
                mi->has_cover = true;
                m->cover_off = (uint64_t)m->moov_off + (uint64_t)(d + 8);
                m->cover_len = vl;
            } else if (!memcmp(type, "----", 4)) {
                size_t ne;
                long n = box_find(b, p + 8, p + size, "name", &ne);
                if (n >= 0 && ne - (size_t)n == 4 + 7 && !memcmp(b + n + 4, "partial", 7)) mi->partial = vl && v[0] == '1';
                if (n >= 0 && ne - (size_t)n == 4 + 8 && !memcmp(b + n + 4, "recorded", 8)) copy_str(mi->date, sizeof mi->date, v, vl);
                if (n >= 0 && ne - (size_t)n == 4 + 6 && !memcmp(b + n + 4, "source", 6)) copy_str(mi->source, sizeof mi->source, v, vl);
                if (n >= 0 && ne - (size_t)n == 4 + 5 && !memcmp(b + n + 4, "place", 5)) copy_str(mi->place, sizeof mi->place, v, vl);
                if (n >= 0 && ne - (size_t)n == 4 + 4 && !memcmp(b + n + 4, "from", 4)) from_tag(mi, (const char *)v, vl);
                if (n >= 0 && ne - (size_t)n == 4 + 10 && !memcmp(b + n + 4, "stream_url", 10) && !mi->from) mi->from = FROM_RADIO;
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

/* Box alac in the entry of that name: 4 bytes, then what the decoder wants: samples a frame, 0, bits, 3 numbers of its own, channels,
 * longest run, largest frame, bit rate, sample rate */
static bool alac_info(mp4_t *m, size_t kids, size_t end, media_info_t *mi)
{
    size_t e, we;
    long at = box_find(m->moov, kids, end, "alac", &e);
    if (at < 0) {                                         /* QuickTime */
        const long wave = box_find(m->moov, kids, end, "wave", &we);
        if (wave >= 0) at = box_find(m->moov, (size_t)wave, we, "alac", &e);
    }
    if (at < 0 || (size_t)at + 4 + sizeof mi->alac > e) return false;
    memcpy(mi->alac, m->moov + at + 4, sizeof mi->alac);
    const wav_fmt_t f = { .rate = be32(mi->alac + 20), .channels = mi->alac[9], .bits = mi->alac[5] };
    const uint32_t div = pconv_div(&f), per = be32(mi->alac);
    if (f.rate > 192000 || f.rate / div < 8000 || !f.channels || f.channels > CM_MAX || per < 64 || per > 16384 || per % div ||
        (f.bits != 16 && f.bits != 20 && f.bits != 24 && f.bits != 32)) return false;
    mi->fmt = MF_ALAC;
    mi->channels = f.channels;
    mi->bits = f.bits;
    mi->file_rate = f.rate;
    mi->sample_rate = f.rate / div;                       /* as it comes out of the deck's decoder (play/decoder.c) */
    m->per = per / div;
    return true;
}

/* Loads moov and parses it; tables only when want_tables. */
static int mp4_parse(bf_t *f, mp4_t *m, media_info_t *mi, bool want_tables)
{
    memset(m, 0, sizeof *m);
    /* walk top-level boxes to find moov (it may follow a large mdat) */
    uint64_t pos = 0;
    for (;;) {
        uint8_t h[16];
        if (bf_seek(f, pos) || bf_read(f, h, 8) != 8) return -1;
        uint64_t size = be32(h);
        size_t hdr = 8;
        if (size == 1) {
            if (bf_read(f, h + 8, 8) != 8) return -1;
            size = be64(h + 8);
            hdr = 16;
        }
        if (size == 0) {                       /* to end of file */
            size = bf_size(f) - pos;
        }
        if (size < hdr) return -1;
        if (!memcmp(h + 4, "moov", 4)) {
            if (size > 16u * 1024 * 1024) return -1;
            m->moov_len = (size_t)size;
            m->moov_off = pos;
            m->moov = malloc(m->moov_len);
            if (!m->moov || bf_seek(f, pos) || bf_read(f, m->moov, m->moov_len) != m->moov_len) return -1;
            break;
        }
        if (size > bf_size(f)) return -1;
        pos += size;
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
    const bool alac = !memcmp(b + ent + 4, "alac", 4);
    if ((!alac && memcmp(b + ent + 4, "mp4a", 4)) || ent_end > e) return -1;
    m->per = 1024;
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
    if (esds >= 0 && !alac) parse_esds(b + esds, b + ee, mi);
    if (alac && !alac_info(m, kids, ent_end, mi)) return -1;

    long stts = box_find(b, (size_t)stbl, stbl_end, "stts", &e);
    if (stts >= 0) {
        uint32_t n = be32(b + stts + 4);
        uint64_t total = 0;
        for (uint32_t i = 0; i < n && (size_t)stts + 8 + i * 8 + 8 <= e; i++)
            total += (uint64_t)be32(b + stts + 8 + i * 8) * be32(b + stts + 12 + i * 8);
        mi->total_samples = m->timescale == mi->sample_rate ? total : (uint64_t)((double)total * mi->sample_rate / m->timescale + 0.5);
    }
    mi->duration_ms = (uint32_t)(dur * 1000 / m->timescale);

    long stsz = box_find(b, (size_t)stbl, stbl_end, "stsz", &e);
    if (stsz < 0) return -1;
    m->fixed_size = be32(b + stsz + 4);
    m->nsamples = be32(b + stsz + 8);
    mi->frame_count = m->nsamples;
    if (!m->fixed_size && (size_t)stsz + 12 + (size_t)m->nsamples * 4 > e) return -1;
    uint32_t mx = m->fixed_size;
    uint64_t sum = (uint64_t)m->fixed_size * m->nsamples;
    for (uint32_t i = 0; !m->fixed_size && i < m->nsamples; i++) {
        uint32_t s = be32(b + stsz + 12 + i * 4);
        if (s > mx) mx = s;
        sum += s;
    }
    mi->max_frame = mx;
    mi->kbps = kbps_of(sum, mi->duration_ms);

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
    uint64_t off, body_off;
    size_t   body_len;
} ogg_page_t;

static int ogg_read_page(bf_t *f, uint64_t off, ogg_page_t *pg)
{
    if (bf_seek(f, off) || bf_read(f, pg->hdr, 27) != 27) return -1;
    if (memcmp(pg->hdr, "OggS", 4) || pg->hdr[4] != 0) return -1;
    pg->nseg = pg->hdr[26];
    if (bf_read(f, pg->hdr + 27, (size_t)pg->nseg) != (size_t)pg->nseg) return -1;
    pg->flags = pg->hdr[5];
    pg->granule = le64(pg->hdr + 6);
    pg->off = off;
    pg->body_off = off + 27 + (uint64_t)pg->nseg;
    pg->body_len = 0;
    for (int i = 0; i < pg->nseg; i++) pg->body_len += pg->hdr[27 + i];
    return 0;
}

/* Reads one complete packet starting at the current lacing position. Generic packet assembler. */
typedef struct {
    bf_t      *f;
    ogg_page_t pg;
    bool       have_page;
    int        seg;           /* next lacing index in pg */
    uint64_t   read_off;      /* file offset of the next body byte */
    uint64_t   next_page;     /* offset of the page after pg */
} ogg_cursor_t;

static int ogg_cursor_page(ogg_cursor_t *c, uint64_t off)
{
    if (ogg_read_page(c->f, off, &c->pg)) { c->have_page = false; return -1; }
    c->have_page = true;
    c->seg = 0;
    c->read_off = c->pg.body_off;
    c->next_page = c->pg.body_off + c->pg.body_len;
    return 0;
}
/* on a new page: past the end of a packet that began on the one before */
static void ogg_cursor_whole(ogg_cursor_t *c)
{
    if (!(c->pg.flags & 1)) return;
    while (c->seg < c->pg.nseg) {
        const uint8_t l = c->pg.hdr[27 + c->seg++];
        c->read_off += l;
        if (l < 255) break;
    }
}

/* returns 1 = packet (len may exceed cap: then truncated & flagged by *len > cap), 0 = EOF */
static int ogg_next_packet(ogg_cursor_t *c, uint8_t *buf, size_t cap, size_t *len, uint64_t *end_granule)
{
    size_t n = 0;
    for (;;) {
        if (!c->have_page || c->seg >= c->pg.nseg) {
            if (!c->have_page && n == 0) return 0;
            if (ogg_cursor_page(c, c->next_page)) return 0;
            if (n == 0) { ogg_cursor_whole(c); continue; }
        }
        uint8_t l = c->pg.hdr[27 + c->seg++];
        if (n + l <= cap) {
            if (bf_seek(c->f, c->read_off) || bf_read(c->f, buf + n, l) != l) return 0;
        }
        n += l;
        c->read_off += l;
        if (l < 255) {
            *len = n;
            bool last = true;                            /* the page's time is that of the last packet that ends on it */
            for (int i = c->seg; i < c->pg.nseg; i++) last &= c->pg.hdr[27 + i] == 255;
            if (end_granule) *end_granule = last ? c->pg.granule : UINT64_MAX;
            return 1;
        }
    }
}

typedef struct {
    uint8_t  *tags;           /* OpusTags packet, or Vorbis's second */
    size_t    tags_len, tags_at;              /* where they begin in it */
    uint8_t  *head;           /* Vorbis: its first header, then its third */
    uint16_t  block[2];       /* and the samples of a short and a long block, */
    uint8_t   mode_bits;      /* which one it is, is in the first byte of a packet */
    uint64_t  mode_long;
    uint64_t  audio_off;      /* first page after the headers */
    uint64_t  last_granule;
    bool      multi;          /* packets hold several streams, all but the last with their length */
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

/* Where the image is in a FLAC picture block; its length, 0 if damaged.
 * type, mime len, mime, desc len, desc, w, h, depth, colours, data len, data */
static uint32_t picture_in(const uint8_t *b, size_t n, size_t *at)
{
    size_t q = 4;
    for (int k = 0; k < 2 && q + 4 <= n; k++) { uint32_t l = be32(b + q); q = l > n ? n : q + 4 + l; }
    q += 16;
    if (q + 4 > n) return 0;
    uint32_t len = be32(b + q);
    *at = q + 4;
    return len <= n - *at ? len : 0;
}

/* walks the tags of Opus (after "OpusTags") and FLAC; picture != NULL extracts the first picture block's image */
static void parse_comments(const uint8_t *t, size_t n, media_info_t *mi, uint8_t **picture, size_t *pic_len)
{
    if (n < 8) return;
    size_t p = 0;
    uint32_t vl = le32(t + p);
    if (vl > n - 8) return;                              /* sizes from a file: never add them before checking */
    mi->ours = is_ours(t + 4, vl);
    p += 4 + vl;
    uint32_t count = le32(t + p);
    p += 4;
    for (uint32_t i = 0; i < count && p + 4 <= n; i++) {
        uint32_t l = le32(t + p);
        p += 4;
        if (l > n - p) return;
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
        else if (KEY("TAPEDECK_RECORDED") || (KEY("DATE") && !mi->date[0])) copy_str(mi->date, sizeof mi->date, v, val_len);
        else if (KEY("LOCATION")) copy_str(mi->place, sizeof mi->place, v, val_len);
        else if (KEY("TAPEDECK_STEMS")) mi->stems = val_len == 12 && !memcmp(v, "music,vocals", 12);
        else if (KEY("TAPEDECK_FROM")) from_tag(mi, (const char *)v, val_len);
        else if (KEY("TAPEDECK_SOURCE")) copy_str(mi->source, sizeof mi->source, v, val_len);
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
                size_t q;
                uint32_t dl = picture_in(raw, rl, &q);
                if (dl) {
                    memmove(raw, raw + q, dl);
                    *picture = raw;
                    *pic_len = dl;
                    continue;
                }
                free(raw);
            }
        }
#undef KEY
    }
}

static void ogg_tags(const oggi_t *o, media_info_t *mi, uint8_t **picture, size_t *pic_len)
{
    if (o->tags_len > o->tags_at) parse_comments(o->tags + o->tags_at, o->tags_len - o->tags_at, mi, picture, pic_len);
}

/* ---- Vorbis: how long a packet is. It has the number of its mode, and the modes are at the very end of the third header, behind
 * tables of any length. So that is read backwards: n bits that end `back` bits before the end */
static uint32_t bits_back(const uint8_t *b, size_t bits, size_t *back, int n)
{
    uint32_t v = 0;
    for (int i = 0; i < n; i++) {
        const size_t at = bits - 1 - (*back)++;
        v = v << 1 | (b[at / 8] >> (at % 8) & 1);
    }
    return v;
}

static bool vorbis_modes(oggi_t *o, const uint8_t *setup, size_t len)
{
    const size_t bits = len * 8;
    size_t back = 0;
    while (back < bits && !bits_back(setup, bits, &back, 1)) if (back > 8) return false;     /* the bit after the last */
    /* a mode: 8 bits of mapping, 16 and 16 bits of 0, long or not. Before the first is how many there are, less one, in 6 bits */
    int modes = 0;
    size_t at = back;
    for (int n = 1; n <= 64 && at + 41 + 6 <= bits; n++) {
        if (bits_back(setup, bits, &at, 8) > 63 || bits_back(setup, bits, &at, 16) || bits_back(setup, bits, &at, 16)) break;
        at++;
        size_t look = at;
        if (bits_back(setup, bits, &look, 6) + 1 == (uint32_t)n) modes = n;
    }
    if (!modes) return false;
    for (int i = modes - 1; i >= 0; i--) {
        back += 40;
        if (bits_back(setup, bits, &back, 1)) o->mode_long |= 1ull << i;
    }
    while (1 << o->mode_bits < modes) o->mode_bits++;
    return true;
}

/* 0: no sound. *last: the block before it, 0 after a seek: such a one only starts the decoder */
static uint32_t vorbis_samples(const oggi_t *o, uint8_t first, uint16_t *last)
{
    if (first & 1) return 0;
    const uint16_t now = o->block[o->mode_long >> (first >> 1 & ((1 << o->mode_bits) - 1)) & 1], was = *last;
    *last = now;
    return was ? (was + now) / 4u : 0;
}

static char *text_of(const uint8_t *v, size_t n)
{
    char *t = n && n <= 256 * 1024 ? malloc(n + 1) : NULL;
    if (t) { memcpy(t, v, n); t[n] = 0; }
    return t;
}

static char *comment_lyrics(const uint8_t *t, size_t n)
{
    static const char *const keys[] = { "SYNCEDLYRICS=", "LYRICS=", "UNSYNCEDLYRICS=" };      /* best first */
    if (n < 8 || le32(t) > n - 8) return NULL;
    const uint8_t *best = NULL;
    size_t best_len = 0, p = 4 + le32(t);
    int rank = 3;
    uint32_t count = le32(t + p);
    p += 4;
    for (uint32_t i = 0; i < count && p + 4 <= n; i++) {
        uint32_t l = le32(t + p);
        p += 4;
        if (l > n - p) break;
        for (int k = 0; k < rank; k++) {
            size_t kl = strlen(keys[k]);
            if (l > kl && !strncasecmp((const char *)t + p, keys[k], kl)) { rank = k; best = t + p + kl; best_len = l - kl; }
        }
        p += l;
    }
    return best ? text_of(best, best_len) : NULL;
}

static void ogg_length(bf_t *f, oggi_t *o, media_info_t *mi)
{
    /* granule of the last page */
    uint64_t size = bf_size(f), from = size > 65536 + 27 ? size - 65536 - 27 : 0;
    uint8_t *tail = malloc((size_t)(size - from));
    if (tail && bf_seek(f, from) == 0 && bf_read(f, tail, (size_t)(size - from)) == (size_t)(size - from)) {
        for (long i = (long)(size - from) - 27; i >= 0; i--) {
            if (!memcmp(tail + i, "OggS", 4) && tail[i + 4] == 0) {
                uint64_t g = le64(tail + i + 6);
                if (g != UINT64_MAX) { o->last_granule = g; break; }
            }
        }
    }
    free(tail);
    if (o->last_granule > mi->pre_skip) {
        mi->total_samples = o->last_granule - mi->pre_skip;
        mi->duration_ms = (uint32_t)(mi->total_samples * 1000 / mi->sample_rate);
        mi->kbps = kbps_of(size > o->audio_off ? size - o->audio_off : 0, mi->duration_ms);
    }
}

/* a header that can be big (cover art): its size first, by walking the lacing. malloc'd */
static uint8_t *whole_packet(ogg_cursor_t *c, size_t *len)
{
    ogg_cursor_t probe = *c;
    size_t n;
    if (ogg_next_packet(&probe, NULL, 0, &n, NULL) != 1 || n > 32u * 1024 * 1024) return NULL;
    uint8_t *b = malloc(n ? n : 1);
    if (b && ogg_next_packet(c, b, n, len, NULL) == 1) return b;
    free(b);
    return NULL;
}

static void ogg_free(oggi_t *o)
{
    free(o->tags);
    free(o->head);
    o->tags = o->head = NULL;
}

/* head: the first of its three headers */
static int vorbis_parse(bf_t *f, ogg_cursor_t *c, oggi_t *o, const uint8_t *head, media_info_t *mi)
{
    enum { NAME = 7, FIRST = 30 - NAME };
    mi->fmt = MF_VORBIS;
    mi->channels = head[11];
    mi->sample_rate = le32(head + 12);
    o->block[0] = (uint16_t)(1u << (head[28] & 15));
    o->block[1] = (uint16_t)(1u << (head[28] >> 4));
    if (!mi->channels || mi->channels > CM_MAX || mi->sample_rate < 8000 || mi->sample_rate > 48000 || o->block[0] < 64 || o->block[1] > 8192 || o->block[0] > o->block[1]) return -1;
    cm_default(&mi->map, mi->channels);
    if (!(o->tags = whole_packet(c, &o->tags_len))) return -1;
    o->tags_at = o->tags_len > 7 && !memcmp(o->tags, "\3vorbis", 7) ? 7 : o->tags_len;
    size_t n = 0;
    uint8_t *setup = whole_packet(c, &n);
    bool ok = setup && n > NAME && n < 256 * 1024 && !memcmp(setup, "\5vorbis", 7) && vorbis_modes(o, setup + NAME, n - NAME) && (o->head = malloc(FIRST + n - NAME));
    if (ok) {
        memcpy(o->head, head + NAME, FIRST);
        memcpy(o->head + FIRST, setup + NAME, n - NAME);
        mi->vorbis[0] = o->head;
        mi->vorbis_len[0] = FIRST;
        mi->vorbis[1] = o->head + FIRST;
        mi->vorbis_len[1] = (uint32_t)(n - NAME);
    }
    free(setup);
    if (!ok) return -1;
    o->audio_off = c->next_page;                         /* audio starts on a fresh page */
    ogg_tags(o, mi, NULL, NULL);
    ogg_length(f, o, mi);
    return 0;
}

static int ogg_parse(bf_t *f, oggi_t *o, media_info_t *mi)
{
    memset(o, 0, sizeof *o);
    ogg_cursor_t c = { .f = f };
    if (ogg_cursor_page(&c, 0)) return -1;
    uint8_t head[21 + 255];
    size_t hl;
    if (ogg_next_packet(&c, head, sizeof head, &hl, NULL) != 1 || hl < 19 || hl > sizeof head) return -1;
    if (hl >= 30 && !memcmp(head, "\1vorbis", 7)) return vorbis_parse(f, &c, o, head, mi);
    if (memcmp(head, "OpusHead", 8)) return -1;
    const uint8_t ch = mi->channels = head[9], family = head[18];
    cm_default(&mi->map, ch);
    if (family) {                                        /* streams, then how many of them are stereo */
        const uint8_t ns = head[19], nc = head[20];
        if (hl < 21 || !ns || nc > ns) return -1;
        if ((family == 1 || family == 255) && ch >= 1 && ch <= CM_MAX && ns <= CM_MAX && hl >= 21u + ch) {
            mi->streams = ns;
            mi->coupled = nc;
            memcpy(mi->stream_map, head + 21, ch);
            for (int i = 0; i < ch; i++) if (mi->stream_map[i] >= ns + nc) mi->stream_map[i] = 255;
            if (family == 1) cm_opus(&mi->map, ch); else cm_unplaced(&mi->map, ch);
        } else {                                         /* ambisonics, or more than we have room for */
            o->multi = ns > 1;
            mi->channels = nc ? 2 : 1;
            if (ch > mi->channels) mi->file_channels = ch;
            cm_default(&mi->map, mi->channels);
        }
    }
    if (mi->channels < 1 || (!mi->streams && mi->channels > 2)) return -1;
    mi->pre_skip = (uint16_t)(head[10] | head[11] << 8);
    mi->sample_rate = 48000;

    if (!(o->tags = whole_packet(&c, &o->tags_len))) return -1;
    o->audio_off = c.next_page;                          /* audio starts on a fresh page */
    o->tags_at = o->tags_len >= 16 && !memcmp(o->tags, "OpusTags", 8) ? 8 : o->tags_len;
    ogg_tags(o, mi, NULL, NULL);
    if ((mi->stems = mi->stems && mi->channels == 4 && mi->streams == 2 && mi->coupled == 2)) {
        mi->channels = 2;
        mi->file_channels = 4;
        cm_default(&mi->map, 2);
    }
    ogg_length(f, o, mi);
    return 0;
}

/* The first stream of a multi-stream packet as a packet of its own, in place: its length field goes
 * (RFC 6716 appendix B). Only one frame per packet, which is what 20 ms encoders write. 0 = can't. */
static size_t first_stream(uint8_t *p, size_t n)
{
    if (n < 2 || (p[0] & 3)) return 0;
    size_t hdr = p[1] < 252 ? 2 : 3;
    if (n < hdr) return 0;
    size_t l = p[1] < 252 ? p[1] : p[1] + 4u * p[2];
    if (hdr + l > n) return 0;
    memmove(p + 1, p + hdr, l);
    return 1 + l;
}

/* RFC 6716, section 3 and appendix B: in a self-delimited packet the length of the last frame (or of
 * every frame, when they are all alike) is written down as well. Without it, it's an ordinary one. */
static size_t frame_len(const uint8_t *p, size_t n, size_t *at)
{
    if (*at >= n) return SIZE_MAX;
    size_t v = p[(*at)++];
    if (v < 252) return v;
    return *at < n ? v + 4u * p[(*at)++] : SIZE_MAX;
}

size_t opus_stream(const uint8_t *pkt, size_t len, size_t *pos, bool last, uint8_t *out, size_t cap)
{
    if (*pos >= len) return 0;
    const uint8_t *p = pkt + *pos;
    size_t n = len - *pos, at = 1, hn = 1, body = 0, pad = 0, l;
    if (last) {                                          /* it isn't delimited */
        if (n > cap) return 0;
        memcpy(out, p, n);
        *pos = len;
        return n;
    }
    uint8_t h[1 + 1 + 2 * 48];
    h[0] = p[0];
    int code = p[0] & 3, frames = code == 0 ? 1 : 2;
    bool vbr = code == 2;
    if (code == 3) {
        if (at >= n) return 0;
        const uint8_t c = p[at++];
        frames = c & 0x3F;
        vbr = c & 0x80;
        if (!frames || frames > 48) return 0;
        if (c & 0x40) {
            uint8_t b;
            do { if (at >= n) return 0; b = p[at++]; pad += b == 255 ? 254 : b; } while (b == 255);
        }
        h[hn++] = c & 0xBF;                              /* the padding is left out */
    }
    for (int i = 0; i < (vbr ? frames : 1); i++) {
        size_t was = at;
        if ((l = frame_len(p, n, &at)) == SIZE_MAX) return 0;
        body += vbr ? l : l * (size_t)frames;
        if (vbr && i < frames - 1) { memcpy(h + hn, p + was, at - was); hn += at - was; }
    }
    if (at + body + pad > n || hn + body > cap) return 0;
    memcpy(out, h, hn);
    memcpy(out + hn, p + at, body);
    *pos += at + body + pad;
    return hn + body;
}

/* ================================ WAV ============================================ */
#define WAV_BLOCK 1024                     /* frames that come out at a time */

/* rate, channels and length as they come out of pconv */
static int pcm_info(const wav_info_t *w, media_info_t *mi)
{
    uint32_t div = pconv_div(&w->fmt);
    if (w->fmt.rate > 192000 || w->fmt.rate / div < 8000) return -1;
    mi->sample_rate = w->fmt.rate / div;
    mi->channels = w->fmt.channels;
    mi->total_samples = w->frames / div;
    mi->duration_ms = (uint32_t)(w->frames * 1000 / w->fmt.rate);
    mi->file_rate = w->fmt.rate;
    mi->bits = w->fmt.bits;
    mi->kbps = kbps_of(w->frames * wav_frame_bytes(&w->fmt), mi->duration_ms);
    return 0;
}

static int wav_info(bf_t *f, wav_info_t *w, media_info_t *mi)
{
    const bool aiff = mi->fmt == MF_AIFF;
    if ((aiff ? aiff_parse(f, w) : wav_parse(f, w)) || pcm_info(w, mi)) return -1;
    if (w->placed) cm_from_mask(&mi->map, mi->channels, w->mask);
    else cm_default(&mi->map, mi->channels);
    memcpy(mi->title, w->title, sizeof mi->title);
    memcpy(mi->artist, w->artist, sizeof mi->artist);
    memcpy(mi->album, w->album, sizeof mi->album);
    memcpy(mi->genre, w->genre, sizeof mi->genre);
    memcpy(mi->source, w->source, sizeof mi->source);
    snprintf(mi->date, sizeof mi->date, "%.23s", w->recorded);
    memcpy(mi->place, w->place, sizeof mi->place);
    mi->ours = w->ours;
    from_tag(mi, w->from, strlen(w->from));
    mi->track_no = w->track_no;
    if (w->id3_at && w->id3_at < UINT32_MAX) id3_names(f, (uint32_t)w->id3_at, mi);
    return 0;
}

/* ================================ FLAC =========================================== */
#define TAGS_MAX (1024u * 1024)            /* a cover may be in there, in base 64 */

static uint8_t *part_of(bf_t *f, uint64_t at, uint32_t len)
{
    uint8_t *b = len ? malloc(len) : NULL;
    if (b && (bf_seek(f, at) || bf_read(f, b, len) != len)) { free(b); b = NULL; }
    return b;
}

/* the speakers the channels are for, if the file says so */
static bool mask_of(const uint8_t *t, size_t n, uint32_t *mask)
{
    static const char key[] = "WAVEFORMATEXTENSIBLE_CHANNEL_MASK=";
    if (n < 8 || le32(t) > n - 8) return false;
    size_t p = 4 + le32(t);
    uint32_t count = le32(t + p);
    p += 4;
    for (uint32_t i = 0; i < count && p + 4 <= n; i++) {
        uint32_t l = le32(t + p);
        p += 4;
        if (l > n - p) return false;
        if (l >= sizeof key && !strncasecmp((const char *)t + p, key, sizeof key - 1)) {
            char b[16];
            copy_str(b, sizeof b, t + p + sizeof key - 1, l - (sizeof key - 1));
            *mask = (uint32_t)strtoul(b, NULL, 0);
            return true;
        }
        p += l;
    }
    return false;
}

static int flac_info(bf_t *f, flac_info_t *fi, wav_info_t *w, media_info_t *mi)
{
    if (flac_parse(f, fi)) return -1;
    if (!fi->frames) fi->frames = flac_count(f, fi);          /* a recording that was cut off */
    memset(w, 0, sizeof *w);
    w->fmt = fi->fmt;
    w->frames = fi->frames;
    if (!fi->frames || pcm_info(w, mi)) return -1;
    mi->has_cover = fi->art_len != 0;
    mi->bits = fi->bits;
    mi->kbps = kbps_of(fi->end > fi->start ? fi->end - fi->start : 0, mi->duration_ms);
    uint8_t *t = fi->tags_len <= TAGS_MAX ? part_of(f, fi->tags_at, fi->tags_len) : NULL;
    cm_default(&mi->map, mi->channels);
    uint32_t mask;
    if (t) {
        parse_comments(t, fi->tags_len, mi, NULL, NULL);
        if (mask_of(t, fi->tags_len, &mask)) cm_from_mask(&mi->map, mi->channels, mask);
    }
    free(t);
    return 0;
}

/* ================================ WMA ============================================ */
static void wma_text(void *ctx, const char *name, const uint8_t *u, size_t n, uint32_t number, bool is_number)
{
    media_info_t *mi = ctx;
    char b[MR_STR] = "";
    if (is_number) snprintf(b, sizeof b, "%u", (unsigned)number); else id3_text(b, sizeof b, 1, u, n);
    if (!*b) return;
    if (!strcmp(name, "Title")) snprintf(mi->title, sizeof mi->title, "%s", b);
    else if (!strcmp(name, "Author")) snprintf(mi->artist, sizeof mi->artist, "%s", b);
    else if (!strcmp(name, "WM/AlbumTitle")) snprintf(mi->album, sizeof mi->album, "%s", b);
    else if (!strcmp(name, "WM/Genre")) id3_genre(mi, b);
    else if (!strcmp(name, "WM/Year")) snprintf(mi->date, sizeof mi->date, "%.23s", b);
    else if (!strcmp(name, "WM/TrackNumber")) {
        mi->track_no = (uint16_t)strtoul(b, NULL, 10);
        const char *of = strchr(b, '/');
        if (of) mi->track_total = (uint16_t)strtoul(of + 1, NULL, 10);
    } else if (!strcmp(name, "WM/Track") && !mi->track_no) mi->track_no = (uint16_t)(strtoul(b, NULL, 10) + 1);      /* the old one counts from 0 */
}

static uint32_t wma_align(const media_info_t *mi) { return mi->wma[12] | (uint32_t)mi->wma[13] << 8; }
/* samples that always come together, and how many times so many are in a block. Its first byte says so, if frames may go on in the next one */
static uint32_t wma_frame(const media_info_t *mi)
{
    const bool one = mi->wma[0] == 0x60;
    return mi->sample_rate <= 16000 ? 512 : mi->sample_rate <= 22050 || (one && mi->sample_rate <= 32000) ? 1024 : 2048;
}
static uint32_t wma_samples(const media_info_t *mi, uint8_t head, bool first)
{
    if (!(mi->wma[mi->wma[0] == 0x60 ? 20 : 22] & 2)) return wma_frame(mi);
    const uint32_t n = head & 15;
    return n > (first ? 1u : 0u) ? (n - first) * wma_frame(mi) : 0;
}

/* Where in the sound the first frame of a block is whose time is ms. Frames that go on in the next block: its time is that of its bytes if every
 * second had as many, and what it begins with is 0.5 to 1 frames later; so it is known to the sample. fresh: the end of a frame, with
 * which it begins, is left out */
static uint64_t wma_place(const media_info_t *mi, uint32_t ms, bool fresh)
{
    const uint32_t f = wma_frame(mi);
    const uint64_t at = (uint64_t)ms * mi->sample_rate / 1000;
    if (!(mi->wma[mi->wma[0] == 0x60 ? 20 : 22] & 2)) return at;
    return ms ? (at + f * 5 / 4) / f * f + (fresh ? f : 0) : 0;
}

static int wma_info(bf_t *f, asf_t *a, media_info_t *mi)
{
    uint64_t ms = 0;
    if (asf_parse(f, a, &ms, wma_text, mi)) return -1;
    memcpy(mi->wma, a->fmt, sizeof mi->wma);
    mi->wma_len = a->fmt_len;
    const uint32_t kind = a->fmt[0] | (uint32_t)a->fmt[1] << 8;
    mi->locked = a->locked;
    mi->sample_rate = le32(a->fmt + 4);
    if (!a->fmt[2] || a->fmt[2] > CM_MAX || a->fmt[3] || !wma_align(mi) || wma_align(mi) > MEDIA_FRAME_MAX) return -1;
    if (!a->locked && ((kind != 0x160 && kind != 0x161) || a->fmt_len < (kind == 0x160 ? 22 : 24) || mi->sample_rate < 8000 || mi->sample_rate > 48000)) return -1;
    if (!mi->sample_rate) return -1;
    mi->channels = a->fmt[2];
    mi->max_frame = wma_align(mi);
    mi->kbps = (uint16_t)((le32(a->fmt + 8) * 8 + 500) / 1000);
    mi->duration_ms = ms > UINT32_MAX ? UINT32_MAX : (uint32_t)ms;
    mi->total_samples = ms * mi->sample_rate / 1000;
    mi->has_cover = a->cover_len != 0;
    return 0;
}

static bool is_mp4(const media_info_t *mi) { return mi->fmt == MF_M4A || mi->fmt == MF_ALAC; }
static bool is_ogg(const media_info_t *mi) { return mi->fmt == MF_OPUS || mi->fmt == MF_VORBIS; }
static bool is_pcm(const media_info_t *mi) { return mi->fmt == MF_WAV || mi->fmt == MF_AIFF || mi->fmt == MF_FLAC; }

bool media_playable(const media_info_t *mi) { return !mi->locked && mi->channels && (mi->channels <= 2 || is_pcm(mi) || mi->streams); }

/* AAC and MP3 have one order for each number of channels; the others have said what theirs is */
static void default_map(media_info_t *mi) { if (mi->map.n != mi->channels) cm_default(&mi->map, mi->channels); }

/* ================================ public ========================================== */
int media_probe(const char *path, media_info_t *mi)
{
    memset(mi, 0, sizeof *mi);
    mi->fmt = media_fmt_from_path(path);
    bf_t *f = bf_open(path, BF_READ);
    if (!f) return -1;
    int rc = -1;
    if (mi->fmt == MF_M4A) {
        mp4_t m;
        rc = mp4_parse(f, &m, mi, false);
        mp4_free(&m);
    } else if (mi->fmt == MF_OPUS) {
        oggi_t o;
        rc = ogg_parse(f, &o, mi);
        ogg_free(&o);
        mi->vorbis[0] = mi->vorbis[1] = NULL;
    } else if (mi->fmt == MF_WAV || mi->fmt == MF_AIFF) {
        wav_info_t w;
        rc = wav_info(f, &w, mi);
    } else if (mi->fmt == MF_FLAC) {
        wav_info_t w;
        flac_info_t fi;
        rc = flac_info(f, &fi, &w, mi);
    } else if (mi->fmt == MF_SCAPE) {
        rc = s_made ? s_made->info(f, mi) : -1;
    } else if (mi->fmt == MF_WMA) {
        asf_t a;
        rc = wma_info(f, &a, mi);
    } else if (mi->fmt == MF_MP3) {
        mp3_t m;
        rc = mp3_open(&m, f, mi);
        mp3_close(&m);
    }
    if (!rc) { default_map(mi); from_guess(mi); }
    bf_close(f);
    return rc;
}

char *media_lyrics(const char *path)
{
    media_info_t mi = { .fmt = media_fmt_from_path(path) };
    char *t = NULL;
    bf_t *f = mi.fmt == MF_MP3 || mi.fmt == MF_M4A || mi.fmt == MF_OPUS || mi.fmt == MF_FLAC || mi.fmt == MF_AIFF || mi.fmt == MF_WMA ? bf_open(path, BF_READ) : NULL;
    if (!f) return NULL;
    if (mi.fmt == MF_MP3) {
        t = mp3_lyrics(f);
    } else if (mi.fmt == MF_WMA) {
        asf_t a;
        uint64_t ms;
        uint8_t *b = !asf_parse(f, &a, &ms, NULL, NULL) && a.lyrics_len <= 256 * 1024 ? part_of(f, a.lyrics, a.lyrics_len) : NULL;
        const size_t cap = (size_t)a.lyrics_len * 3 / 2 + 2;
        if (b && (t = malloc(cap))) id3_text(t, cap, 1, b, a.lyrics_len);
        free(b);
        if (t && !*t) { free(t); t = NULL; }
    } else if (mi.fmt == MF_AIFF) {
        wav_info_t w;
        if (!aiff_parse(f, &w) && w.id3_at && w.id3_at < UINT32_MAX) t = id3_lyrics(f, (uint32_t)w.id3_at);
    } else if (mi.fmt == MF_M4A) {
        mp4_t m;
        if (mp4_parse(f, &m, &mi, false) == 0 && m.lyr_len) t = text_of(m.moov + m.lyr_at, m.lyr_len);
        mp4_free(&m);
    } else if (mi.fmt == MF_FLAC) {
        flac_info_t fi;
        uint8_t *b = !flac_parse(f, &fi) && fi.tags_len <= TAGS_MAX ? part_of(f, fi.tags_at, fi.tags_len) : NULL;
        if (b) t = comment_lyrics(b, fi.tags_len);
        free(b);
    } else {
        oggi_t o;
        if (ogg_parse(f, &o, &mi) == 0) t = comment_lyrics(o.tags + o.tags_at, o.tags_len - o.tags_at);
        ogg_free(&o);
    }
    bf_close(f);
    return t;
}

bool media_wm_album(const char *path, char out[37])
{
    uint8_t b[16];
    bf_t *f = media_fmt_from_path(path) == MF_MP3 ? bf_open(path, BF_READ) : NULL;
    if (!f) return false;
    const bool is = mp3_wm_album(f, b);
    bf_close(f);
    /* as Windows writes them: the first three numbers have their low byte first */
    if (is) snprintf(out, 37, "%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X", b[3], b[2], b[1], b[0], b[5], b[4], b[7], b[6],
                     b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
    return is;
}

int media_cover(const char *path, uint8_t **img, size_t *len)
{
    *img = NULL;
    *len = 0;
    media_info_t mi = { .fmt = media_fmt_from_path(path) };
    bf_t *f = bf_open(path, BF_READ);
    if (!f) return -1;
    int rc = -1;
    if (mi.fmt == MF_M4A) {
        mp4_t m;
        if (mp4_parse(f, &m, &mi, false) == 0 && m.cover_len) {
            *img = malloc(m.cover_len);
            if (*img && bf_seek(f, m.cover_off) == 0 && bf_read(f, *img, m.cover_len) == m.cover_len) {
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
            ogg_tags(&o, &tmp, img, len);
            rc = *img ? 0 : -1;
        }
        ogg_free(&o);
    } else if (mi.fmt == MF_SCAPE) {
        rc = s_made && s_made->cover(f, img, len) ? 0 : -1;
    } else if (mi.fmt == MF_MP3) {
        rc = mp3_cover(f, img, len);
    } else if (mi.fmt == MF_WMA) {
        asf_t a;
        uint64_t ms;
        if (!asf_parse(f, &a, &ms, NULL, NULL) && a.cover_len && a.cover_len <= 8u * 1024 * 1024 && (*img = part_of(f, a.cover, a.cover_len))) { *len = a.cover_len; rc = 0; }
    } else if (mi.fmt == MF_AIFF) {
        wav_info_t w;
        if (!aiff_parse(f, &w) && w.id3_at && w.id3_at < UINT32_MAX) rc = id3_cover(f, (uint32_t)w.id3_at, img, len);
    } else if (mi.fmt == MF_FLAC) {
        flac_info_t fi;
        uint8_t *b = NULL;
        size_t at;
        if (!flac_parse(f, &fi)) {
            if (fi.art_len) {
                if ((b = part_of(f, fi.art_at, fi.art_len)) && (*len = picture_in(b, fi.art_len, &at))) {
                    memmove(b, b + at, *len);
                    *img = b;
                    b = NULL;
                }
            } else if (fi.tags_len <= TAGS_MAX && (b = part_of(f, fi.tags_at, fi.tags_len))) {      /* some have it there */
                media_info_t tmp = { 0 };
                parse_comments(b, fi.tags_len, &tmp, img, len);
            }
        }
        free(b);
        rc = *img ? 0 : -1;
    }
    bf_close(f);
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
    bf_t        *f;
    media_info_t mi;
    /* m4a */
    mp4_t        m;
    uint32_t     sample, chunk, in_chunk, stsc_i;
    uint64_t     off;
    /* opus */
    oggi_t       o;
    ogg_cursor_t c;
    uint16_t     last;          /* vorbis: the block before */
    /* mp3 */
    mp3_t        p;
    /* wma */
    asf_t        a;
    asf_reader_t ar;
    bool         first;         /* the next block is the first, or that after a jump */
    /* made, not read */
    void        *made;
    /* wav, flac */
    flac_info_t  fi;
    flac_reader_t *fl;
    wav_info_t   w;
    pconv_t     *pc;
    uint8_t     *raw;           /* one block as it is in the file */
    uint64_t     pos_samples;   /* m4a: decoded samples; opus: 48 kHz incl. pre-skip; vorbis: as they come out; wav: frames in the file */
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
    bf_t *f = bf_open(path, BF_READ);
    return f ? mr_open_from(f, media_fmt_from_path(path), mi_out) : NULL;
}

media_reader_t *mr_open_from(bf_t *f, media_fmt_t fmt, media_info_t *mi_out)
{
    media_reader_t *r = calloc(1, sizeof *r);
    if (!r) { bf_close(f); return NULL; }
    r->f = f;
    r->mi.fmt = fmt == MF_ALAC ? MF_M4A : fmt == MF_VORBIS ? MF_OPUS : fmt;      /* which of the two shows in the file */
    if (r->mi.fmt == MF_M4A) {
        if (mp4_parse(r->f, &r->m, &r->mi, true)) goto fail;
        m4a_rewind(r);
    } else if (r->mi.fmt == MF_OPUS) {
        if (ogg_parse(r->f, &r->o, &r->mi)) goto fail;
        r->c.f = r->f;
        if (ogg_cursor_page(&r->c, r->o.audio_off)) goto fail;
    } else if (is_pcm(&r->mi)) {
        if (r->mi.fmt != MF_FLAC ? wav_info(r->f, &r->w, &r->mi) : flac_info(r->f, &r->fi, &r->w, &r->mi)) goto fail;
        r->pc = pconv_new(&r->w.fmt, 0, r->mi.channels);
        r->raw = malloc(WAV_BLOCK * pconv_div(&r->w.fmt) * wav_frame_bytes(&r->w.fmt));
        if (!r->pc || !r->raw) goto fail;
        if (r->mi.fmt == MF_FLAC ? !(r->fl = flac_reader(r->f, &r->fi)) : bf_seek(r->f, r->w.data_off)) goto fail;
    } else if (r->mi.fmt == MF_SCAPE) {
        if (!s_made || !(r->made = s_made->open(r->f, &r->mi))) goto fail;
    } else if (r->mi.fmt == MF_WMA) {
        if (wma_info(r->f, &r->a, &r->mi) || asf_start(&r->ar, r->f, &r->a)) goto fail;
        r->first = true;
    } else if (r->mi.fmt == MF_MP3) {
        if (mp3_open(&r->p, r->f, &r->mi)) goto fail;
    } else {
        goto fail;
    }
    default_map(&r->mi);
    if (mi_out) *mi_out = r->mi;
    return r;
fail:
    mr_close(r);
    return NULL;
}

int mr_read(media_reader_t *r, uint8_t *buf, size_t cap, size_t *len, uint32_t *samples)
{
    if (r->made) {
        size_t n = cap / (2 * sizeof(int16_t));
        if (n < s_made->block) return -1;
        if (n > WAV_BLOCK && WAV_BLOCK >= s_made->block) n = WAV_BLOCK;
        *samples = (uint32_t)s_made->read(r->made, (int16_t *)(void *)buf, n);
        *len = *samples * 2 * sizeof(int16_t);
        r->pos_samples = s_made->pos(r->made);
        return *samples > 0;
    }
    if (r->mi.fmt == MF_MP3) return mp3_read(&r->p, buf, cap, len, samples);
    if (r->mi.fmt == MF_WMA) {
        const uint8_t *b;
        uint32_t ms;
        const int k = asf_block(&r->ar, *len = wma_align(&r->mi), &b, &ms);
        if (k != 1) return k;
        if (*len <= cap) memcpy(buf, b, *len);
        *samples = wma_samples(&r->mi, b[0], r->first);
        const uint64_t at = ms != UINT32_MAX ? wma_place(&r->mi, ms, r->first) : 0, off = at > r->pos_samples ? at - r->pos_samples : r->pos_samples - at;
        if (ms != UINT32_MAX && (r->first || off > 2 * wma_frame(&r->mi))) r->pos_samples = at;      /* something was missing in between */
        r->first = false;
        r->pos_samples += *samples;
        return 1;
    }
    if (is_mp4(&r->mi)) {
        if (r->sample >= r->m.nsamples) return 0;
        uint32_t sz = r->m.fixed_size ? r->m.fixed_size : r->m.sizes[r->sample];
        *len = sz;
        if (sz <= cap && (bf_seek(r->f, r->off) || bf_read(r->f, buf, sz) != sz)) return r->off + sz > bf_size(r->f) ? 0 : -1;       /* a file that was cut off ends there */
        *samples = r->m.per;
        r->off += sz;
        r->sample++;
        r->pos_samples += r->m.per;
        if (++r->in_chunk >= per_chunk(r)) {
            r->in_chunk = 0;
            if (++r->chunk < r->m.nchunks) r->off = r->m.chunks[r->chunk];
        }
        return 1;
    }
    if (is_ogg(&r->mi)) {
        uint64_t g;
        if (ogg_next_packet(&r->c, buf, cap, len, &g) != 1) return 0;
        if (r->o.multi && *len <= cap && !(*len = first_stream(buf, *len))) *len = cap + 1;
        if (r->mi.fmt == MF_VORBIS) *samples = *len && cap ? vorbis_samples(&r->o, buf[0], &r->last) : 0;
        else *samples = *len <= cap ? opus_packet_samples(buf, *len) : 960;
        r->pos_samples += *samples;
        if (g != UINT64_MAX) r->pos_samples = g;          /* resync on page ends */
        return 1;
    }
    if (is_pcm(&r->mi)) {
        uint64_t left = r->w.frames - r->pos_samples;
        size_t n = cap / (r->mi.channels * sizeof(int16_t)), fb = wav_frame_bytes(&r->w.fmt);
        if (n > WAV_BLOCK) n = WAV_BLOCK;
        n *= pconv_div(&r->w.fmt);
        if (!n) return -1;
        if (n > left) n = (size_t)left;
        n = !n ? 0 : r->fl ? flac_read(r->fl, r->raw, n) : bf_read(r->f, r->raw, n * fb) / fb;
        if (!n) return left && !r->fl ? -1 : 0;
        if (!r->fl) aiff_turn(&r->w, r->raw, n);
        r->pos_samples += n;
        *samples = (uint32_t)pconv_run(r->pc, r->raw, n, (int16_t *)(void *)buf);
        *len = *samples * r->mi.channels * sizeof(int16_t);
        return 1;
    }
    return -1;
}

/* Halves the file until little is left to walk through page by page, so hour 40 is found as fast as
 * minute 2. Returns a page that ends at or before `want`, or the first audio page. */
static uint64_t ogg_bisect(media_reader_t *r, uint64_t want)
{
    enum { WIN = 65536 };                                 /* no page is longer */
    uint64_t lo = r->o.audio_off, hi = bf_size(r->f), lo_g = 0;
    int tries = 0;
    ogg_page_t pg;
    if (hi < lo + 4 * WIN || ogg_read_page(r->f, lo, &pg)) return lo;
    uint8_t serial[4];
    memcpy(serial, pg.hdr + 14, 4);
    uint8_t *b = malloc(WIN);
    while (b && hi - lo > 2 * WIN) {
        uint64_t mid = lo + (hi - lo) / 2, at = 0;
        if (bf_far(r->f) && tries++ < 4 && r->o.last_granule > lo_g) {        /* a jump is slow there: to where it is if every second has as many bytes */
            const uint64_t there = (uint64_t)((double)(bf_size(r->f) - lo) * (double)(want - lo_g) / (double)(r->o.last_granule - lo_g));
            if (there < 2 * WIN) break;
            if (lo + there - WIN < hi) mid = lo + there - WIN;
        }
        bf_seek(r->f, mid);
        size_t n = bf_read(r->f, b, WIN);
        for (size_t i = 0; !at && i + 27 <= n; i++) {
            if (memcmp(b + i, "OggS", 4) || b[i + 4] || memcmp(b + i + 14, serial, 4)) continue;
            uint64_t g = le64(b + i + 6);
            if (g != UINT64_MAX) { at = mid + i; if (g > want) hi = mid; else { lo = at; lo_g = g; } }
        }
        if (!at) break;                                   /* damaged: walk from what is known */
    }
    free(b);
    return lo;
}

/* The first packet after a seek makes no sound, and nobody knows how much it would have made. But the page says where its last one ends */
static void vorbis_landed(media_reader_t *r)
{
    r->last = 0;
    if (!r->pos_samples) return;                          /* the first page of all */
    ogg_cursor_t c = r->c;
    uint16_t last = 0;
    uint64_t made = 0, g;
    uint8_t b[255];
    size_t len;
    for (int i = 0; i < 512 && ogg_next_packet(&c, b, sizeof b, &len, &g) == 1; i++) {
        if (len) made += vorbis_samples(&r->o, b[0], &last);
        if (g == UINT64_MAX) continue;
        if (g >= made) r->pos_samples = g - made;
        break;
    }
}

int mr_seek_ms(media_reader_t *r, uint32_t ms)
{
    if (r->made) { s_made->seek(r->made, ms); r->pos_samples = s_made->pos(r->made); return 0; }
    if (r->mi.fmt == MF_MP3) return mp3_seek(&r->p, (uint64_t)ms * r->mi.sample_rate / 1000 + r->mi.pre_skip);
    if (r->mi.fmt == MF_WMA) {                             /* the first frame there has only half of its sound */
        const uint32_t roll = wma_frame(&r->mi) * 3200 / r->mi.sample_rate;
        const uint32_t want = ms > roll ? ms - roll : 0;
        if (asf_seek(&r->ar, want)) return -1;
        asf_reader_t *a = &r->ar;                            /* where that is: the next block says, which stays there to be read */
        const uint8_t *b;
        uint32_t at;
        const int k = asf_block(a, wma_align(&r->mi), &b, &at);
        r->pos_samples = k == 1 && at != UINT32_MAX ? wma_place(&r->mi, at, true) : r->mi.total_samples;
        if (k == 1) a->given -= wma_align(&r->mi);
        r->first = true;
        return k < 0 ? -1 : 0;
    }
    if (is_mp4(&r->mi)) {
        uint64_t target = (uint64_t)ms * r->mi.sample_rate / 1000 / r->m.per;
        if (target >= r->m.nsamples) target = r->m.nsamples ? r->m.nsamples - 1 : 0;
        m4a_rewind(r);
        while (r->sample < target) {
            uint32_t sz = r->m.fixed_size ? r->m.fixed_size : r->m.sizes[r->sample];
            r->off += sz;
            r->sample++;
            r->pos_samples += r->m.per;
            if (++r->in_chunk >= per_chunk(r)) {
                r->in_chunk = 0;
                if (++r->chunk < r->m.nchunks) r->off = r->m.chunks[r->chunk];
            }
        }
        return 0;
    }
    if (is_ogg(&r->mi)) {
        /* start on the page after the last one ending ≥ 80 ms before the target (decoder pre-roll); Vorbis: two of its blocks */
        uint64_t target = (uint64_t)ms * r->mi.sample_rate / 1000 + r->mi.pre_skip, roll = r->mi.fmt == MF_VORBIS ? 2u * r->o.block[1] : 3840;
        uint64_t want = target > roll ? target - roll : 0;
        uint64_t off = ogg_bisect(r, want), start = off, start_g = 0;
        ogg_page_t pg;
        while (ogg_read_page(r->f, off, &pg) == 0) {
            uint64_t next = pg.body_off + pg.body_len;
            if (pg.granule != UINT64_MAX && pg.granule <= want) { start = next; start_g = pg.granule; }
            if (pg.granule != UINT64_MAX && pg.granule > want) break;
            off = next;
        }
        if (ogg_cursor_page(&r->c, start)) return -1;
        ogg_cursor_whole(&r->c);
        r->pos_samples = start_g;
        if (r->mi.fmt == MF_VORBIS) vorbis_landed(r);
        return 0;
    }
    if (is_pcm(&r->mi)) {
        uint64_t at = (uint64_t)ms * r->w.fmt.rate / 1000;
        if (at > r->w.frames) at = r->w.frames;
        at -= at % pconv_div(&r->w.fmt);
        r->pos_samples = at;
        pconv_reset(r->pc);
        if (r->fl) return flac_seek(r->fl, at);
        return bf_seek(r->f, r->w.data_off + at * wav_frame_bytes(&r->w.fmt));
    }
    return -1;
}

uint32_t mr_byte(const media_reader_t *r) { return r->mi.fmt == MF_MP3 ? r->p.at : 0; }
int mr_go_on(media_reader_t *r, uint32_t byte, uint32_t ms)
{
    if (r->mi.fmt != MF_MP3 || !byte) return mr_seek_ms(r, ms);
    mp3_go_on(&r->p, byte, (uint64_t)ms * r->mi.sample_rate / 1000 + r->mi.pre_skip);
    return 0;
}

uint64_t mr_raw_samples(const media_reader_t *r)
{
    return r->mi.fmt == MF_MP3 ? r->p.pos : is_pcm(&r->mi) ? r->pos_samples / pconv_div(&r->w.fmt) : r->pos_samples;
}
bool mr_pos_exact(const media_reader_t *r) { return r->mi.fmt != MF_MP3 || r->p.exact; }

uint32_t mr_pos_ms(const media_reader_t *r)
{
    if (r->mi.fmt == MF_MP3) {
        uint64_t s = r->p.pos > r->mi.pre_skip ? r->p.pos - r->mi.pre_skip : 0;
        return (uint32_t)(s * 1000 / r->mi.sample_rate);
    }
    if (is_ogg(&r->mi)) {
        uint64_t s = r->pos_samples > r->mi.pre_skip ? r->pos_samples - r->mi.pre_skip : 0;
        return (uint32_t)(s * 1000 / r->mi.sample_rate);
    }
    if (is_pcm(&r->mi)) return (uint32_t)(r->pos_samples * 1000 / r->w.fmt.rate);
    return r->mi.sample_rate ? (uint32_t)(r->pos_samples * 1000 / r->mi.sample_rate) : 0;
}

void mr_close(media_reader_t *r)
{
    if (!r) return;
    flac_reader_free(r->fl);
    if (r->made) s_made->close(r->made);
    if (r->f) bf_close(r->f);
    mp3_close(&r->p);
    asf_stop(&r->ar);
    mp4_free(&r->m);
    ogg_free(&r->o);
    pconv_free(r->pc);
    free(r->raw);
    free(r);
}
