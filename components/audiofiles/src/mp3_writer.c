#include "audiofiles/mp3_writer.h"
#include "audiofiles/bigfile.h"
#include "audiofiles/mp3_file.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BUF   (16 * 1024)
#define SPOTS 200                            /* where every n-th frame is: for the table of contents */

struct mp3_writer {
    bf_t    *f;
    char     path[128];
    uint8_t  first[4];                       /* the header all others are like */
    uint32_t info, rate, spf, bitrate;       /* info: size of the frame with the length; 0: no sound yet */
    bool     vbr, bad;
    uint32_t frames, bytes;                  /* the sound */
    uint32_t spot[SPOTS], every;
    size_t   n;
    uint8_t  buf[BUF];
};

static void wb(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (24 - 8 * i)); }

/* ---- the tag ---- */
static size_t t_frame(uint8_t *t, size_t at, const char *id, const char *desc, const char *v)
{
    if (!v || !v[0]) return at;
    const size_t vl = strlen(v), dl = desc ? strlen(desc) + 1 : 0, lang = !strcmp(id, "COMM") ? 3 : 0, n = 1 + lang + dl + vl;
    if (at + 10 + n > MP3W_TAG) return at;
    memcpy(t + at, id, 4);
    for (int i = 0; i < 4; i++) t[at + 4 + i] = (uint8_t)(n >> (21 - 7 * i) & 0x7F);
    t[at + 8] = t[at + 9] = 0;
    at += 10;
    t[at++] = 3;                             /* UTF-8 */
    if (lang) { memcpy(t + at, "eng", 3); at += 3; }
    if (dl) { memcpy(t + at, desc, dl); at += dl; }
    memcpy(t + at, v, vl);
    return at + vl;
}

static size_t t_head(uint8_t *t)
{
    memset(t, 0, MP3W_TAG);
    memcpy(t, "ID3\4", 4);
    t[8] = (MP3W_TAG - 10) >> 7;
    t[9] = (MP3W_TAG - 10) & 0x7F;
    return 10;
}

static void tag_make(uint8_t *t, const rec_tags_t *g)
{
    char no[16] = "";
    if (g->track_no) snprintf(no, sizeof no, g->track_total ? "%u/%u" : "%u", g->track_no, g->track_total);
    size_t at = t_head(t);
    at = t_frame(t, at, "TIT2", NULL, g->title);
    at = t_frame(t, at, "TPE1", NULL, g->artist);
    at = t_frame(t, at, "TALB", NULL, g->album);
    at = t_frame(t, at, "TCON", NULL, g->genre);
    at = t_frame(t, at, "TRCK", NULL, no);
    at = t_frame(t, at, "TDRC", NULL, g->recorded);
    at = t_frame(t, at, "TSSE", NULL, g->encoder);
    at = t_frame(t, at, "COMM", "", g->comment);
    at = t_frame(t, at, "TXXX", "SOURCE", g->source);
    at = t_frame(t, at, "TXXX", "FROM", g->from);
    at = t_frame(t, at, "TXXX", "STREAM_URL", g->url);
    at = t_frame(t, at, "TXXX", "PLACE", g->place);
    at = t_frame(t, at, "TXXX", "TRACK_ID", g->track_id);
    t_frame(t, at, "TXXX", "PARTIAL", g->partial ? "1" : "");
}

bool mp3w_retag(uint8_t *t, const char *title, const char *place)
{
    if (memcmp(t, "ID3\4", 4) || t[5] || t[6] || t[7] || t[8] != (MP3W_TAG - 10) >> 7 || t[9] != ((MP3W_TAG - 10) & 0x7F)) return false;
    uint8_t *old = malloc(MP3W_TAG);
    if (!old) return false;
    memcpy(old, t, MP3W_TAG);
    size_t at = t_frame(t, t_head(t), "TIT2", NULL, title);
    at = t_frame(t, at, "TXXX", "PLACE", place);
    bool ok = true;
    for (size_t p = 10; p + 10 <= MP3W_TAG && old[p];) {
        const size_t n = 10 + ((size_t)old[p + 4] << 21 | (size_t)old[p + 5] << 14 | (size_t)old[p + 6] << 7 | old[p + 7]);
        if (n > MP3W_TAG - p) { ok = false; break; }
        if (memcmp(old + p, "TIT2", 4) && !(!memcmp(old + p, "TXXX", 4) && n >= 17 && !memcmp(old + p + 11, "PLACE", 6))) {
            if (at + n > MP3W_TAG) { ok = false; break; }
            memcpy(t + at, old + p, n);
            at += n;
        }
        p += n;
    }
    if (!ok) memcpy(t, old, MP3W_TAG);
    free(old);
    return ok;
}

/* ---- the frame with the length ---- */
static bool info_shape(mp3_writer_t *w, const uint8_t *h)         /* the smallest it fits in */
{
    mp3_hdr_t x;
    memcpy(w->first, h, 4);
    w->first[1] |= 1;                        /* no checksum */
    for (int b = 1; b < 15; b++) {
        w->first[2] = (uint8_t)(b << 4 | (h[2] & 0x0C));
        if (mp3_header(w->first, &x) && x.size >= 4 + 32 + 120) { w->info = x.size; return true; }
    }
    return false;
}

static void info_make(const mp3_writer_t *w, uint8_t *b)
{
    mp3_hdr_t h;
    memset(b, 0, w->info);
    memcpy(b, w->first, 4);
    mp3_header(b, &h);
    uint8_t *p = b + 4 + (h.mpeg1 ? (h.ch == 1 ? 17 : 32) : (h.ch == 1 ? 9 : 17));
    memcpy(p, w->vbr ? "Xing" : "Info", 4);
    p[7] = 7;
    wb(p + 8, w->frames);
    wb(p + 12, w->bytes + w->info);
    for (uint32_t i = 0; i < 100 && w->frames; i++) {
        const uint32_t fr = (uint32_t)((uint64_t)w->frames * i / 100), k = fr / w->every, last = (w->frames - 1) / w->every;
        uint64_t at = w->spot[k];
        const uint64_t next = k < last ? w->spot[k + 1] : w->bytes;
        const uint32_t in = k < last ? w->every : w->frames - last * w->every;
        at += (next - at) * (fr - k * w->every) / in;
        p[16 + i] = (uint8_t)(at * 256 / w->bytes);
    }
}

/* ---- writing ---- */
static int flush(mp3_writer_t *w)
{
    if (w->n && !w->bad && bf_write(w->f, w->buf, w->n) != w->n) w->bad = true;
    w->n = 0;
    return w->bad ? -1 : 0;
}

static void counted(mp3_writer_t *w, uint32_t len, uint32_t bitrate)
{
    if (w->frames && bitrate != w->bitrate) w->vbr = true;
    if (!w->frames) w->bitrate = bitrate;
    if (!(w->frames % w->every)) {
        if (w->frames / w->every == SPOTS) {
            for (int i = 0; i < SPOTS / 2; i++) w->spot[i] = w->spot[2 * i];
            w->every *= 2;
        }
        if (!(w->frames % w->every)) w->spot[w->frames / w->every] = w->bytes;
    }
    w->frames++;
    w->bytes += len;
}

static mp3_writer_t *fresh(const char *path, bf_mode_t mode)
{
    mp3_writer_t *w = calloc(1, sizeof *w);
    if (!w) return NULL;
    snprintf(w->path, sizeof w->path, "%s", path);
    w->every = 1;
    if (!(w->f = bf_open(path, mode))) { free(w); return NULL; }
    return w;
}

mp3_writer_t *mp3w_open(const char *path) { return fresh(path, BF_CREATE); }

int mp3w_frame(mp3_writer_t *w, const uint8_t *frame, size_t len)
{
    mp3_hdr_t h;
    if (w->bad || len < 4 || !mp3_header(frame, &h) || h.size != len) return -1;
    if (!w->info) {
        if (!info_shape(w, frame)) return -1;
        w->rate = h.rate;
        w->spf = h.spf;
        const rec_tags_t none = { .encoder = "Tape Deck" };
        tag_make(w->buf, &none);
        info_make(w, w->buf + MP3W_TAG);
        w->n = MP3W_TAG + w->info;
    }
    if (w->n + len > BUF && flush(w)) return -1;
    memcpy(w->buf + w->n, frame, len);
    w->n += len;
    counted(w, (uint32_t)len, h.bitrate);
    return 0;
}

int      mp3w_sync(mp3_writer_t *w) { if (flush(w) || bf_sync(w->f)) w->bad = true; return w->bad ? -1 : 0; }
uint32_t mp3w_duration_ms(const mp3_writer_t *w) { return w->rate ? (uint32_t)((uint64_t)w->frames * w->spf * 1000 / w->rate) : 0; }
uint64_t mp3w_bytes(const mp3_writer_t *w) { return w->bytes; }

int mp3w_close(mp3_writer_t *w, const rec_tags_t *tags)
{
    int rc = flush(w);
    if (!w->info) rc = -1;
    if (!rc) {
        tag_make(w->buf, tags);
        info_make(w, w->buf + MP3W_TAG);
        if (bf_seek(w->f, 0) || bf_write(w->f, w->buf, MP3W_TAG + w->info) != MP3W_TAG + w->info) rc = -1;
    }
    if (bf_close(w->f)) rc = -1;
    free(w);
    return rc;
}

void mp3w_abort(mp3_writer_t *w)
{
    bf_close(w->f);
    remove(w->path);
    free(w);
}

int mp3w_recover(const char *path, const rec_tags_t *tags, uint32_t *duration_ms)
{
    mp3_writer_t *w = fresh(path, BF_UPDATE);
    if (!w) return -1;
    uint64_t at = MP3W_TAG;
    size_t got = 0, p = 0;
    mp3_hdr_t h;
    bool ok = bf_read(w->f, w->buf, 10) == 10 && !memcmp(w->buf, "ID3\4", 4) && bf_seek(w->f, at) == 0;
    while (ok) {                             /* from frame to frame, up to the one that was cut off */
        if (got - p < 4 || !mp3_header(w->buf + p, &h) || h.size > got - p) {
            if (got - p >= 4 && !mp3_header(w->buf + p, &h)) break;
            memmove(w->buf, w->buf + p, got - p);
            got -= p;
            p = 0;
            const size_t k = bf_read(w->f, w->buf + got, BUF - got);
            if (!k) break;
            got += k;
            continue;
        }
        if (!w->info) {
            memcpy(w->first, w->buf + p, 4);
            w->info = h.size;
            w->rate = h.rate;
            w->spf = h.spf;
            ok = h.size >= 4 + 32 + 120;
        } else counted(w, h.size, h.bitrate);
        p += h.size;
        at += h.size;
    }
    if (!ok || !w->frames || bf_truncate(w->f, at)) { bf_close(w->f); free(w); return -1; }
    *duration_ms = mp3w_duration_ms(w);
    w->n = 0;
    return mp3w_close(w, tags);
}
