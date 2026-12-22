#include "work/render.h"
#include "dsp/pcm_conv.h"
#include "lib/bigfile.h"
#include "play/decoder.h"
#include "rec/ogg_opus_writer.h"
#include "rec/resample.h"
#include "rec/wav_file.h"
#include "encoder/impl/esp_opus_enc.h"
#include "esp_heap_caps.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FW_NAME "Tape Deck 0.2"
static void *ps_malloc(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); }

/* ---- Opus file with one stream, or one per channel ------------------------------------------------ */
typedef struct {
    void    *enc;
    rs_t    *rs;
    int16_t *fifo;                      /* at the encoder's rate */
    size_t   n, cap;                    /* frames */
} stream_t;

typedef struct {
    oo_writer_t *w;
    stream_t *s;
    int       ns;
    uint8_t   ch;                       /* of each stream */
    uint32_t  in_rate, rate;            /* that comes in, that the encoder runs at */
    size_t    frame;                    /* 20 ms at `rate` */
    uint8_t  *pkt, *joined;
    int       pkt_cap;
    uint16_t  pre_skip;
    uint64_t  fed, packets;             /* frames in, at in_rate */
    rn_result_t err;
} opus_t;

static void opus_free(opus_t *o)
{
    for (int i = 0; o->s && i < o->ns; i++) {
        if (o->s[i].enc) esp_opus_enc_close(o->s[i].enc);
        rs_destroy(o->s[i].rs);
        heap_caps_free(o->s[i].fifo);
    }
    free(o->s);
    heap_caps_free(o->pkt);
    heap_caps_free(o->joined);
    if (o->w) oo_abort(o->w);
    memset(o, 0, sizeof *o);
}

static rn_result_t opus_begin(opus_t *o, const char *path, uint8_t channels, uint32_t in_rate, unsigned kbps, const rec_tags_t *tags)
{
    memset(o, 0, sizeof *o);
    o->ns = channels > 2 ? channels : 1;
    o->ch = channels > 2 ? 1 : channels;
    o->in_rate = in_rate;
    /* Opus takes some rates as they are; speech at 16 kHz stays there */
    o->rate = in_rate == 24000 || in_rate == 16000 || in_rate == 12000 || in_rate == 8000 ? in_rate : 48000;
    o->frame = o->rate / 50;
    if (!(o->s = calloc((size_t)o->ns, sizeof *o->s))) return RN_ERR_MEM;
    esp_opus_enc_config_t ec = ESP_OPUS_ENC_CONFIG_DEFAULT();
    ec.sample_rate = (int)o->rate;
    ec.channel = o->ch;
    ec.bits_per_sample = 16;
    ec.bitrate = (int)(o->ch == 2 ? kbps : kbps / 2) * 1000;
    if (o->rate <= 16000 && ec.bitrate > 32000 * o->ch) ec.bitrate = 32000 * o->ch;
    ec.frame_duration = ESP_OPUS_ENC_FRAME_DURATION_20_MS;
    ec.application_mode = ESP_OPUS_ENC_APPLICATION_AUDIO;
    ec.complexity = o->ns > 2 ? 5 : 8;                 /* there is time, but 16 channels are 16 encoders */
    ec.enable_vbr = true;
    for (int i = 0; i < o->ns; i++) {
        stream_t *s = &o->s[i];
        if (esp_opus_enc_open(&ec, sizeof ec, &s->enc) != ESP_AUDIO_ERR_OK) { s->enc = NULL; return RN_ERR_CODEC; }
        if (in_rate != o->rate && !(s->rs = rs_create_rate(o->ch, in_rate, o->rate))) return RN_ERR_CODEC;
        s->cap = o->frame * 4;
        if (!(s->fifo = ps_malloc(s->cap * o->ch * sizeof(int16_t)))) return RN_ERR_MEM;
    }
    int in_sz = 0, out_sz = 0;
    esp_opus_enc_get_frame_size(o->s[0].enc, &in_sz, &out_sz);
    o->pkt_cap = out_sz > 1500 ? out_sz : 1500;
    o->pkt = ps_malloc((size_t)o->pkt_cap);
    o->joined = ps_malloc((size_t)o->ns * (size_t)(o->pkt_cap + 2));
    if (!o->pkt || !o->joined) return RN_ERR_MEM;
    o->pre_skip = 312;
    esp_audio_enc_info_t info = { 0 };
    if (esp_opus_enc_get_info(o->s[0].enc, &info) == ESP_AUDIO_ERR_OK && info.codec_spec_info &&
        info.spec_info_len >= 12 && !memcmp(info.codec_spec_info, "OpusHead", 8))
        o->pre_skip = (uint16_t)(info.codec_spec_info[10] | info.codec_spec_info[11] << 8);
    o->w = oo_open(path, channels, in_rate, o->pre_skip, tags, 0);
    return o->w ? RN_OK : RN_ERR_WRITE;
}

/* room for n more frames at the end of the queue */
static int16_t *room(opus_t *o, stream_t *s, size_t n)
{
    if (s->n + n > s->cap) {
        size_t cap = (s->n + n) * 2;
        int16_t *b = heap_caps_realloc(s->fifo, cap * o->ch * sizeof(int16_t), MALLOC_CAP_SPIRAM);
        if (!b) { o->err = RN_ERR_MEM; return NULL; }
        s->fifo = b;
        s->cap = cap;
    }
    return s->fifo + s->n * o->ch;
}

/* The same number of frames has to go to every stream before opus_encode. */
static void opus_feed(opus_t *o, int i, const int16_t *pcm, size_t n)
{
    stream_t *s = &o->s[i];
    size_t most = s->rs ? rs_max_out_of(s->rs, n) : n;
    int16_t *d = room(o, s, most);
    if (!d) return;
    if (s->rs) s->n += rs_process(s->rs, pcm, n, d, most);
    else { memcpy(d, pcm, n * o->ch * sizeof(int16_t)); s->n += n; }
    if (i == 0) o->fed += n;
}

static void opus_encode(opus_t *o)
{
    while (!o->err && o->s[0].n >= o->frame) {
        size_t len = 0;
        for (int i = 0; i < o->ns; i++) {
            stream_t *s = &o->s[i];
            esp_audio_enc_in_frame_t in = { .buffer = (uint8_t *)s->fifo, .len = (uint32_t)(o->frame * o->ch * sizeof(int16_t)) };
            esp_audio_enc_out_frame_t out = { .buffer = o->pkt, .len = (uint32_t)o->pkt_cap };
            size_t add = 0;
            if (esp_opus_enc_process(s->enc, &in, &out) == ESP_AUDIO_ERR_OK && out.encoded_bytes)
                add = oo_join(o->joined + len, o->pkt, out.encoded_bytes, i == o->ns - 1);
            if (!add) { o->err = RN_ERR_CODEC; return; }
            len += add;
            s->n -= o->frame;
            memmove(s->fifo, s->fifo + o->frame * o->ch, s->n * o->ch * sizeof(int16_t));
        }
        if (oo_write_packet(o->w, o->joined, len, OO_RATE / 50) != 0) { o->err = RN_ERR_WRITE; return; }
        o->packets++;
    }
}

static rn_result_t opus_end(opus_t *o)
{
    uint64_t want = o->fed * OO_RATE / o->in_rate;                    /* 48 kHz samples of sound */
    /* the encoder holds some back: silence until all of it is out */
    while (!o->err && o->packets * (OO_RATE / 50) < want + o->pre_skip) {
        for (int i = 0; i < o->ns; i++) {
            stream_t *s = &o->s[i];
            size_t pad = s->n < o->frame ? o->frame - s->n : 0;
            int16_t *d = room(o, s, pad);
            if (!d) return o->err;
            memset(d, 0, pad * o->ch * sizeof(int16_t));
            s->n += pad;
        }
        opus_encode(o);
    }
    if (o->err) return o->err;
    int rc = oo_close(o->w, NULL, want, NULL);
    o->w = NULL;
    return rc ? RN_ERR_WRITE : RN_OK;
}

/* ---- WAV to Opus ------------------------------------------------------------------------------------- */
rn_result_t render_convert(const char *in, const char *out, unsigned kbps, rn_tick_t tick, void *ctx)
{
    bf_t *f = bf_open(in, BF_READ);
    if (!f) return RN_ERR_READ;
    wav_info_t *wi = malloc(sizeof *wi);
    opus_t o = { 0 };
    pconv_t **pc = NULL;
    uint8_t *raw = NULL;
    int16_t *pcm = NULL;
    rn_result_t rc = wi ? RN_ERR_READ : RN_ERR_MEM;
    if (!wi || wav_parse(f, wi) || !wi->frames || wi->fmt.rate > 192000) goto done;

    const wav_fmt_t *m = &wi->fmt;
    const size_t fb = wav_frame_bytes(m), block = m->rate / 50;
    char comment[96];
    snprintf(comment, sizeof comment, "Converted by Tape Deck from WAV: %u channel%s, %u bit, %.1f kHz", m->channels,
             m->channels == 1 ? "" : "s", m->bits, m->rate / 1000.0);
    const rec_tags_t tags = { .title = wi->title, .artist = wi->artist, .album = wi->album, .genre = wi->genre,
                              .recorded = wi->recorded, .comment = comment, .encoder = FW_NAME, .track_no = wi->track_no };
    if ((rc = opus_begin(&o, out, m->channels, m->rate / pconv_div(m), kbps, &tags)) != RN_OK) goto done;
    rc = RN_ERR_MEM;
    raw = ps_malloc(block * fb);
    pcm = ps_malloc((block + 1) * 2 * sizeof *pcm);
    pc = calloc((size_t)o.ns, sizeof *pc);
    if (!raw || !pcm || !pc) goto done;
    for (int i = 0; i < o.ns; i++) if (!(pc[i] = pconv_new(m, (uint8_t)i, o.ch))) goto done;

    rc = RN_ERR_READ;
    if (bf_seek(f, wi->data_off)) goto done;
    for (uint64_t at = 0; at < wi->frames;) {
        if (!tick(ctx, (uint32_t)(at * 1000 / wi->frames))) { rc = RN_STOPPED; goto done; }
        size_t n = wi->frames - at < block ? (size_t)(wi->frames - at) : block;
        if (bf_read(f, raw, n * fb) != n * fb) goto done;             /* never a shorter copy of a good recording */
        for (int i = 0; i < o.ns; i++) opus_feed(&o, i, pcm, pconv_run(pc[i], raw, n, pcm));
        opus_encode(&o);
        if (o.err) { rc = o.err; goto done; }
        at += n;
    }
    rc = opus_end(&o);
done:
    for (int i = 0; pc && i < o.ns; i++) pconv_free(pc[i]);
    free(pc);
    opus_free(&o);
    heap_caps_free(raw);
    heap_caps_free(pcm);
    free(wi);
    bf_close(f);
    return rc;
}

/* ---- effects ------------------------------------------------------------------------------------------- */
typedef struct {
    fx_t    *fx;
    opus_t   o;
    wav_writer_t *w;
    uint64_t skip, left;                 /* decoded frames to drop, then to keep */
    uint8_t  ch;
    rn_result_t err;
} fxjob_t;

static void put(fxjob_t *j, int16_t *pcm, size_t n)
{
    fx_process(j->fx, pcm, n);
    if (j->w) { if (wav_write(j->w, pcm, n * j->ch * sizeof(int16_t))) j->err = RN_ERR_WRITE; return; }
    opus_feed(&j->o, 0, pcm, n);
    opus_encode(&j->o);
    if (j->o.err) j->err = j->o.err;
}

static void take(void *ctx, int16_t *pcm, size_t n, uint8_t ch)
{
    fxjob_t *j = ctx;
    if (j->err || ch != j->ch) return;
    size_t k = j->skip < n ? (size_t)j->skip : n;
    j->skip -= k;
    n -= k;
    if (n > j->left) n = (size_t)j->left;
    j->left -= n;
    if (n) put(j, pcm + k * ch, n);
}

rn_result_t render_effects(const char *in, const char *out, bool to_wav, unsigned kbps, const fx_params_t *fx, rn_tick_t tick, void *ctx)
{
    enum { FRAME = 8192 };
    fxjob_t *j = calloc(1, sizeof *j);
    media_info_t *mi = malloc(sizeof *mi);
    decoder_t dec = { 0 };
    uint8_t *frame = ps_malloc(FRAME);
    media_reader_t *r = j && mi && frame ? mr_open(in, mi) : NULL;
    rn_result_t rc = j && mi && frame ? RN_ERR_READ : RN_ERR_MEM;
    if (!r) goto done;
    char title[sizeof mi->title + 16];
    snprintf(title, sizeof title, "%s (edited)", mi->title);
    const rec_tags_t tags = { .title = title, .artist = mi->artist, .album = mi->album, .genre = mi->genre, .encoder = FW_NAME,
                              .comment = "Edited with Tape Deck", .track_no = mi->track_no, .track_total = mi->track_total };
    j->ch = mi->channels;
    j->skip = mi->pre_skip;
    j->left = mi->total_samples ? mi->total_samples : UINT64_MAX;
    rc = RN_ERR_CODEC;
    if (!decoder_open(&dec, mi)) goto done;
    rc = RN_ERR_MEM;
    if (!(j->fx = fx_create(mi->sample_rate, mi->channels))) goto done;
    fx_set(j->fx, fx);
    if (to_wav) {
        const wav_fmt_t f = { mi->sample_rate, mi->channels, 16, false };
        rc = (j->w = wav_open(out, &f)) ? RN_OK : RN_ERR_WRITE;
    } else {
        rc = opus_begin(&j->o, out, mi->channels, mi->sample_rate, kbps, &tags);
    }
    if (rc != RN_OK) goto done;
    size_t len;
    uint32_t samples;
    int got, bad = 0;
    while ((got = mr_read(r, frame, FRAME, &len, &samples)) == 1 && j->left) {
        uint32_t at = mr_pos_ms(r);
        if (!tick(ctx, mi->duration_ms ? (uint32_t)((uint64_t)(at < mi->duration_ms ? at : mi->duration_ms) * 990 / mi->duration_ms) : 0)) { rc = RN_STOPPED; goto done; }
        if (len > FRAME || decoder_run(&dec, frame, len, take, j) < 0) {
            if (++bad > 50) { rc = RN_ERR_CODEC; goto done; }            /* not a scratch but the wrong kind of file */
        }
        if (j->err) { rc = j->err; goto done; }
    }
    if (got < 0) { rc = RN_ERR_READ; goto done; }
    /* the room goes on after the song */
    uint64_t tail = (uint64_t)fx_tail_ms(fx) * mi->sample_rate / 1000;
    if (tail > 10u * mi->sample_rate) tail = 10u * mi->sample_rate;
    while (tail && !j->err) {
        size_t n = tail < 1024 ? (size_t)tail : 1024;
        if (!tick(ctx, 995)) { rc = RN_STOPPED; goto done; }
        memset(frame, 0, n * j->ch * sizeof(int16_t));
        put(j, (int16_t *)(void *)frame, n);
        tail -= n;
    }
    if (j->err) rc = j->err;
    else if (j->w) { rc = wav_close(j->w, &tags) ? RN_ERR_WRITE : RN_OK; j->w = NULL; }
    else rc = opus_end(&j->o);
done:
    if (j) {
        if (j->w) wav_abort(j->w);
        opus_free(&j->o);
        fx_destroy(j->fx);
    }
    decoder_close(&dec);
    heap_caps_free(dec.pcm);
    mr_close(r);
    heap_caps_free(frame);
    free(mi);
    free(j);
    return rc;
}
