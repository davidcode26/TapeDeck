#include "audiofiles/m4a_writer.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

#define IO_BUF_SIZE   (16 * 1024)
#define IDX_MAGIC     0x58494454u   /* "TDIX" */
#define IDX_VERSION   1
#define FTYP_SIZE     28u

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint16_t version;
    uint8_t  channels;
    uint8_t  asc_len;
    uint32_t sample_rate;
    uint8_t  asc[8];
    uint32_t mdat_offset;
} idx_hdr_t;

struct m4a_writer {
    FILE    *f, *idx;
    char    *path, *idx_path, *iobuf;
    uint32_t sr;
    uint8_t  ch, asc_len, asc[8];
    uint32_t mdat_off;
    uint64_t data_bytes;
    uint16_t *sizes;
    uint32_t n, cap;
    uint16_t max_au;
};

/* ---------------------------------------------------------------- buffer -- */
typedef struct { uint8_t *p; size_t len, cap; int err; } buf_t;

static void b_reserve(buf_t *b, size_t n)
{
    if (b->err || b->len + n <= b->cap) return;
    size_t c = b->cap ? b->cap : 4096;
    while (c < b->len + n) c *= 2;
    uint8_t *np = realloc(b->p, c);
    if (!np) { b->err = 1; return; }
    b->p = np; b->cap = c;
}
static void b_bytes(buf_t *b, const void *d, size_t n) { b_reserve(b, n); if (!b->err) { memcpy(b->p + b->len, d, n); b->len += n; } }
static void b_zero(buf_t *b, size_t n) { b_reserve(b, n); if (!b->err) { memset(b->p + b->len, 0, n); b->len += n; } }
static void b_u8(buf_t *b, uint8_t v) { b_bytes(b, &v, 1); }
static void b_u16(buf_t *b, uint16_t v) { uint8_t t[2] = { v >> 8, v }; b_bytes(b, t, 2); }
static void b_u24(buf_t *b, uint32_t v) { uint8_t t[3] = { v >> 16, v >> 8, v }; b_bytes(b, t, 3); }
static void b_u32(buf_t *b, uint32_t v) { uint8_t t[4] = { v >> 24, v >> 16, v >> 8, v }; b_bytes(b, t, 4); }
static void b_str(buf_t *b, const char *s) { b_bytes(b, s, strlen(s)); }

static size_t box_begin(buf_t *b, const char *type) { size_t at = b->len; b_u32(b, 0); b_bytes(b, type, 4); return at; }
static size_t fbox_begin(buf_t *b, const char *type, uint8_t ver, uint32_t flags)
{
    size_t at = box_begin(b, type); b_u8(b, ver); b_u24(b, flags); return at;
}
static void box_end(buf_t *b, size_t at)
{
    if (b->err) return;
    uint32_t sz = (uint32_t)(b->len - at);
    b->p[at] = sz >> 24; b->p[at + 1] = sz >> 16; b->p[at + 2] = sz >> 8; b->p[at + 3] = sz;
}

static void put_be32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }

/* ------------------------------------------------------------------ moov -- */
static const uint32_t k_matrix[9] = { 0x10000, 0, 0, 0, 0x10000, 0, 0, 0, 0x40000000 };

static void ilst_text(buf_t *b, const char *fourcc, const char *s)
{
    if (!s || !*s) return;
    size_t item = box_begin(b, fourcc);
    size_t data = box_begin(b, "data");
    b_u32(b, 1);            /* UTF-8 */
    b_u32(b, 0);            /* locale */
    b_str(b, s);
    box_end(b, data);
    box_end(b, item);
}

static void ilst_freeform(buf_t *b, const char *name, const char *s)
{
    if (!s || !*s) return;
    size_t item = box_begin(b, "----");
    size_t mean = fbox_begin(b, "mean", 0, 0); b_str(b, "com.tapedeck"); box_end(b, mean);
    size_t nm = fbox_begin(b, "name", 0, 0); b_str(b, name); box_end(b, nm);
    size_t data = box_begin(b, "data"); b_u32(b, 1); b_u32(b, 0); b_str(b, s); box_end(b, data);
    box_end(b, item);
}

static void build_udta(buf_t *b, const m4a_tags_t *t)
{
    size_t udta = box_begin(b, "udta");
    size_t meta = fbox_begin(b, "meta", 0, 0);
    size_t hdlr = fbox_begin(b, "hdlr", 0, 0);
    b_u32(b, 0); b_str(b, "mdir"); b_str(b, "appl"); b_zero(b, 8); b_u8(b, 0);
    box_end(b, hdlr);

    size_t ilst = box_begin(b, "ilst");
    ilst_text(b, "\xA9nam", t->title);
    ilst_text(b, "\xA9" "ART", t->artist);
    ilst_text(b, "aART", t->artist);
    ilst_text(b, "\xA9" "alb", t->album);
    ilst_text(b, "\xA9gen", t->genre);
    if (t->track_no) {
        size_t item = box_begin(b, "trkn");
        size_t data = box_begin(b, "data");
        b_u32(b, 0); b_u32(b, 0);
        b_u16(b, 0); b_u16(b, t->track_no); b_u16(b, t->track_total); b_u16(b, 0);
        box_end(b, data); box_end(b, item);
    }
    ilst_text(b, "\xA9too", t->encoder);
    ilst_text(b, "\xA9" "cmt", t->comment);
    if (t->cover_jpeg && t->cover_len) {
        size_t item = box_begin(b, "covr");
        size_t data = box_begin(b, "data");
        b_u32(b, 13);  /* JPEG */
        b_u32(b, 0);
        b_bytes(b, t->cover_jpeg, t->cover_len);
        box_end(b, data); box_end(b, item);
    }
    ilst_freeform(b, "id", t->track_id);
    ilst_freeform(b, "recorded", t->recorded);
    ilst_freeform(b, "source", t->source);
    ilst_freeform(b, "from", t->from);
    ilst_freeform(b, "stream_url", t->url);
    ilst_freeform(b, "place", t->place);
    if (t->partial) ilst_freeform(b, "partial", "1");
    box_end(b, ilst);
    box_end(b, meta);
    box_end(b, udta);
}

static void build_moov(buf_t *b, uint32_t sr, uint8_t ch, const uint8_t *asc, uint8_t asc_len,
                       const uint16_t *sizes, uint32_t n, uint32_t chunk_offset,
                       uint64_t data_bytes, uint16_t max_au, const m4a_tags_t *tags)
{
    uint64_t samples = (uint64_t)n * M4A_SAMPLES_PER_AU;
    uint32_t dur_ms = sr ? (uint32_t)(samples * 1000 / sr) : 0;
    uint32_t avg_br = dur_ms ? (uint32_t)(data_bytes * 8 * 1000 / dur_ms) : 0;
    uint32_t max_br = (uint32_t)((uint64_t)max_au * 8 * sr / M4A_SAMPLES_PER_AU);

    size_t moov = box_begin(b, "moov");

    size_t mvhd = fbox_begin(b, "mvhd", 0, 0);
    b_u32(b, 0); b_u32(b, 0); b_u32(b, 1000); b_u32(b, dur_ms);
    b_u32(b, 0x00010000); b_u16(b, 0x0100); b_zero(b, 10);
    for (int i = 0; i < 9; i++) b_u32(b, k_matrix[i]);
    b_zero(b, 24); b_u32(b, 2);
    box_end(b, mvhd);

    size_t trak = box_begin(b, "trak");
    size_t tkhd = fbox_begin(b, "tkhd", 0, 7);
    b_u32(b, 0); b_u32(b, 0); b_u32(b, 1); b_u32(b, 0); b_u32(b, dur_ms);
    b_zero(b, 8); b_u16(b, 0); b_u16(b, 0); b_u16(b, 0x0100); b_u16(b, 0);
    for (int i = 0; i < 9; i++) b_u32(b, k_matrix[i]);
    b_u32(b, 0); b_u32(b, 0);
    box_end(b, tkhd);

    size_t mdia = box_begin(b, "mdia");
    size_t mdhd = fbox_begin(b, "mdhd", 0, 0);
    b_u32(b, 0); b_u32(b, 0); b_u32(b, sr); b_u32(b, (uint32_t)samples);
    b_u16(b, 0x55C4 /* "und" */); b_u16(b, 0);
    box_end(b, mdhd);

    size_t hdlr = fbox_begin(b, "hdlr", 0, 0);
    b_u32(b, 0); b_str(b, "soun"); b_zero(b, 12); b_str(b, "SoundHandler"); b_u8(b, 0);
    box_end(b, hdlr);

    size_t minf = box_begin(b, "minf");
    size_t smhd = fbox_begin(b, "smhd", 0, 0); b_u16(b, 0); b_u16(b, 0); box_end(b, smhd);
    size_t dinf = box_begin(b, "dinf");
    size_t dref = fbox_begin(b, "dref", 0, 0); b_u32(b, 1);
    size_t url = fbox_begin(b, "url ", 0, 1); box_end(b, url);
    box_end(b, dref); box_end(b, dinf);

    size_t stbl = box_begin(b, "stbl");
    size_t stsd = fbox_begin(b, "stsd", 0, 0); b_u32(b, 1);
    size_t mp4a = box_begin(b, "mp4a");
    b_zero(b, 6); b_u16(b, 1);           /* data_reference_index */
    b_zero(b, 8);                        /* version, revision, vendor */
    b_u16(b, ch); b_u16(b, 16); b_u16(b, 0); b_u16(b, 0);
    b_u32(b, sr << 16);
    size_t esds = fbox_begin(b, "esds", 0, 0);
    uint8_t dsi_len = asc_len;
    uint8_t dcd_len = 13 + 2 + dsi_len;
    uint8_t es_len  = 3 + 2 + dcd_len + 3;
    b_u8(b, 0x03); b_u8(b, es_len); b_u16(b, 0 /* ES_ID */); b_u8(b, 0);
    b_u8(b, 0x04); b_u8(b, dcd_len);
    b_u8(b, 0x40);                       /* MPEG-4 Audio */
    b_u8(b, 0x15);                       /* AudioStream, upstream=0, reserved=1 */
    b_u24(b, max_au); b_u32(b, max_br); b_u32(b, avg_br);
    b_u8(b, 0x05); b_u8(b, dsi_len); b_bytes(b, asc, asc_len);
    b_u8(b, 0x06); b_u8(b, 1); b_u8(b, 0x02);
    box_end(b, esds);
    box_end(b, mp4a);
    box_end(b, stsd);

    size_t stts = fbox_begin(b, "stts", 0, 0);
    if (n) { b_u32(b, 1); b_u32(b, n); b_u32(b, M4A_SAMPLES_PER_AU); } else b_u32(b, 0);
    box_end(b, stts);

    size_t stsc = fbox_begin(b, "stsc", 0, 0);
    if (n) { b_u32(b, 1); b_u32(b, 1); b_u32(b, n); b_u32(b, 1); } else b_u32(b, 0);
    box_end(b, stsc);

    size_t stsz = fbox_begin(b, "stsz", 0, 0);
    b_u32(b, 0); b_u32(b, n);
    for (uint32_t i = 0; i < n; i++) b_u32(b, sizes[i]);
    box_end(b, stsz);

    size_t stco = fbox_begin(b, "stco", 0, 0);
    if (n) { b_u32(b, 1); b_u32(b, chunk_offset); } else b_u32(b, 0);
    box_end(b, stco);

    box_end(b, stbl);
    box_end(b, minf);
    box_end(b, mdia);
    box_end(b, trak);

    if (tags) build_udta(b, tags);
    box_end(b, moov);
}

/* -------------------------------------------------------------- writer ---- */
static char *str_cat(const char *a, const char *b)
{
    size_t la = strlen(a), lb = strlen(b);
    char *s = malloc(la + lb + 1);
    if (s) { memcpy(s, a, la); memcpy(s + la, b, lb + 1); }
    return s;
}

static void writer_free(m4a_writer_t *w)
{
    if (!w) return;
    free(w->sizes); free(w->path); free(w->idx_path); free(w->iobuf); free(w);
}

uint8_t m4a_aac_lc_asc(uint32_t sr, uint8_t ch, uint8_t out[2])
{
    static const uint32_t rates[] = { 96000, 88200, 64000, 48000, 44100, 32000, 24000,
                                      22050, 16000, 12000, 11025, 8000, 7350 };
    for (uint8_t i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        if (rates[i] == sr) {
            out[0] = (uint8_t)((2 << 3) | (i >> 1));
            out[1] = (uint8_t)(((i & 1) << 7) | ((ch & 0x0F) << 3));
            return 2;
        }
    }
    return 0;
}

/* The same, and that there is AAC+ in it: players that know only the plain kind stop reading before that. */
uint8_t m4a_aac_plus_asc(uint32_t core, uint8_t ch, uint8_t out[7])
{
    uint8_t twice[2];
    if (!m4a_aac_lc_asc(core, ch, out) || !m4a_aac_lc_asc(core * 2, ch, twice)) return 0;
    const uint8_t fi = (uint8_t)((twice[0] & 7) << 1 | twice[1] >> 7);
    out[2] = 0x56;                           /* 0x2B7: more follows; object type 5; yes; the rate that comes out */
    out[3] = 0xE5;
    out[4] = (uint8_t)(0x80 | fi << 3);
    if (ch != 1) return 5;
    out[4] |= 5;                             /* 0x548, yes: how to make two sides of the one. A station that is really mono plays the same on both */
    out[5] = 0x48;
    out[6] = 0x80;
    return 7;
}

m4a_writer_t *m4a_open(const char *path, uint32_t sr, uint8_t ch, const uint8_t *asc, uint8_t asc_len)
{
    if (!path || !asc || asc_len == 0 || asc_len > 8 || sr == 0) return NULL;
    m4a_writer_t *w = calloc(1, sizeof(*w));
    if (!w) return NULL;
    w->sr = sr; w->ch = ch; w->asc_len = asc_len; memcpy(w->asc, asc, asc_len);
    w->path = str_cat(path, "");
    w->idx_path = str_cat(path, ".idx");
    w->cap = 4096;
    w->sizes = malloc(w->cap * sizeof(uint16_t));
    w->iobuf = malloc(IO_BUF_SIZE);
    if (!w->path || !w->idx_path || !w->sizes || !w->iobuf) goto fail;

    w->f = fopen(path, "wb");
    if (!w->f) goto fail;
    setvbuf(w->f, w->iobuf, _IOFBF, IO_BUF_SIZE);

    static const uint8_t ftyp[FTYP_SIZE] = {
        0, 0, 0, FTYP_SIZE, 'f', 't', 'y', 'p', 'M', '4', 'A', ' ', 0, 0, 2, 0,
        'M', '4', 'A', ' ', 'm', 'p', '4', '2', 'i', 's', 'o', 'm',
    };
    /* mdat with size 0 = "extends to end of file" until patched on close. */
    static const uint8_t mdat[8] = { 0, 0, 0, 0, 'm', 'd', 'a', 't' };
    w->mdat_off = FTYP_SIZE;
    if (fwrite(ftyp, 1, sizeof ftyp, w->f) != sizeof ftyp || fwrite(mdat, 1, sizeof mdat, w->f) != sizeof mdat) goto fail;

    w->idx = fopen(w->idx_path, "wb");
    if (!w->idx) goto fail;
    idx_hdr_t h = { .magic = IDX_MAGIC, .version = IDX_VERSION, .channels = ch, .asc_len = asc_len,
                    .sample_rate = sr, .mdat_offset = w->mdat_off };
    memcpy(h.asc, asc, asc_len);
    if (fwrite(&h, 1, sizeof h, w->idx) != sizeof h) goto fail;
    m4a_sync(w);
    return w;

fail:
    if (w->f) { fclose(w->f); remove(path); }
    if (w->idx) { fclose(w->idx); remove(w->idx_path); }
    writer_free(w);
    return NULL;
}

int m4a_write_au(m4a_writer_t *w, const uint8_t *au, uint16_t len)
{
    if (!w || !au || !len) return -1;
    if (w->n == w->cap) {
        uint32_t cap = w->cap * 2;
        uint16_t *ns = realloc(w->sizes, cap * sizeof(uint16_t));
        if (!ns) return -1;
        w->sizes = ns; w->cap = cap;
    }
    if (fwrite(au, 1, len, w->f) != len) return -1;
    if (fwrite(&len, sizeof len, 1, w->idx) != 1) return -1;   /* host byte order; read back on-device */
    w->sizes[w->n++] = len;
    w->data_bytes += len;
    if (len > w->max_au) w->max_au = len;
    return 0;
}

int m4a_sync(m4a_writer_t *w)
{
    if (!w) return -1;
    int rc = 0;
    /* Journal after data: on power loss the journal may only lag the data. */
    if (fflush(w->f) != 0 || fsync(fileno(w->f)) != 0) rc = -1;
    if (fflush(w->idx) != 0 || fsync(fileno(w->idx)) != 0) rc = -1;
    return rc;
}

uint32_t m4a_au_count(const m4a_writer_t *w) { return w ? w->n : 0; }
uint64_t m4a_bytes(const m4a_writer_t *w) { return w ? w->data_bytes : 0; }
uint32_t m4a_duration_ms(const m4a_writer_t *w)
{
    return (w && w->sr) ? (uint32_t)((uint64_t)w->n * M4A_SAMPLES_PER_AU * 1000 / w->sr) : 0;
}

static int finish_file(FILE *f, uint32_t mdat_off, uint64_t data_bytes, uint32_t sr, uint8_t ch,
                       const uint8_t *asc, uint8_t asc_len, const uint16_t *sizes, uint32_t n,
                       uint16_t max_au, const m4a_tags_t *tags)
{
    uint8_t hdr[4];
    put_be32(hdr, (uint32_t)(8 + data_bytes));
    if (fseek(f, mdat_off, SEEK_SET) != 0 || fwrite(hdr, 1, 4, f) != 4) return -1;
    if (fseek(f, (long)(mdat_off + 8 + data_bytes), SEEK_SET) != 0) return -1;

    buf_t b = { 0 };
    build_moov(&b, sr, ch, asc, asc_len, sizes, n, mdat_off + 8, data_bytes, max_au, tags);
    int rc = (b.err || fwrite(b.p, 1, b.len, f) != b.len) ? -1 : 0;
    free(b.p);
    if (fflush(f) != 0) rc = -1;
    fsync(fileno(f));
    return rc;
}

int m4a_close(m4a_writer_t *w, const m4a_tags_t *tags)
{
    if (!w) return -1;
    fflush(w->f);
    int rc = finish_file(w->f, w->mdat_off, w->data_bytes, w->sr, w->ch, w->asc, w->asc_len,
                         w->sizes, w->n, w->max_au, tags);
    if (fclose(w->f) != 0) rc = -1;
    fclose(w->idx);
    if (rc == 0) remove(w->idx_path);   /* keep the journal if finishing failed */
    writer_free(w);
    return rc;
}

void m4a_abort(m4a_writer_t *w)
{
    if (!w) return;
    fclose(w->f); fclose(w->idx);
    remove(w->path); remove(w->idx_path);
    writer_free(w);
}

int m4a_recover(const char *path, const m4a_tags_t *tags, uint32_t *duration_ms)
{
    char *idx_path = str_cat(path, ".idx");
    if (!idx_path) return -1;
    int rc = -1;
    uint16_t *sizes = NULL;
    FILE *ix = fopen(idx_path, "rb"), *f = NULL;
    if (!ix) goto out;

    idx_hdr_t h;
    if (fread(&h, 1, sizeof h, ix) != sizeof h || h.magic != IDX_MAGIC || h.version != IDX_VERSION ||
        h.asc_len == 0 || h.asc_len > 8 || h.sample_rate == 0) goto out;

    struct stat st;
    if (fstat(fileno(ix), &st) != 0) goto out;
    uint32_t n = (uint32_t)((st.st_size - (off_t)sizeof h) / sizeof(uint16_t));
    sizes = malloc((n ? n : 1) * sizeof(uint16_t));
    if (!sizes || fread(sizes, sizeof(uint16_t), n, ix) != n) goto out;

    f = fopen(path, "r+b");
    if (!f || fstat(fileno(f), &st) != 0) goto out;
    uint64_t avail = (st.st_size > (off_t)(h.mdat_offset + 8)) ? (uint64_t)st.st_size - (h.mdat_offset + 8) : 0;

    /* Keep only the AUs whose bytes actually reached the card. */
    uint64_t bytes = 0; uint32_t keep = 0; uint16_t max_au = 0;
    while (keep < n && bytes + sizes[keep] <= avail) {
        bytes += sizes[keep];
        if (sizes[keep] > max_au) max_au = sizes[keep];
        keep++;
    }
    if (keep == 0) goto out;
    fflush(f);
    if (ftruncate(fileno(f), (off_t)(h.mdat_offset + 8 + bytes)) != 0) goto out;

    rc = finish_file(f, h.mdat_offset, bytes, h.sample_rate, h.channels, h.asc, h.asc_len,
                     sizes, keep, max_au, tags);
    if (duration_ms) *duration_ms = (uint32_t)((uint64_t)keep * M4A_SAMPLES_PER_AU * 1000 / h.sample_rate);
out:
    if (f && fclose(f) != 0) rc = -1;
    if (ix) fclose(ix);
    if (rc == 0) remove(idx_path);
    free(sizes);
    free(idx_path);
    return rc;
}
