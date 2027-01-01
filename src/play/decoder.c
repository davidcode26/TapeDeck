#include "play/decoder.h"
#include "play/aac_room.h"
#include "decoder/impl/esp_aac_dec.h"
#include "decoder/impl/esp_opus_dec.h"
#include "decoder/impl/esp_mp3_dec.h"
#include "decoder/impl/esp_alac_dec.h"
#include "decoder/impl/esp_vorbis_dec.h"
#include "wma/wma.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include <math.h>
#include <string.h>

static const char *TAG = "decoder";

/* On the chip, MP3 by a decoder whose source is here (minimp3, in the public domain), not the chip maker's, which comes as a
 * library: it takes a sixth less time, and whoever only listens can have the low notes alone, which takes a third less again
 * (play/mp3_low.h). On an emulated chip both gave the same sound from the same sample on, to 4 of 32768, also after a jump and
 * around a spoilt frame. What it needs while it works on a frame lies behind it, not on a stack.
 * The apps play MP3 with what the system has (mac/codecs.c, android/codecs.c), and go through songs with this one: for slices it takes
 * half the time of Apple's with all after it, and it begins where Android and the boards do, 12 ms before Apple's. */
#if defined(ESP_PLATFORM) && !defined(TD_APP)
#define OWN_MP3(d) ((void)(d), true)
#define MINIMP3_NO_SIMD
#else
#define OWN_MP3(d) ((d)->low || (d)->rush)
#endif
/* the chip maker's library has functions of these names too */
#define mp3dec_init         td_mp3dec_init
#define mp3dec_decode_frame td_mp3dec_decode_frame
#define mp3dec_f32_to_s16   td_mp3dec_f32_to_s16
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_ONLY_MP3
#define MINIMP3_SCRATCH(dec) ((mp3dec_scratch_t *)(void *)((dec) + 1))
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "play/minimp3.h"
#include "play/mp3_low.h"
#pragma GCC diagnostic pop
/* 23 KB that every frame goes all over: inside the chip while enough stays free there after it, 24 KB for the song that is
 * played and 60 KB for one that is only listened to; outside it (PSRAM) otherwise, where it shares a cache of 64 KB with all else */
static void *mp3_open(bool low)
{
    const size_t bytes = sizeof(mp3dec_t) + sizeof(mp3dec_scratch_t);
    mp3dec_t *m = !low && heap_caps_get_free_size(MALLOC_CAP_INTERNAL) >= bytes + 24 * 1024 ? heap_caps_calloc(1, bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) : NULL;
    if (!m) m = heap_caps_calloc(1, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (m) mp3dec_init(m);
    return m;
}
/* frames, 0 if the frame gave none yet (its sound begins in the one before), -1 if it is none */
static int mp3_run(decoder_t *d, const uint8_t *data, size_t len, uint8_t *ch)
{
    mp3dec_frame_info_t info;
    const int n = d->low ? mp3low_frame(d->h, data, (int)len, d->pcm, &info) : mp3dec_decode_frame(d->h, data, (int)len, d->pcm, &info);
    if (!info.frame_bytes) return -1;
    *ch = d->low ? 1 : (uint8_t)info.channels;
    return n;
}

#define PKT_MAX 4096                        /* one stream's packet: no more than 1275 a frame, seldom 200 */

void decoder_close(decoder_t *d)
{
    if (d->h) {
        if (d->fmt == MF_M4A) esp_aac_dec_close(d->h);
        else if (d->fmt == MF_OPUS) esp_opus_dec_close(d->h);
        else if (d->fmt == MF_MP3) { if (d->open_mp3) heap_caps_free(d->h); else esp_mp3_dec_close(d->h); }
        else if (d->fmt == MF_ALAC) esp_alac_dec_close(d->h);
        else if (d->fmt == MF_VORBIS) esp_vorbis_dec_close(d->h);
        else if (d->fmt == MF_WMA) wma_close(d->h);
    }
    pconv_free(d->conv);
    d->conv = NULL;
    for (int i = 1; i < d->streams; i++) if (d->more[i]) esp_opus_dec_close(d->more[i]);
    memset(d->more, 0, sizeof d->more);
    d->streams = 0;
    d->stems = false;
    d->h = NULL;
    d->fmt = MF_UNKNOWN;
}

void decoder_free(decoder_t *d)
{
    decoder_close(d);
    heap_caps_free(d->pcm);
    heap_caps_free(d->mix);
    heap_caps_free(d->pkt);
    memset(d, 0, sizeof *d);
}

static bool opus_open(uint8_t ch, void **h)
{
    esp_opus_dec_cfg_t c = ESP_OPUS_DEC_CONFIG_DEFAULT();
    c.sample_rate = 48000;
    c.channel = ch;
    c.frame_duration = ESP_OPUS_DEC_FRAME_DURATION_INVALID;       /* any packet length */
    c.self_delimited = false;
    c.enable_plc = false;
    if (esp_opus_dec_open(&c, sizeof c, h) == ESP_AUDIO_ERR_OK) return true;
    *h = NULL;
    return false;
}

#ifdef __ANDROID__
void and_aac_rush(void);                                    /* android/codecs.c: the next one that this thread opens */
#endif
static bool aac_open(decoder_t *d)
{
    esp_aac_dec_cfg_t c = ESP_AAC_DEC_CONFIG_DEFAULT();
    c.sample_rate = d->in_rate;
    c.aac_plus_enable = d->in_rate <= 24000;                      /* the upper half may be hidden in it; nothing says so */
    c.channel = d->ch;
    c.bits_per_sample = 16;
    c.no_adts_header = true;
    d->room = 1;
#ifdef __ANDROID__
    if (d->rush) and_aac_rush();
#endif
    if (esp_aac_dec_open(&c, sizeof c, &d->h) != ESP_AUDIO_ERR_OK) return false;
    return true;
}

static uint32_t key_of(const media_info_t *mi)
{
    uint32_t k = 2166136261u;
    if (mi->fmt == MF_ALAC) for (size_t i = 0; i < sizeof mi->alac; i++) k = (k ^ mi->alac[i]) * 16777619u;
    if (mi->fmt == MF_VORBIS) for (int p = 0; p < 2; p++) for (uint32_t i = 0; i < mi->vorbis_len[p]; i++) k = (k ^ mi->vorbis[p][i]) * 16777619u;
    if (mi->fmt == MF_WMA) for (int i = 0; i < mi->wma_len; i++) k = (k ^ mi->wma[i]) * 16777619u;
    return k;
}

bool decoder_open(decoder_t *d, const media_info_t *mi)
{
    const uint32_t key = key_of(mi);
    uint32_t rate = mi->fmt == MF_OPUS ? 48000 : mi->sample_rate;
    if (!media_playable(mi)) { if (mi->locked) ESP_LOGE(TAG, "copy protected"); else ESP_LOGE(TAG, "%u channels: can't decode those", mi->channels); return false; }
    if (d->fmt == mi->fmt && d->key == key && d->in_rate == rate && d->ch == mi->channels && d->streams == mi->streams && d->coupled == mi->coupled && d->stems == mi->stems &&
        (!d->streams || !memcmp(d->map, mi->stream_map, mi->stems ? 4 : d->ch))) {
        if (d->fmt != MF_M4A) decoder_reset(d);
        return true;
    }
    decoder_close(d);
    if (!d->pcm) {
        d->cap = 6 * 1024 * 4;
        if (!(d->pcm = heap_caps_malloc(d->cap, MALLOC_CAP_SPIRAM))) return false;
    }
    d->rate = d->in_rate = rate;
    d->ch = mi->channels;
    d->key = key;
    bool ok = true;
    if (mi->fmt == MF_M4A) {
        ok = aac_open(d);
    } else if (mi->fmt == MF_MP3) {
        d->open_mp3 = OWN_MP3(d);
        if (d->open_mp3) ok = (d->h = mp3_open(d->low)) != NULL;
        else ok = esp_mp3_dec_open(NULL, 0, &d->h) == ESP_AUDIO_ERR_OK;
    } else if (mi->fmt == MF_ALAC) {
        d->file_rate = mi->file_rate;
        d->bits = mi->bits == 20 ? 24 : mi->bits;
        uint8_t told[sizeof mi->alac];
        memcpy(told, mi->alac, sizeof told);
        esp_alac_dec_cfg_t c = { .codec_spec_info = told, .spec_info_len = sizeof told };
        ok = esp_alac_dec_open(&c, sizeof c, &d->h) == ESP_AUDIO_ERR_OK;
    } else if (mi->fmt == MF_VORBIS) {
        esp_vorbis_dec_cfg_t c = { .info_header = (uint8_t *)(uintptr_t)mi->vorbis[0], .info_size = mi->vorbis_len[0],
                                   .setup_header = (uint8_t *)(uintptr_t)mi->vorbis[1], .setup_size = mi->vorbis_len[1] };
        ok = mi->vorbis[0] && esp_vorbis_dec_open(&c, sizeof c, &d->h) == ESP_AUDIO_ERR_OK;
    } else if (mi->fmt == MF_WMA) {
        ok = (d->h = wma_open(mi->wma, mi->wma_len)) != NULL;
    } else if (mi->fmt == MF_OPUS) {
        d->coupled = mi->coupled;
        ok = opus_open(!mi->streams ? mi->channels : mi->coupled ? 2 : 1, &d->h);
        if (ok && mi->streams) {
            d->fmt = MF_OPUS;                                     /* so that closing knows what they are */
            d->streams = mi->streams;
            d->stems = mi->stems;
            memcpy(d->map, mi->stream_map, sizeof d->map);
            if (!d->pkt) d->pkt = heap_caps_malloc(PKT_MAX, MALLOC_CAP_SPIRAM);
            ok = d->pkt != NULL;
            for (int i = 1; ok && i < d->streams; i++) ok = opus_open(i < d->coupled ? 2 : 1, &d->more[i]);
            if (!ok) { decoder_close(d); ESP_LOGE(TAG, "no memory for %u streams", mi->streams); return false; }
        }
    }                                                             /* WAV, FLAC, soundscapes: the reader has done it */
    if (d->low && ok && mi->fmt == MF_MP3) { d->rate = rate / (uint32_t)mp3low_every((int)rate); d->ch = 1; }
    else d->low = false;
    if (!ok) { d->h = NULL; ESP_LOGE(TAG, "can't decode format %d", mi->fmt); return false; }
    d->fmt = mi->fmt;
    return true;
}

void decoder_reset(decoder_t *d)
{
    d->hushed = d->hush;
    if (d->fmt == MF_OPUS) {
        esp_opus_dec_reset(d->h);
        for (int i = 1; i < d->streams; i++) esp_opus_dec_reset(d->more[i]);
    }
    else if (d->fmt == MF_MP3 && d->open_mp3) mp3dec_init(d->h);
    else if (d->fmt == MF_MP3) esp_mp3_dec_reset(d->h);
    else if (d->fmt == MF_VORBIS) esp_vorbis_dec_reset(d->h);
    else if (d->fmt == MF_WMA) wma_reset(d->h);
    else if (d->fmt == MF_ALAC) { esp_alac_dec_reset(d->h); if (d->conv) pconv_reset(d->conv); }
    else if (d->fmt == MF_M4A) {
        esp_aac_dec_close(d->h);
        if (!aac_open(d)) { d->h = NULL; d->fmt = MF_UNKNOWN; }
    }
}

/* one packet of one stream into d->pcm; frames, or -1 */
static int opus_one(decoder_t *d, void *h, uint8_t ch, uint8_t *data, size_t len)
{
    for (int guard = 0; guard < 2; guard++) {
        esp_audio_dec_in_raw_t in = { .buffer = data, .len = (uint32_t)len };
        esp_audio_dec_out_frame_t out = { .buffer = (uint8_t *)d->pcm, .len = (uint32_t)d->cap };
        esp_audio_dec_info_t info = { 0 };
        esp_audio_err_t rc = esp_opus_dec_decode(h, &in, &out, &info);
        if (rc == ESP_AUDIO_ERR_OK) return (int)(out.decoded_size / (2u * ch));
        if (rc != ESP_AUDIO_ERR_BUFF_NOT_ENOUGH || out.needed_size <= d->cap) return -1;
        int16_t *nb = heap_caps_realloc(d->pcm, out.needed_size, MALLOC_CAP_SPIRAM);
        if (!nb) return -1;
        d->pcm = nb;
        d->cap = out.needed_size;
    }
    return -1;
}

float stems_hush(int level) { const float l = level <= 0 ? 0 : level >= 100 ? 1 : (float)level / 100; return 1 - l * l; }
void decoder_voice(decoder_t *d, int level) { d->hush = stems_hush(level); }

void stems_mix(const int16_t *music, const int16_t *voice, int stride, size_t frames, uint32_t rate, float hush, float *hushed, int16_t *out)
{
    const float step = 1 / (0.03f * (float)rate);
    float h = *hushed;
    for (; frames; frames--, music += stride, voice += stride, out += 2) {
        if (h != hush) h = h < hush ? (hush - h <= step ? hush : h + step) : h - hush <= step ? hush : h - step;
        const int32_t off[2] = { h == 0 ? 0 : (int32_t)lrintf((float)voice[0] * h), h == 0 ? 0 : (int32_t)lrintf((float)voice[1] * h) };
        for (int c = 0; c < 2; c++) {
            const int32_t v = music[c] + voice[c] - off[c];
            out[c] = v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)v;
        }
    }
    *hushed = h;
}

/* A packet that holds one for every decoder. A stream that fails is silent this once: the others go on. */
static int run_streams(decoder_t *d, const uint8_t *data, size_t len, decoder_out_t give, void *ctx)
{
    const uint8_t ch = d->stems ? 4 : d->ch;
    const size_t frames = opus_packet_samples(data, len), need = frames * ch * sizeof(int16_t);
    if (!frames || frames > 5760) return -1;
    if (need > d->mix_cap) {
        int16_t *nb = heap_caps_realloc(d->mix, need, MALLOC_CAP_SPIRAM);
        if (!nb) return -1;
        d->mix = nb;
        d->mix_cap = need;
    }
    memset(d->mix, 0, need);
    size_t at = 0;
    int good = 0;
    for (int s = 0; s < d->streams; s++) {
        size_t n = opus_stream(data, len, &at, s == d->streams - 1, d->pkt, PKT_MAX);
        if (!n) break;
        const int sc = s < d->coupled ? 2 : 1, first = s < d->coupled ? 2 * s : s + d->coupled;
        int got = opus_one(d, s ? d->more[s] : d->h, (uint8_t)sc, d->pkt, n);
        if (got <= 0) continue;
        if (got > (int)frames) got = (int)frames;
        good++;
        for (int c = 0; c < ch; c++) {
            const int side = d->map[c] - first;
            if (d->map[c] == 255 || side < 0 || side >= sc) continue;
            const int16_t *in = d->pcm + side;
            int16_t *o = d->mix + c;
            for (int i = 0; i < got; i++, in += sc, o += ch) *o = *in;
        }
    }
    if (!good) return -1;
    if (d->stems) stems_mix(d->mix, d->mix + 2, 4, frames, d->rate, d->hush, &d->hushed, d->mix);
    give(ctx, d->mix, frames, d->ch);
    return 0;
}

/* ALAC as deep and as fast as it is in the file, to what the deck works with */
static int give_deep(decoder_t *d, size_t bytes, decoder_out_t give, void *ctx)
{
    const wav_fmt_t f = { .rate = d->file_rate, .channels = d->ch, .bits = d->bits };
    if (!d->conv && !(d->conv = pconv_new(&f, 0, d->ch))) return -1;
    const size_t frames = bytes / wav_frame_bytes(&f), need = (frames + 1) * 2 * d->ch;
    if (need > d->mix_cap) {
        int16_t *nb = heap_caps_realloc(d->mix, need, MALLOC_CAP_SPIRAM);
        if (!nb) return -1;
        d->mix = nb;
        d->mix_cap = need;
    }
    const size_t n = pconv_run(d->conv, d->pcm, frames, d->mix);
    if (n) give(ctx, d->mix, n, d->ch);
    return 0;
}

int decoder_run(decoder_t *d, const uint8_t *data, size_t len, decoder_out_t give, void *ctx)
{
    if (d->fmt == MF_WAV || d->fmt == MF_AIFF || d->fmt == MF_FLAC || d->fmt == MF_SCAPE) {                                       /* PCM already; the buffer may be written to */
        give(ctx, (int16_t *)(uintptr_t)data, len / (2u * d->ch), d->ch);
        return 0;
    }
    if (d->fmt == MF_UNKNOWN) return -1;
    if (d->fmt == MF_WMA) return wma_run(d->h, data, len, give, ctx);
    if (d->streams) return run_streams(d, data, len, give, ctx);
    if (d->fmt == MF_MP3 && d->open_mp3) {
        uint8_t ch = d->ch;
        const int n = mp3_run(d, data, len, &ch);
        if (n > 0) give(ctx, d->pcm, (size_t)n, ch);
        return n < 0 ? -1 : 0;
    }
    esp_audio_dec_in_raw_t in = { .buffer = (uint8_t *)(uintptr_t)data, .len = (uint32_t)len };
    for (int guard = 0; in.len && guard < 4; guard++) {
        esp_audio_dec_out_frame_t out = { .buffer = (uint8_t *)d->pcm, .len = (uint32_t)d->cap };
        esp_audio_dec_info_t info = { 0 };
#if defined(ESP_PLATFORM) && !defined(TD_APP)
        if (d->fmt == MF_M4A) aac_room_begin();
#endif
        esp_audio_err_t rc = d->fmt == MF_M4A ? esp_aac_dec_decode(d->h, &in, &out, &info)
                           : d->fmt == MF_MP3 ? esp_mp3_dec_decode(d->h, &in, &out, &info)
                           : d->fmt == MF_ALAC ? esp_alac_dec_decode(d->h, &in, &out, &info)
                           : d->fmt == MF_VORBIS ? esp_vorbis_dec_decode(d->h, &in, &out, &info)
                                              : esp_opus_dec_decode(d->h, &in, &out, &info);
        if (rc == ESP_AUDIO_ERR_BUFF_NOT_ENOUGH && out.needed_size > d->cap) {
            int16_t *nb = heap_caps_realloc(d->pcm, out.needed_size, MALLOC_CAP_SPIRAM);
            if (!nb) return -1;
            d->pcm = nb;
            d->cap = out.needed_size;
            continue;
        }
        if (rc != ESP_AUDIO_ERR_OK) return -1;
        uint8_t ch = info.channel ? info.channel : d->ch;
#if defined(ESP_PLATFORM) && !defined(TD_APP)
        if (d->fmt == MF_M4A && aac_room_half()) aac_room_fill(d->pcm, out.decoded_size / (2u * ch), ch, &d->room);
#endif
        if (d->fmt == MF_M4A && info.sample_rate) d->rate = info.sample_rate;
        if (d->fmt == MF_ALAC && (d->bits != 16 || d->file_rate != d->rate)) return out.decoded_size ? give_deep(d, out.decoded_size, give, ctx) : 0;
        if (out.decoded_size) give(ctx, d->pcm, out.decoded_size / (2u * ch), ch);
        if (d->fmt != MF_M4A || !in.consumed || in.consumed > in.len) break;              /* the others: one packet per call */
        in.buffer += in.consumed;
        in.len -= in.consumed;
    }
    return 0;
}

int decoder_begin(decoder_t *d, const uint8_t *data, size_t len, decoder_out_t give, void *ctx)
{
    return d->fmt == MF_WMA ? wma_begin(d->h, data, len, give, ctx) : decoder_run(d, data, len, give, ctx);      /* the others' frames are short */
}
bool decoder_more(const decoder_t *d) { return d->fmt == MF_WMA && wma_more(d->h); }
int decoder_next(decoder_t *d, decoder_out_t give, void *ctx) { return wma_next(d->h, give, ctx); }

#ifdef __ANDROID__
bool and_aac_rest(void *h, esp_audio_dec_out_frame_t *out);         /* android/codecs.c */
void decoder_rest(decoder_t *d, decoder_out_t give, void *ctx)
{
    if (d->fmt != MF_M4A) return;
    esp_audio_dec_out_frame_t out = { .buffer = (uint8_t *)d->pcm, .len = (uint32_t)d->cap };
    while (and_aac_rest(d->h, &out)) give(ctx, d->pcm, out.decoded_size / (2u * d->ch), d->ch);
}
#endif
