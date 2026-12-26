#include "audiofiles/wav_file.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

#define DATA_AT  4096u                   /* first sample */
#define BLOCK    32768u
#define BIG      0xFFFFFFFFu

struct wav_writer {
    bf_t     *f;
    char     *path;
    wav_fmt_t fmt;
    uint8_t  *buf;                       /* the block being filled */
    size_t    fill, block;               /* about 1/8 s, at most BLOCK */
    uint64_t  written;                   /* sample bytes in the file, without buf */
    bool      failed;
};

static void w16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void w32(uint8_t *p, uint32_t v) { w16(p, v); w16(p + 2, v >> 16); }
static void w64(uint8_t *p, uint64_t v) { w32(p, (uint32_t)v); w32(p + 4, (uint32_t)(v >> 32)); }
static uint32_t r16(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }
static uint32_t r32(const uint8_t *p) { return r16(p) | r16(p + 2) << 16; }
static uint64_t r64(const uint8_t *p) { return r32(p) | (uint64_t)r32(p + 4) << 32; }

static uint8_t *block_alloc(size_t n)
{
#ifdef ESP_PLATFORM
    uint8_t *b = heap_caps_aligned_alloc(64, n, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);   /* the card reads it directly */
    if (b) return b;
#endif
    return malloc(n);
}

/* The whole 4 KB in front of the samples, for `data` bytes of them and `extra` bytes of chunks behind. */
static int write_header(bf_t *f, const wav_fmt_t *fmt, uint64_t data, uint64_t extra)
{
    uint8_t *h = calloc(1, DATA_AT);
    if (!h) return -1;
    uint64_t riff = DATA_AT - 8 + data + (data & 1) + extra;
    bool big = riff >= BIG;
    memcpy(h, big ? "RF64" : "RIFF", 4);
    w32(h + 4, big ? BIG : (uint32_t)riff);
    memcpy(h + 8, "WAVE", 4);
    memcpy(h + 12, big ? "ds64" : "JUNK", 4);
    w32(h + 16, 28);
    size_t frame = wav_frame_bytes(fmt);
    if (big) { w64(h + 20, riff); w64(h + 28, data); w64(h + 36, data / frame); }

    uint8_t *c = h + 48;
    bool ext = fmt->channels > 2 || fmt->bits > 16;
    uint32_t tag = fmt->is_float ? 3 : 1;
    memcpy(c, "fmt ", 4);
    w32(c + 4, ext ? 40 : 16);
    w16(c + 8, ext ? 0xFFFE : tag);
    w16(c + 10, fmt->channels);
    w32(c + 12, fmt->rate);
    w32(c + 16, (uint32_t)(fmt->rate * frame));
    w16(c + 20, (uint32_t)frame);
    w16(c + 22, fmt->bits);
    if (ext) {
        static const uint8_t guid[14] = { 0, 0, 0, 0, 0x10, 0, 0x80, 0, 0, 0xAA, 0, 0x38, 0x9B, 0x71 };
        w16(c + 24, 22);
        w16(c + 26, fmt->bits);
        w32(c + 28, fmt->channels == 1 ? 4 : fmt->channels == 2 ? 3 : 0);   /* more: not for any set of speakers */
        w16(c + 32, tag);
        memcpy(c + 34, guid, sizeof guid);
    }
    c += ext ? 48 : 24;
    memcpy(c, "JUNK", 4);
    w32(c + 4, (uint32_t)(h + DATA_AT - 8 - (c + 8)));
    memcpy(h + DATA_AT - 8, "data", 4);
    w32(h + DATA_AT - 4, big ? BIG : (uint32_t)data);
    int rc = bf_seek(f, 0) == 0 && bf_write(f, h, DATA_AT) == DATA_AT ? 0 : -1;
    free(h);
    return rc;
}

wav_writer_t *wav_open(const char *path, const wav_fmt_t *fmt)
{
    if (!fmt->channels || fmt->channels > WAV_MAX_CH || !fmt->rate || (fmt->bits != 16 && fmt->bits != 24 && fmt->bits != 32)) return NULL;
    wav_writer_t *w = calloc(1, sizeof *w);
    if (!w) return NULL;
    w->fmt = *fmt;
    w->path = strdup(path);
    w->block = (fmt->rate * wav_frame_bytes(fmt) / 8 + DATA_AT - 1) & ~(size_t)(DATA_AT - 1);
    if (w->block > BLOCK) w->block = BLOCK;
    w->buf = block_alloc(w->block);
    w->f = w->path && w->buf ? bf_open(path, BF_CREATE) : NULL;
    if (w->f && write_header(w->f, fmt, 0, 0) == 0) return w;
    if (w->f) { bf_close(w->f); remove(path); }
    free(w->buf);
    free(w->path);
    free(w);
    return NULL;
}

int wav_write(wav_writer_t *w, const void *data, size_t len)
{
    const uint8_t *p = data;
    while (len && !w->failed) {
        size_t n = w->block - w->fill;
        if (n > len) n = len;
        memcpy(w->buf + w->fill, p, n);
        w->fill += n;
        p += n;
        len -= n;
        if (w->fill < w->block) break;
        if (bf_write(w->f, w->buf, w->block) != w->block) w->failed = true;
        else { w->written += w->block; w->fill = 0; }
    }
    return w->failed ? -1 : 0;
}

/* The block being filled stays in memory: writing part of it would put every later one off its
 * alignment. */
int wav_sync(wav_writer_t *w)
{
    if (w->failed) return -1;
    size_t frame = wav_frame_bytes(&w->fmt);
    if (write_header(w->f, &w->fmt, w->written / frame * frame, 0) || bf_seek(w->f, DATA_AT + w->written) || bf_sync(w->f)) w->failed = true;
    return w->failed ? -1 : 0;
}

uint64_t wav_frames(const wav_writer_t *w) { return (w->written + w->fill) / wav_frame_bytes(&w->fmt); }

uint64_t wav_room(const wav_writer_t *w)
{
    uint64_t max = bf_max_size(w->f), at = DATA_AT + w->written + w->fill;
    return at < max ? max - at : 0;
}

/* LIST/INFO at the current position. Returns its size, 0 on an error. */
static size_t write_tags(bf_t *f, const rec_tags_t *g)
{
    char no[8] = "";
    if (g->track_no) snprintf(no, sizeof no, "%u", (unsigned)g->track_no);
    const struct { const char *id, *v; } t[] = {
        { "INAM", g->title }, { "IART", g->artist }, { "IPRD", g->album }, { "IGNR", g->genre },
        { "ITRK", no }, { "ICRD", g->recorded }, { "ICMT", g->comment }, { "ISRC", g->source }, { "IFRM", g->from }, { "ILOC", g->place }, { "ISFT", g->encoder },
    };
    size_t n = 12;
    for (size_t i = 0; i < sizeof t / sizeof t[0]; i++)
        if (t[i].v && t[i].v[0]) n += 8 + ((strlen(t[i].v) + 2) & ~(size_t)1);
    uint8_t *b = calloc(1, n), *p = b;
    if (!b) return 0;
    memcpy(p, "LIST", 4);
    w32(p + 4, (uint32_t)(n - 8));
    memcpy(p + 8, "INFO", 4);
    p += 12;
    for (size_t i = 0; i < sizeof t / sizeof t[0]; i++) {
        if (!t[i].v || !t[i].v[0]) continue;
        size_t l = strlen(t[i].v) + 1;
        memcpy(p, t[i].id, 4);
        w32(p + 4, (uint32_t)l);
        memcpy(p + 8, t[i].v, l);
        p += 8 + ((l + 1) & ~(size_t)1);
    }
    bool ok = bf_write(f, b, n) == n;
    free(b);
    return ok ? n : 0;
}

/* Sizes first, tags after: a cut in between leaves a good file either way. */
static int finish(bf_t *f, const wav_fmt_t *fmt, uint64_t data, const rec_tags_t *tags)
{
    uint64_t end = DATA_AT + data;
    if (write_header(f, fmt, data, 0) || bf_seek(f, end)) return -1;
    if ((data & 1) && bf_write(f, "", 1) != 1) return -1;
    if (bf_sync(f)) return -1;
    if (tags) {
        size_t n = write_tags(f, tags);
        if (!n || write_header(f, fmt, data, n)) return -1;
    }
    return bf_sync(f);
}

static void writer_free(wav_writer_t *w)
{
    free(w->buf);
    free(w->path);
    free(w);
}

int wav_close(wav_writer_t *w, const rec_tags_t *tags)
{
    int rc = w->failed || (w->fill && bf_write(w->f, w->buf, w->fill) != w->fill) ? -1 : 0;
    size_t frame = wav_frame_bytes(&w->fmt);
    if (rc == 0) rc = finish(w->f, &w->fmt, (w->written + w->fill) / frame * frame, tags);
    if (bf_close(w->f)) rc = -1;
    writer_free(w);
    return rc;
}

void wav_abort(wav_writer_t *w)
{
    bf_close(w->f);
    remove(w->path);
    writer_free(w);
}

/* ---- reading ---------------------------------------------------------------------------------- */
static void info_text(char *dst, size_t cap, const uint8_t *s, size_t n)
{
    size_t l = 0;
    while (l < n && s[l]) l++;
    if (l >= cap) { l = cap - 1; while (l && (s[l] & 0xC0) == 0x80) l--; }
    memcpy(dst, s, l);
    dst[l] = 0;
}

static void parse_info(bf_t *f, size_t size, wav_info_t *wi)
{
    if (size < 4 || size > 64 * 1024) return;
    uint8_t *b = malloc(size);
    if (b && bf_read(f, b, size) == size && !memcmp(b, "INFO", 4)) {
        for (size_t p = 4; p + 8 <= size;) {
            size_t l = r32(b + p + 4);
            const uint8_t *v = b + p + 8;
            if (l > size - p - 8) break;
            if (!memcmp(b + p, "INAM", 4)) info_text(wi->title, sizeof wi->title, v, l);
            else if (!memcmp(b + p, "IART", 4)) info_text(wi->artist, sizeof wi->artist, v, l);
            else if (!memcmp(b + p, "IPRD", 4)) info_text(wi->album, sizeof wi->album, v, l);
            else if (!memcmp(b + p, "IGNR", 4)) info_text(wi->genre, sizeof wi->genre, v, l);
            else if (!memcmp(b + p, "ICRD", 4)) info_text(wi->recorded, sizeof wi->recorded, v, l);
            else if (!memcmp(b + p, "ISRC", 4)) info_text(wi->source, sizeof wi->source, v, l);
            else if (!memcmp(b + p, "IFRM", 4)) info_text(wi->from, sizeof wi->from, v, l);
            else if (!memcmp(b + p, "ILOC", 4)) info_text(wi->place, sizeof wi->place, v, l);
            else if (!memcmp(b + p, "ISFT", 4)) wi->ours = l >= 9 && !memcmp(v, "Tape Deck", 9);
            else if (!memcmp(b + p, "ITRK", 4)) { char no[8]; info_text(no, sizeof no, v, l); wi->track_no = (uint16_t)atoi(no); }
            p += 8 + l + (l & 1);
        }
    }
    free(b);
}

int wav_parse(bf_t *f, wav_info_t *wi)
{
    memset(wi, 0, sizeof *wi);
    uint8_t h[48];
    uint64_t size = bf_size(f), at = 12, data = 0, ds64_data = 0;
    if (bf_seek(f, 0) || bf_read(f, h, 12) != 12 || memcmp(h + 8, "WAVE", 4)) return -1;
    if (memcmp(h, "RIFF", 4) && memcmp(h, "RF64", 4) && memcmp(h, "BW64", 4)) return -1;
    for (int i = 0; i < 64 && at + 8 <= size; i++) {
        if (bf_seek(f, at) || bf_read(f, h, 8) != 8) break;
        uint64_t len = r32(h + 4), body = at + 8;
        if (!memcmp(h, "ds64", 4) && len >= 24) {
            if (bf_read(f, h, 24) != 24) return -1;
            ds64_data = r64(h + 8);
        } else if (!memcmp(h, "fmt ", 4) && len >= 16) {
            size_t n = len < 40 ? 16 : 40;
            if (bf_read(f, h, n) != n) return -1;
            uint32_t tag = r16(h), ch = r16(h + 2), bits = r16(h + 14);
            if (tag == 0xFFFE && n == 40) { tag = r16(h + 24); wi->placed = true; wi->mask = r32(h + 20); }
            wi->fmt = (wav_fmt_t){ .rate = r32(h + 4), .channels = (uint8_t)ch, .bits = (uint8_t)bits, .is_float = tag == 3 };
            bool ok = (tag == 1 && (bits == 16 || bits == 24 || bits == 32)) || (tag == 3 && bits == 32);
            if (!ok || !ch || ch > WAV_MAX_CH || !wi->fmt.rate || r16(h + 12) != wav_frame_bytes(&wi->fmt)) return -1;
        } else if (!memcmp(h, "data", 4) && !wi->data_off) {
            if (len == BIG && ds64_data) len = ds64_data;
            else if (!len || len == BIG) len = size - body;       /* never finished: up to the end */
            if (len > size - body) len = size - body;
            wi->data_off = body;
            data = len;
            if (bf_far(f) && wi->fmt.rate) break;                 /* what is behind the sound is only names */
        } else if (!memcmp(h, "LIST", 4) && len <= size - body) {
            parse_info(f, (size_t)len, wi);
        }
        if (len > size - body) break;
        at = body + len + (len & 1);
    }
    if (!wi->fmt.rate || !wi->data_off) return -1;
    wi->frames = data / wav_frame_bytes(&wi->fmt);
    return 0;
}

/* ---- AIFF: the same samples in Apple's wrapping, all of it big endian ---------------------------- */
static uint32_t b32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

int aiff_parse(bf_t *f, wav_info_t *wi)
{
    memset(wi, 0, sizeof *wi);
    uint8_t h[24];
    const uint64_t size = bf_size(f);
    uint64_t at = 12, data = 0, frames = 0;
    if (bf_seek(f, 0) || bf_read(f, h, 12) != 12 || memcmp(h, "FORM", 4) || memcmp(h + 8, "AIF", 3) || (h[11] != 'F' && h[11] != 'C')) return -1;
    const bool c = h[11] == 'C';
    for (int i = 0; i < 64 && at + 8 <= size; i++) {
        if (bf_seek(f, at) || bf_read(f, h, 8) != 8) break;
        uint64_t len = b32(h + 4), body = at + 8;
        if (!memcmp(h, "COMM", 4) && len >= (c ? 22 : 18)) {
            const size_t n = c ? 22 : 18;
            if (bf_read(f, h, n) != n) return -1;
            const uint32_t ch = (uint32_t)h[0] << 8 | h[1], bits = (uint32_t)h[6] << 8 | h[7], e = (uint32_t)(h[8] & 0x7F) << 8 | h[9], m = b32(h + 10);
            frames = b32(h + 2);
            wi->big = true;
            wi->fmt = (wav_fmt_t){ .channels = (uint8_t)ch, .bits = (uint8_t)((bits + 7) / 8 * 8) };      /* 20 bits are at the top of 24 */
            if (e >= 16383 && e < 16383 + 31) wi->fmt.rate = m >> (31 - (e - 16383));                      /* an 80-bit float */
            if (c && !memcmp(h + 18, "sowt", 4)) wi->big = false;
            else if (c && !strncasecmp((char *)h + 18, "fl32", 4)) wi->fmt.is_float = true;
            else if (c && memcmp(h + 18, "NONE", 4) && memcmp(h + 18, "twos", 4) && memcmp(h + 18, "in24", 4) && memcmp(h + 18, "in32", 4)) return -1;
            if (!ch || ch > WAV_MAX_CH || !wi->fmt.rate || bits > 32 || wi->fmt.bits < 16 || (wi->fmt.is_float && bits != 32)) return -1;
        } else if (!memcmp(h, "SSND", 4) && len >= 8 && !wi->data_off) {
            if (bf_read(f, h, 8) != 8) return -1;
            const uint64_t skip = 8 + (uint64_t)b32(h);
            if (len > size - body) len = size - body;             /* cut off */
            if (skip > len) return -1;
            wi->data_off = body + skip;
            data = len - skip;
            if (bf_far(f) && wi->fmt.rate) break;
        } else if (!memcmp(h, "ID3 ", 4)) {
            wi->id3_at = body;
        } else if (!memcmp(h, "NAME", 4) || !memcmp(h, "AUTH", 4)) {
            uint8_t b[128];
            const bool name = h[0] == 'N';
            const size_t n = bf_read(f, b, len < sizeof b ? (size_t)len : sizeof b);
            if (name) info_text(wi->title, sizeof wi->title, b, n); else info_text(wi->artist, sizeof wi->artist, b, n);
        }
        if (len > size - body) break;
        at = body + len + (len & 1);
    }
    if (!wi->fmt.rate || !wi->data_off) return -1;
    wi->frames = data / wav_frame_bytes(&wi->fmt);
    if (frames && frames < wi->frames) wi->frames = frames;
    return 0;
}

void aiff_turn(const wav_info_t *wi, uint8_t *p, size_t frames)
{
    if (!wi->big) return;
    const size_t b = wi->fmt.bits / 8;
    for (uint8_t *end = p + frames * wav_frame_bytes(&wi->fmt); p < end; p += b)
        for (size_t i = 0; i < b / 2; i++) { const uint8_t t = p[i]; p[i] = p[b - 1 - i]; p[b - 1 - i] = t; }
}

int wav_recover(const char *path, const rec_tags_t *tags, uint32_t *duration_ms)
{
    bf_t *f = bf_open(path, BF_UPDATE);
    if (!f) return -1;
    wav_info_t wi;
    uint8_t id[4];
    int rc = -1;
    if (wav_parse(f, &wi) == 0 && wi.data_off == DATA_AT) {
        size_t frame = wav_frame_bytes(&wi.fmt);
        uint64_t size = bf_size(f), data = wi.frames * frame, end = DATA_AT + data + (data & 1);
        /* with the tags there it was finished; without, everything up to the end is sound */
        if (!(end + 4 <= size && bf_seek(f, end) == 0 && bf_read(f, id, 4) == 4 && !memcmp(id, "LIST", 4)))
            data = (size - DATA_AT) / frame * frame;
        if (data) {
            rc = bf_truncate(f, DATA_AT + data) || finish(f, &wi.fmt, data, tags) ? -1 : 0;
            if (duration_ms) *duration_ms = (uint32_t)(data / frame * 1000 / wi.fmt.rate);
        }
    }
    if (bf_close(f)) rc = -1;
    return rc;
}
