#include "work/render.h"
#include "soundkit/denoise.h"
#include "audiofiles/pcm_conv.h"
#define AUDIOPRINTS_OLD_PRINTS                /* still in use here, knowingly: audioprints/old.h */
#include "audioprints/tones.h"
#include "audiofiles/bigfile.h"
#include "audioprints/print.h"
#include "play/decoder.h"
#include "play/vocals.h"
#include "audiofiles/ogg_opus_writer.h"
#include "soundkit/resample.h"
#include "audiofiles/flac_file.h"
#include "audiofiles/wav_file.h"
#include "encoder/impl/esp_opus_enc.h"
#include "esp_heap_caps.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FW_NAME "Tape Deck 0.2"
static void *ps_malloc(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); }

#define MUSIC_KBPS 128                   /* of a file with the voice apart: together they are as good as one of 128 (measured) */
#define VOICE_KBPS 64

/* ---- Opus file with one stream, or one per channel, or two stereo ones ------------------------------------------------ */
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
    const bool stems = tags && tags->stems;
    o->ns = stems ? 2 : channels > 2 ? channels : 1;
    o->ch = stems ? 2 : channels > 2 ? 1 : channels;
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
        if (stems) ec.bitrate = (i ? VOICE_KBPS : MUSIC_KBPS) * 1000;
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

/* ---- recordings to Opus or FLAC ------------------------------------------------------------------------ */
/* the samples of a WAV or FLAC file as they are */
typedef struct {
    bf_t *f;
    flac_reader_t *fl;
    wav_info_t w;
    media_info_t mi;                    /* tags */
} pcm_in_t;

static bool in_open(pcm_in_t *p, const char *path)
{
    if (media_probe(path, &p->mi) || !(p->f = bf_open(path, BF_READ))) return false;
    if (p->mi.fmt == MF_WAV) return wav_parse(p->f, &p->w) == 0 && p->w.frames && bf_seek(p->f, p->w.data_off) == 0;
    flac_info_t fi;
    if (p->mi.fmt != MF_FLAC || flac_parse(p->f, &fi)) return false;
    p->w.fmt = fi.fmt;
    p->w.frames = fi.frames ? fi.frames : flac_count(p->f, &fi);
    return p->w.frames && (p->fl = flac_reader(p->f, &fi));
}

static bool in_read(pcm_in_t *p, uint8_t *raw, size_t n)
{
    const size_t fb = wav_frame_bytes(&p->w.fmt);
    return p->fl ? flac_read(p->fl, raw, n) == n : bf_read(p->f, raw, n * fb) == n * fb;
}

rn_result_t render_convert(const char *in, const char *out, rn_to_t to, unsigned kbps, rn_tick_t tick, void *ctx)
{
    pcm_in_t *p = calloc(1, sizeof *p);
    if (!p) return RN_ERR_MEM;
    opus_t o = { 0 };
    flac_writer_t *w = NULL;
    pconv_t **pc = NULL;
    uint8_t *raw = NULL, *art = NULL;
    int16_t *pcm = NULL;
    size_t art_len = 0;
    rn_result_t rc = RN_ERR_READ;
    if (!in_open(p, in) || p->w.fmt.rate > 192000) goto done;

    const wav_fmt_t *m = &p->w.fmt;
    const size_t fb = wav_frame_bytes(m), block = m->rate / 50;
    char comment[96];
    snprintf(comment, sizeof comment, "Converted by Tape Deck from %s: %u channel%s, %u bit, %.1f kHz", p->fl ? "FLAC" : "WAV", m->channels,
             m->channels == 1 ? "" : "s", m->bits, m->rate / 1000.0);
    if (p->mi.has_cover) media_cover(in, &art, &art_len);
    const rec_tags_t tags = { .title = p->mi.title, .artist = p->mi.artist, .album = p->mi.album, .genre = p->mi.genre,
                              .recorded = p->w.recorded, .source = p->mi.source, .from = media_from_word(p->mi.from), .place = p->mi.place, .comment = comment, .encoder = FW_NAME, .track_no = p->mi.track_no,
                              .track_total = p->mi.track_total, .cover_jpeg = art, .cover_len = art_len };
    if (to == RN_TO_FLAC) {
        rc = flac_can(m) ? RN_ERR_WRITE : RN_ERR_KIND;
        if (rc == RN_ERR_KIND || !(w = flac_open(out, m, &tags))) goto done;
    } else if ((rc = opus_begin(&o, out, m->channels, m->rate / pconv_div(m), kbps, &tags)) != RN_OK) goto done;
    rc = RN_ERR_MEM;
    raw = ps_malloc(block * fb);
    pcm = ps_malloc((block + 1) * 2 * sizeof *pcm);
    pc = calloc(o.ns ? (size_t)o.ns : 1, sizeof *pc);
    if (!raw || !pcm || !pc) goto done;
    for (int i = 0; i < o.ns; i++) if (!(pc[i] = pconv_new(m, (uint8_t)i, o.ch))) goto done;

    for (uint64_t at = 0; at < p->w.frames;) {
        if (!tick(ctx, (uint32_t)(at * 1000 / p->w.frames))) { rc = RN_STOPPED; goto done; }
        size_t n = p->w.frames - at < block ? (size_t)(p->w.frames - at) : block;
        rc = RN_ERR_READ;
        if (!in_read(p, raw, n)) goto done;                           /* never a shorter copy of a good recording */
        if (w) { rc = RN_ERR_WRITE; if (flac_write(w, raw, n * fb)) goto done; }
        for (int i = 0; i < o.ns; i++) opus_feed(&o, i, pcm, pconv_run(pc[i], raw, n, pcm));
        if (!w) opus_encode(&o);
        if (o.err) { rc = o.err; goto done; }
        at += n;
    }
    if (w) { rc = flac_close(w, &tags) ? RN_ERR_WRITE : RN_OK; w = NULL; }
    else rc = opus_end(&o);
done:
    for (int i = 0; pc && i < o.ns; i++) pconv_free(pc[i]);
    free(pc);
    if (w) flac_abort(w);
    opus_free(&o);
    heap_caps_free(raw);
    heap_caps_free(pcm);
    free(art);
    flac_reader_free(p->fl);
    if (p->f) bf_close(p->f);
    free(p);
    return rc;
}

/* ---- effects, the speech filter, and the voice apart ------------------------------------------------------------------------------------------- */
typedef struct {
    fx_t    *fx;                         /* or: */
    dn_t    *dn;                         /* or: */
    vocals_t *vox;
    int16_t *part[2]; size_t part_cap;   /* music and voice, stereo */
    rs_t    *rs;                         /* to 48 kHz */
    int16_t *q; size_t qn, qcap;         /* 48 kHz stereo on its way to dn */
    size_t   late;                       /* frames dn still puts out before the first real one */
    uint64_t fed, made;                  /* frames in at the song's rate, out at 16 kHz */
    opus_t   o;
    wav_writer_t *w;
    flac_writer_t *fw;
    uint64_t skip, left;                 /* decoded frames to drop, then to keep */
    uint32_t rate;                       /* the song's */
    uint8_t  ch, in_ch;                  /* more than two come out as stereo */
    cm_t     cm;
    int16_t *mixed; size_t mixed_cap;
    rn_result_t err;
} fxjob_t;

static void out_pcm(fxjob_t *j, const int16_t *pcm, size_t n)
{
    const size_t bytes = n * (j->dn ? 1 : j->ch) * sizeof(int16_t);
    if (j->w) { if (wav_write(j->w, pcm, bytes)) j->err = RN_ERR_WRITE; return; }
    if (j->fw) { if (flac_write(j->fw, pcm, bytes)) j->err = RN_ERR_WRITE; return; }
    opus_feed(&j->o, 0, pcm, n);
    opus_encode(&j->o);
    if (j->o.err) j->err = j->o.err;
}

#define DN_IN 480                        /* 10 ms */
static void speech(fxjob_t *j, const int16_t *pcm, size_t n)
{
    const size_t most = j->rs ? rs_max_out_of(j->rs, n) : n;
    if (j->qn + most > j->qcap) {
        const size_t cap = j->qn + most + DN_IN;
        int16_t *b = heap_caps_realloc(j->q, cap * 2 * sizeof(int16_t), MALLOC_CAP_SPIRAM);
        if (!b) { j->err = RN_ERR_MEM; return; }
        j->q = b;
        j->qcap = cap;
    }
    int16_t *d = j->q + 2 * j->qn;
    if (j->rs) n = rs_process(j->rs, pcm, n, d, most);
    else memcpy(d, pcm, n * j->ch * sizeof(int16_t));
    if (j->ch == 1) for (size_t i = n; i--;) d[2 * i] = d[2 * i + 1] = d[i];
    j->qn += n;
    size_t at = 0;
    for (; j->qn - at >= DN_IN && !j->err; at += DN_IN) {
        int16_t mono[DN_IN / 3];
        size_t got = dn_process(j->dn, j->q + 2 * at, DN_IN, mono), skip = j->late < got ? j->late : got;
        j->late -= skip;
        got -= skip;
        if (j->left == 0 && !j->err) {                       /* the end: not a sample more than there was */
            const uint64_t want = j->fed * DN_RATE / j->rate;
            if (j->made + got > want) got = (size_t)(want - j->made);
        }
        j->made += got;
        if (got) out_pcm(j, mono + skip, got);
    }
    j->qn -= at;
    memmove(j->q, j->q + 2 * at, j->qn * 2 * sizeof(int16_t));
}

/* fed counts what is the song, made what came out */
static void apart(fxjob_t *j, const int16_t *pcm, size_t n)
{
    if (n > j->part_cap) {
        for (int k = 0; k < 2; k++) {
            int16_t *b = heap_caps_realloc(j->part[k], n * 2 * sizeof(int16_t), MALLOC_CAP_SPIRAM);
            if (!b) { j->err = RN_ERR_MEM; return; }
            j->part[k] = b;
        }
        j->part_cap = n;
    }
    if (j->ch == 1) { for (size_t i = 0; i < n; i++) j->part[0][2 * i] = j->part[0][2 * i + 1] = pcm[i]; pcm = j->part[0]; }
    size_t got = vocals_split(j->vox, pcm, n, j->part[0], j->part[1]);
    if (got > j->fed - j->made) got = (size_t)(j->fed - j->made);
    j->made += got;
    if (!got) return;
    for (int k = 0; k < 2; k++) opus_feed(&j->o, k, j->part[k], got);
    opus_encode(&j->o);
    if (j->o.err) j->err = j->o.err;
}

static void put(fxjob_t *j, int16_t *pcm, size_t n)
{
    if (j->vox) { j->fed += n; apart(j, pcm, n); return; }
    if (j->dn) { j->fed += n; speech(j, pcm, n); return; }
    fx_process(j->fx, pcm, n);
    out_pcm(j, pcm, n);
}

static void take(void *ctx, int16_t *pcm, size_t n, uint8_t ch)
{
    fxjob_t *j = ctx;
    if (j->err || ch != j->in_ch) return;
    size_t k = j->skip < n ? (size_t)j->skip : n;
    j->skip -= k;
    n -= k;
    if (n > j->left) n = (size_t)j->left;
    j->left -= n;
    if (!n) return;
    pcm += k * ch;
    if (ch != j->ch) {
        if (n > j->mixed_cap) {
            int16_t *b = heap_caps_realloc(j->mixed, n * j->ch * sizeof(int16_t), MALLOC_CAP_SPIRAM);
            if (!b) { j->err = RN_ERR_MEM; return; }
            j->mixed = b;
            j->mixed_cap = n;
        }
        cm_run(&j->cm, pcm, n, j->mixed);
        pcm = j->mixed;
    }
    put(j, pcm, n);
}

/* fx NULL: the speech filter, or with vox the voice apart */
static rn_result_t render_song(const char *in, const char *out, rn_to_t to, unsigned kbps, const fx_params_t *fx, bool vox, const char *words, rn_tick_t tick, void *ctx)
{
    enum { FRAME = MEDIA_FRAME_MAX };
    fxjob_t *j = calloc(1, sizeof *j);
    media_info_t *mi = malloc(sizeof *mi);
    decoder_t dec = { 0 };
    uint8_t *frame = ps_malloc(FRAME), *art = NULL;
    size_t art_len = 0;
    media_reader_t *r = j && mi && frame ? mr_open(in, mi) : NULL;
    rn_result_t rc = j && mi && frame ? RN_ERR_READ : RN_ERR_MEM;
    if (!r) goto done;
    if (vox && mi->stems) { rc = RN_ERR_KIND; goto done; }
    if (mi->has_cover) media_cover(in, &art, &art_len);
    char title[sizeof mi->title + 16], album[sizeof mi->album + sizeof MEDIA_KARAOKE];
    if (vox) snprintf(title, sizeof title, "%s", mi->title);
    else snprintf(title, sizeof title, "%s (%s)", mi->title, fx ? "edited" : "speech");
    snprintf(album, sizeof album, "%s%s", mi->album, vox ? MEDIA_KARAOKE : "");
    if (mi->stems) { album[media_album_len(album)] = 0; mi->from = FROM_UNKNOWN; }          /* what is made of such a file isn't one */
    const rec_tags_t tags = { .title = title, .artist = mi->artist, .album = album, .genre = mi->genre, .source = mi->source, .from = media_from_word(vox ? FROM_KARAOKE : mi->from), .stems = vox, .lyrics = words, .place = mi->place, .encoder = FW_NAME,
                              .comment = vox ? "Music and voice apart, by Tape Deck" : fx ? "Edited with Tape Deck" : "Noise reduced by Tape Deck", .track_no = mi->track_no, .track_total = mi->track_total,
                              .cover_jpeg = art, .cover_len = art_len };
    j->in_ch = mi->channels;
    j->ch = mi->channels > 2 ? 2 : mi->channels;
    if (j->ch != j->in_ch) {
        cm_map_t two;
        cm_default(&two, 2);
        cm_setup(&j->cm, &mi->map, &two, mi->sample_rate);
    }
    j->skip = mi->pre_skip;
    j->left = mi->total_samples ? mi->total_samples : UINT64_MAX;
    rc = RN_ERR_CODEC;
    if (!decoder_open(&dec, mi)) goto done;
    rc = RN_ERR_MEM;
    j->rate = mi->sample_rate;
    if (fx) {
        if (!(j->fx = fx_create(j->rate, j->ch))) goto done;
        fx_set(j->fx, fx);
    } else if (vox) {
        rc = RN_ERR_CODEC;
        if (!(j->vox = vocals_open(j->rate))) goto done;
    } else {
        if (!(j->dn = dn_create())) goto done;
        if (j->rate != 3 * DN_RATE && !(j->rs = rs_create_rate(j->ch, j->rate, 3 * DN_RATE))) goto done;
        j->late = DN_DELAY;
    }
    const wav_fmt_t f = fx ? (wav_fmt_t){ j->rate, j->ch, 16, false } : (wav_fmt_t){ DN_RATE, 1, 16, false };
    if (vox) {
        rc = opus_begin(&j->o, out, 4, j->rate, 0, &tags);
    } else if (to == RN_TO_FLAC) {
        rc = (j->fw = flac_open(out, &f, &tags)) ? RN_OK : RN_ERR_WRITE;
    } else if (to == RN_TO_WAV) {
        rc = (j->w = wav_open(out, &f)) ? RN_OK : RN_ERR_WRITE;
    } else {
        rc = opus_begin(&j->o, out, f.channels, f.rate, fx ? kbps : 64, &tags);       /* mono gets half: 32 */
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
    uint64_t tail = fx ? (uint64_t)fx_tail_ms(fx) * mi->sample_rate / 1000 : 0;
    if (tail > 10u * mi->sample_rate) tail = 10u * mi->sample_rate;
    while (tail && !j->err) {
        size_t n = tail < 1024 ? (size_t)tail : 1024;
        if (!tick(ctx, 995)) { rc = RN_STOPPED; goto done; }
        memset(frame, 0, n * j->ch * sizeof(int16_t));
        put(j, (int16_t *)(void *)frame, n);
        tail -= n;
    }
    if (j->dn) {                                             /* what is still inside comes out with silence behind it */
        const uint64_t want = j->fed * DN_RATE / j->rate;
        j->left = 0;
        memset(frame, 0, 512 * j->ch * sizeof(int16_t));
        while (!j->err && j->made < want) speech(j, (int16_t *)(void *)frame, 512);
    }
    if (j->vox) {
        memset(frame, 0, 512 * j->ch * sizeof(int16_t));
        while (!j->err && j->made < j->fed) apart(j, (int16_t *)(void *)frame, 512);
    }
    if (j->err) rc = j->err;
    else if (j->w) { rc = wav_close(j->w, &tags) ? RN_ERR_WRITE : RN_OK; j->w = NULL; }
    else if (j->fw) { rc = flac_close(j->fw, &tags) ? RN_ERR_WRITE : RN_OK; j->fw = NULL; }
    else rc = opus_end(&j->o);
done:
    if (j) {
        if (j->w) wav_abort(j->w);
        if (j->fw) flac_abort(j->fw);
        opus_free(&j->o);
        fx_destroy(j->fx);
        dn_destroy(j->dn);
        vocals_close(j->vox);
        for (int k = 0; k < 2; k++) heap_caps_free(j->part[k]);
        rs_destroy(j->rs);
        heap_caps_free(j->q);
        heap_caps_free(j->mixed);
    }
    decoder_free(&dec);
    mr_close(r);
    heap_caps_free(frame);
    free(art);
    free(mi);
    free(j);
    return rc;
}

rn_result_t render_effects(const char *in, const char *out, rn_to_t to, unsigned kbps, const fx_params_t *fx, rn_tick_t tick, void *ctx)
{
    return render_song(in, out, to, kbps, fx, false, NULL, tick, ctx);
}

rn_result_t render_speech(const char *in, const char *out, rn_to_t to, unsigned kbps, rn_tick_t tick, void *ctx)
{
    (void)kbps;                                              /* speech needs what it needs */
    return render_song(in, out, to, 0, NULL, false, NULL, tick, ctx);
}

rn_result_t render_vocals(const char *in, const char *out, const char *words, rn_tick_t tick, void *ctx)
{
    return render_song(in, out, RN_TO_OPUS, 0, NULL, true, words, tick, ctx);
}

/* ---- the sound of a song, for whoever wants to know something about it ---- */
typedef enum { LS_MORE, LS_ENOUGH, LS_NO_MEM } listen_t;
typedef struct {
    bool     (*begin)(void *arg, uint32_t rate, int ch);     /* false: no memory */
    listen_t (*feed)(void *arg, const int16_t *pcm, size_t n);
    void *arg;
    bool low;                                                /* the low notes in one channel will do (play/decoder.h): begin is told the rate */
    uint8_t in_ch, ch;                                       /* what it gets has one channel or two */
    cm_t cm;
    int16_t *mixed;
    size_t mixed_cap;
    listen_t now;
} listenjob_t;

static void listen_take(void *ctx, int16_t *pcm, size_t n, uint8_t ch)
{
    listenjob_t *j = ctx;
    if (j->now != LS_MORE || ch != j->in_ch) return;
    if (ch != j->ch) {
        if (n > j->mixed_cap) {
            int16_t *b = heap_caps_realloc(j->mixed, n * j->ch * sizeof(int16_t), MALLOC_CAP_SPIRAM);
            if (!b) { j->now = LS_NO_MEM; return; }
            j->mixed = b;
            j->mixed_cap = n;
        }
        cm_run(&j->cm, pcm, n, j->mixed);
        pcm = j->mixed;
    }
    j->now = j->feed(j->arg, pcm, n);
}

static rn_result_t listen_to(const char *in, listenjob_t *j, rn_tick_t tick, void *ctx)
{
    enum { FRAME = MEDIA_FRAME_MAX };
    media_info_t *mi = malloc(sizeof *mi);
    decoder_t dec = { 0 };
    uint8_t *frame = ps_malloc(FRAME);
    media_reader_t *r = mi && frame ? mr_open(in, mi) : NULL;
    rn_result_t rc = mi && frame ? RN_ERR_READ : RN_ERR_MEM;
    if (!r) goto done;
    rc = RN_ERR_KIND;
    if (!mi->channels || mi->sample_rate < 8000 || mi->sample_rate > 192000) goto done;
    j->in_ch = mi->channels;
    j->ch = mi->channels > 2 ? 2 : mi->channels;
    if (j->ch != j->in_ch) {
        cm_map_t two;
        cm_default(&two, 2);
        cm_setup(&j->cm, &mi->map, &two, mi->sample_rate);
    }
    rc = RN_ERR_CODEC;
    dec.low = j->low;
    if (!decoder_open(&dec, mi)) goto done;
    if (dec.low) j->in_ch = j->ch = 1;
    rc = RN_ERR_MEM;
    if (!j->begin(j->arg, dec.low ? dec.rate : mi->sample_rate, j->ch)) goto done;
    size_t len;
    uint32_t samples;
    int got = 1, bad = 0;
    while (j->now == LS_MORE && (got = mr_read(r, frame, FRAME, &len, &samples)) == 1) {
        if (!tick(ctx, 0)) { rc = RN_STOPPED; goto done; }
        if ((len > FRAME || decoder_run(&dec, frame, len, listen_take, j) < 0) && ++bad > 50) { rc = RN_ERR_CODEC; goto done; }
    }
    rc = j->now == LS_NO_MEM ? RN_ERR_MEM : got < 0 ? RN_ERR_READ : RN_OK;
done:
    heap_caps_free(j->mixed);
    decoder_free(&dec);
    mr_close(r);
    heap_caps_free(frame);
    free(mi);
    return rc;
}

/* its print */
typedef struct { tones_t *t; uint8_t *steps; int cap, n; } printjob_t;
static void print_tone(void *arg, uint32_t n, const float v[TONES])
{
    printjob_t *j = arg;
    if (n % TONES_STEP || n / TONES_STEP >= (uint32_t)j->cap) return;
    print_pack(v, j->steps + n / TONES_STEP * PRINT_STEP);
    j->n = (int)(n / TONES_STEP) + 1;
}
static bool print_begin(void *arg, uint32_t rate, int ch) { printjob_t *j = arg; return (j->t = tones_create(rate, ch, print_tone, j)) != NULL; }
static listen_t print_feed(void *arg, const int16_t *pcm, size_t n) { printjob_t *j = arg; tones_feed(j->t, pcm, n); return j->n < j->cap ? LS_MORE : LS_ENOUGH; }

rn_result_t render_print(const char *in, uint8_t *steps, int cap, int *n, rn_tick_t tick, void *ctx)
{
    printjob_t j = { .steps = steps, .cap = cap };
    listenjob_t *l = calloc(1, sizeof *l);
    *n = 0;
    if (!l) return RN_ERR_MEM;
    l->begin = print_begin;
    l->feed = print_feed;
    l->arg = &j;
    const rn_result_t rc = listen_to(in, l, tick, ctx);
    if (rc == RN_OK || rc == RN_ERR_READ) *n = j.n;
    tones_destroy(j.t);
    free(l);
    return rc;
}


/* its parts, and what the model wants to hear of them */
#define SOUND_LONG 1800                                      /* s. A longer one is a whole evening, and nobody looks for what it sounds like at the end */
#ifdef TD_SLICES
/* its prints of the third kind: mono at 8 kHz into two encoders, which make their blocks at the same moments */
#include "audioprints/slices.h"
#include "work/slicer.h"
#include "esp_timer.h"
#include <math.h>
#include <stdatomic.h>
static _Atomic uint64_t s_slices_us[3];
void render_slices_took(uint64_t us[3]) { for (int i = 0; i < 3; i++) us[i] = s_slices_us[i]; }
#if defined(__APPLE__) || defined(TD_APP)                    /* a computer or a phone: with fractions */
#define SLICE_FLOATS
#ifdef __APPLE__
#include <Accelerate/Accelerate.h>
static float slice_sum(const float *a, const float *b, int n) { float v = 0; vDSP_dotpr(a, 1, b, 1, &v, (vDSP_Length)n); return v; }
#else
/* 16 sums side by side, which the compiler makes SIMD of; n is a multiple of 32 */
static float slice_sum(const float *a, const float *b, int n)
{
    float s[16] = { 0 }, v = 0;
    for (int i = 0; i + 16 <= n; i += 16) for (int k = 0; k < 16; k++) s[k] += a[i + k] * b[i + k];
    for (int k = 0; k < 16; k++) v += s[k];
    return v;
}
#endif
#endif
/* To 8 kHz in one step: each sample that is made is the sound around its moment behind a low pass, which lets through what the
 * slices look at, up to 3.6 kHz, and nothing that would come down into it. The moments fall between the samples of the sound in
 * only so many ways (80 from 44.1 kHz, 1 from 48), and for each there is a row of the low pass: one sum of products a sample,
 * Accelerate's where there is one. The resampler for the deck's sound (soundkit) took half the time of a print here; it is only
 * asked for rates that fall in too many ways. */
typedef struct { slices_t *s[2]; uint8_t *out[2]; size_t rec[2]; int n[2], cap, ch; rs_t *rs; int ways, step, taps, have, acc, shift, fine; float *h, *buf; int16_t *hq, *bq; int16_t mono[256], low[1024]; } slicejob_t;
static bool slice_begin(void *arg, uint32_t rate, int ch)
{
    slicejob_t *j = arg;
    slices_plan_t plan[2];
    if (!slices_plan_make(&plan[0], 20, 1) || !slices_plan_make(&plan[1], 160, 1)) return false;
    for (int k = 0; k < 2; k++) { j->rec[k] = slices_record(plan[k]); if (!(j->s[k] = slices_create(plan[k], SLICER_LOW, SLICER_HIGH))) return false; }
    j->ch = ch;
    if (rate == SLICES_RATE) return true;
    uint32_t g = rate, r = SLICES_RATE;
    while (r) { const uint32_t x = g % r; g = r; r = x; }
    j->ways = (int)(SLICES_RATE / g);
    j->step = (int)(rate / g);                               /* a sample made is step / ways of the sound's further on */
    if (j->ways > 320) { j->ways = 0; return (j->rs = rs_create_rate(1, rate, SLICES_RATE)) != NULL; }
    const int half = 16 * (int)((rate + SLICES_RATE - 1) / SLICES_RATE);
    j->taps = 2 * half;
    const double fc = 3900.0 / rate;                         /* half way down there; gone 800 Hz further up */
    j->have = half - 1;                                      /* silence before the first sample: the first one made is the song's first */
#ifdef SLICE_FLOATS
    j->h = malloc(sizeof(float) * (size_t)j->ways * (size_t)j->taps);
    j->buf = malloc(sizeof(float) * (size_t)(j->taps + 256));
    if (!j->h || !j->buf) return false;
    for (int w = 0; w < j->ways; w++) {
        float *h = j->h + (size_t)w * (size_t)j->taps;
        double sum = 0;
        for (int k = 0; k < j->taps; k++) {
            const double d = k - (half - 1) - (double)w / j->ways, x = 2 * M_PI * fc * d;
            const double v = fabs(d) >= half ? 0 : (fabs(x) < 1e-9 ? 1 : sin(x) / x) * (0.54 + 0.46 * cos(M_PI * d / half));
            h[k] = (float)v;
            sum += v;
        }
        for (int k = 0; k < j->taps; k++) h[k] = (float)(h[k] / sum);
    }
    memset(j->buf, 0, sizeof(float) * (size_t)j->have);
#else
    /* A chip: the rows and the sound as whole numbers of 16 bits, which the S31 multiplies and adds 8 at a time (slices_dot).
     * The rows are as large as 16 bits hold, and each adds up to 1 exactly, so a steady level stays what it was.
     * Where the moments fall in more than 80 ways (320 from the 11 kHz that an MP3's low notes come at: 41 KB, which every 40 ms
     * of sound went all over, in a cache of 64 KB that all share) there are rows for SLICE_FINE of them and one more, 4 KB, and a
     * sample is made from the two rows around its moment, each as near to it as it is far from the other. */
    enum { SLICE_FINE = 32 };
    j->fine = j->ways > 80 ? SLICE_FINE : 0;
    const int rows = j->fine ? j->fine + 1 : j->ways, among = j->fine ? j->fine : j->ways;
    double *h = malloc(sizeof(double) * (size_t)rows * (size_t)j->taps);
    j->hq = slices_room(sizeof(int16_t) * (size_t)rows * (size_t)j->taps);
    j->bq = slices_room(sizeof(int16_t) * (size_t)(j->taps + 256));
    if (!h || !j->hq || !j->bq) { free(h); return false; }
    double top = 0;
    for (int w = 0; w < rows; w++) {
        double *row = h + (size_t)w * (size_t)j->taps, sum = 0;
        for (int k = 0; k < j->taps; k++) {
            const double d = k - (half - 1) - (double)w / among, x = 2 * M_PI * fc * d;
            row[k] = fabs(d) >= half ? 0 : (fabs(x) < 1e-9 ? 1 : sin(x) / x) * (0.54 + 0.46 * cos(M_PI * d / half));
            sum += row[k];
        }
        for (int k = 0; k < j->taps; k++) { row[k] /= sum; if (fabs(row[k]) > top) top = fabs(row[k]); }
    }
    for (j->shift = 20; j->shift > 8 && top * (double)(1 << j->shift) > 32767; ) j->shift--;
    for (int w = 0; w < rows; w++) {
        const double *row = h + (size_t)w * (size_t)j->taps;
        int16_t *q = j->hq + (size_t)w * (size_t)j->taps;
        int32_t sum = 0;
        int most = 0;
        for (int k = 0; k < j->taps; k++) { q[k] = (int16_t)lrint(row[k] * (double)(1 << j->shift)); sum += q[k]; if (q[k] > q[most]) most = k; }
        q[most] = (int16_t)(q[most] + (1 << j->shift) - sum);
    }
    free(h);
    memset(j->bq, 0, sizeof(int16_t) * (size_t)(j->taps + 256));
#endif
    return true;
}
static void slice_give(slicejob_t *j, const int16_t *pcm, size_t n)
{
    for (int k = 0; k < 2; k++) {
        const int16_t *x = pcm;
        size_t left = n;
        while (j->n[k] < j->cap && slices_put(j->s[k], &x, &left, j->out[k] + j->rec[k] * (size_t)j->n[k])) j->n[k]++;
    }
}
static listen_t slice_feed(void *arg, const int16_t *pcm, size_t n)
{
    slicejob_t *j = arg;
    while (n) {
        /* few enough at a time that what the resampler makes of them fits, also from 8 to 8 kHz and a little more */
        const size_t m = n < 256 ? n : 256;
        for (size_t i = 0; i < m; i++) j->mono[i] = j->ch == 2 ? (int16_t)((pcm[2 * i] + pcm[2 * i + 1]) / 2) : pcm[i];
        pcm += m * (size_t)j->ch;
        n -= m;
        const int64_t t0 = esp_timer_get_time();
        const int16_t *x = j->mono;
        size_t got = m;
        if (j->ways) {
#ifdef SLICE_FLOATS
            for (size_t i = 0; i < m; i++) j->buf[j->have + (int)i] = (float)j->mono[i];
            j->have += (int)m;
            int at = 0;
            for (got = 0; at + j->taps <= j->have; ) {
                const float *h = j->h + (size_t)j->acc * (size_t)j->taps;
                const float v = slice_sum(j->buf + at, h, j->taps);
                j->low[got++] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : lrintf(v));
                j->acc += j->step;
                at += j->acc / j->ways;
                j->acc %= j->ways;
            }
            memmove(j->buf, j->buf + at, sizeof(float) * (size_t)(j->have - at));
            j->have -= at;
#else
            memcpy(j->bq + j->have, j->mono, sizeof(int16_t) * m);
            j->have += (int)m;
            int at = 0;
            const int64_t half_up = (int64_t)1 << (j->shift - 1);
            for (got = 0; at + j->taps <= j->have; ) {
                int64_t sum;
                if (!j->fine) sum = slices_dot(j->hq + (size_t)j->acc * (size_t)j->taps, j->bq + at, j->taps);
                else {
                    const uint32_t where = (uint32_t)j->acc * (uint32_t)j->fine * 32768u / (uint32_t)j->ways;       /* 15 bits behind the row */
                    const int16_t *row = j->hq + (size_t)(where >> 15) * (size_t)j->taps;
                    const int64_t a = slices_dot(row, j->bq + at, j->taps), b = slices_dot(row + j->taps, j->bq + at, j->taps);
                    sum = a + (((b - a) * (int64_t)(where & 32767)) >> 15);
                }
                const int64_t v = (sum + half_up) >> j->shift;
                j->low[got++] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
                j->acc += j->step;
                at += j->acc / j->ways;
                j->acc %= j->ways;
            }
            memmove(j->bq, j->bq + at, sizeof(int16_t) * (size_t)(j->have - at));
            j->have -= at;
#endif
            x = j->low;
        } else if (j->rs) { got = rs_process(j->rs, j->mono, m, j->low, 1024); x = j->low; }
        const int64_t t1 = esp_timer_get_time();
        slice_give(j, x, got);
        s_slices_us[1] += (uint64_t)(t1 - t0);
        s_slices_us[2] += (uint64_t)(esp_timer_get_time() - t1);
    }
    return j->n[0] < j->cap ? LS_MORE : LS_ENOUGH;
}
rn_result_t render_slices(const char *in, uint8_t *narrow, uint8_t *wide, int cap, int *n, rn_tick_t tick, void *ctx)
{
    slicejob_t *j = calloc(1, sizeof *j);
    listenjob_t *l = calloc(1, sizeof *l);
    *n = 0;
    if (!j || !l) { free(j); free(l); return RN_ERR_MEM; }
    j->out[0] = narrow; j->out[1] = wide; j->cap = cap;
    l->begin = slice_begin;
    l->feed = slice_feed;
    l->low = true;                                           /* the slices are of 8 kHz, in one channel */
    l->arg = j;
    const int64_t t0 = esp_timer_get_time();
    const rn_result_t rc = listen_to(in, l, tick, ctx);
    s_slices_us[0] += (uint64_t)(esp_timer_get_time() - t0);
    if (rc == RN_OK || rc == RN_ERR_READ) {
        for (int k = 0; k < 2; k++) while (j->s[k] && j->n[k] < cap && slices_end(j->s[k], j->out[k] + j->rec[k] * (size_t)j->n[k])) j->n[k]++;
        *n = j->n[0] < j->n[1] ? j->n[0] : j->n[1];
    }
    for (int k = 0; k < 2; k++) slices_destroy(j->s[k]);
    if (j->rs) rs_destroy(j->rs);
    free(j->h);
    free(j->buf);
    free(j->hq);
    free(j->bq);
    free(l);
    free(j);
    return rc;
}
#endif

typedef struct { songparts_t *s; uint64_t left; } soundjob_t;
static bool sound_begin(void *arg, uint32_t rate, int ch)
{
    soundjob_t *j = arg;
    j->left = (uint64_t)rate * SOUND_LONG;
    return (j->s = songparts_create(rate, ch)) != NULL && songparts_spectra(j->s);
}
static listen_t sound_feed(void *arg, const int16_t *pcm, size_t n)
{
    soundjob_t *j = arg;
    if (n > j->left) n = (size_t)j->left;
    j->left -= n;
    return !songparts_feed(j->s, pcm, n) ? LS_NO_MEM : j->left ? LS_MORE : LS_ENOUGH;
}
rn_result_t render_sound(const char *in, songparts_t **out, rn_tick_t tick, void *ctx)
{
    soundjob_t j = { 0 };
    listenjob_t *l = calloc(1, sizeof *l);
    *out = NULL;
    if (!l) return RN_ERR_MEM;
    l->begin = sound_begin;
    l->feed = sound_feed;
    l->arg = &j;
    const rn_result_t rc = listen_to(in, l, tick, ctx);
    if (rc == RN_OK) *out = j.s;
    else songparts_destroy(j.s);
    free(l);
    return rc;
}
