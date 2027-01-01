/* Espressif's codec library for Android, the part that Apple's codecs do in the other apps (mac/codecs.c): MP3 with the decoder the boards have,
 * AAC with Android's own. Apple Lossless: alac.c. */
#include "chip.h"
#include "decoder/impl/esp_aac_dec.h"
#include "decoder/impl/esp_mp3_dec.h"
#include "encoder/impl/esp_aac_enc.h"
#include <media/NdkMediaCodec.h>
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_ONLY_MP3
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#include "play/minimp3.h"
#pragma clang diagnostic pop

/* ---- MP3 ---- */
esp_audio_err_t esp_mp3_dec_open(void *c, uint32_t n, void **h) { (void)c; (void)n; mp3dec_t *m = calloc(1, sizeof *m); mp3dec_init(m); *h = m; return ESP_AUDIO_ERR_OK; }
esp_audio_err_t esp_mp3_dec_decode(void *h, esp_audio_dec_in_raw_t *in, esp_audio_dec_out_frame_t *out, esp_audio_dec_info_t *info)
{
    in->consumed = in->len;
    out->decoded_size = 0;
    if (out->len < MINIMP3_MAX_SAMPLES_PER_FRAME * 2) { out->needed_size = MINIMP3_MAX_SAMPLES_PER_FRAME * 2; return ESP_AUDIO_ERR_BUFF_NOT_ENOUGH; }
    mp3dec_frame_info_t i;
    const int n = mp3dec_decode_frame(h, in->buffer, (int)in->len, (int16_t *)out->buffer, &i);
    if (!i.frame_bytes) return ESP_AUDIO_ERR_FAIL;
    out->decoded_size = (uint32_t)(n * 2 * i.channels);       /* 0: it begins in the frame before, which wasn't there */
    info->sample_rate = i.hz;
    info->channel = (uint8_t)i.channels;
    info->bits_per_sample = 16;
    return ESP_AUDIO_ERR_OK;
}
esp_audio_err_t esp_mp3_dec_reset(void *h) { mp3dec_init(h); return ESP_AUDIO_ERR_OK; }
esp_audio_err_t esp_mp3_dec_close(void *h) { free(h); return ESP_AUDIO_ERR_OK; }

/* ---- AAC ---- Android's decoder works beside us: a packet goes in, and what comes of it is waited for, so that each call gives its own sound.
 * If it holds packets back it is told once by the wait that brings nothing; from then on so many less are waited for. */
typedef struct {
    AMediaCodec *c;
    uint32_t rate;
    uint8_t ch;
    int in, out, back;                                  /* packets, and how many it holds back */
    bool ending, over;                                  /* it was told that nothing more comes; it has given all */
} aac_t;
esp_audio_err_t esp_aac_dec_close(void *h)
{
    aac_t *a = h;
    if (!a) return ESP_AUDIO_ERR_OK;
    if (a->c) { AMediaCodec_stop(a->c); AMediaCodec_delete(a->c); }
    free(a);
    return ESP_AUDIO_ERR_OK;
}
esp_audio_err_t esp_aac_dec_open(void *cfg, uint32_t sz, void **h)
{
    (void)sz;
    static const uint32_t rates[] = { 96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000 };
    const esp_aac_dec_cfg_t *c = cfg;
    const uint32_t rate = (uint32_t)c->sample_rate, ch = c->channel;
    unsigned i = 0, j = 0;
    while (i < 11 && rates[i] != rate) i++;
    while (j < 11 && rates[j] != 2 * rate) j++;
    uint8_t asc[4] = { (uint8_t)(2 << 3 | i >> 1), (uint8_t)(i << 7 | ch << 3) };
    size_t n = 2;
    if (c->aac_plus_enable) {                           /* as mac/codecs.c has it: the upper half may be hidden in it, and in one channel both sides */
        const uint32_t v = (ch == 1 ? 29u : 5u) << 27 | i << 23 | ch << 19 | j << 15 | 2u << 10;
        for (int k = 0; k < 4; k++) asc[k] = (uint8_t)(v >> (24 - 8 * k));
        n = 4;
    }
    aac_t *a = calloc(1, sizeof *a);
    a->back = 2;                                        /* Android's own holds two back; another that holds more costs a wait of 0.1 s for each */
    a->rate = c->aac_plus_enable ? 2 * rate : rate;
    a->ch = c->aac_plus_enable ? 2 : (uint8_t)ch;
    a->c = AMediaCodec_createDecoderByType("audio/mp4a-latm");
    AMediaFormat *f = AMediaFormat_new();
    AMediaFormat_setString(f, AMEDIAFORMAT_KEY_MIME, "audio/mp4a-latm");
    AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_SAMPLE_RATE, (int32_t)rate);
    AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_CHANNEL_COUNT, (int32_t)ch);
    AMediaFormat_setBuffer(f, "csd-0", asc, n);
    AMediaFormat_setInt32(f, "aac-target-ref-level", -1);      /* as loud as it is */
    AMediaFormat_setInt32(f, "aac-drc-boost-level", 0);
    AMediaFormat_setInt32(f, "aac-drc-cut-level", 0);
    const bool ok = a->c && AMediaCodec_configure(a->c, f, NULL, NULL, 0) == AMEDIA_OK && AMediaCodec_start(a->c) == AMEDIA_OK;
    AMediaFormat_delete(f);
    if (!ok) { chip_log('W', "codecs", "no AAC decoder for %u Hz, %u channels", (unsigned)rate, (unsigned)ch); esp_aac_dec_close(a); *h = NULL; return ESP_AUDIO_ERR_NOT_SUPPORT; }
    *h = a;
    return ESP_AUDIO_ERR_OK;
}
/* The next piece of sound, if it is due. It works along with what goes in, but holds one or two packets back */
static bool take(aac_t *a, esp_audio_dec_out_frame_t *out)
{
    for (;;) {
        AMediaCodecBufferInfo b;
        size_t cap;
        const bool wait = a->ending || a->in - a->out > a->back;
        const ssize_t o = AMediaCodec_dequeueOutputBuffer(a->c, &b, wait ? 100000 : 0);
        if (o == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) {
            AMediaFormat *f = AMediaCodec_getOutputFormat(a->c);
            int32_t v;
            if (AMediaFormat_getInt32(f, AMEDIAFORMAT_KEY_SAMPLE_RATE, &v) && v > 0) a->rate = (uint32_t)v;
            if (AMediaFormat_getInt32(f, AMEDIAFORMAT_KEY_CHANNEL_COUNT, &v) && v > 0) a->ch = (uint8_t)v;
            AMediaFormat_delete(f);
            continue;
        }
        if (o == AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED) continue;
        if (o < 0) { if (wait) a->back = a->in - a->out; return false; }
        const uint8_t *pcm = AMediaCodec_getOutputBuffer(a->c, (size_t)o, &cap);
        size_t k = (size_t)b.size;
        if (k > out->len - out->decoded_size) k = out->len - out->decoded_size;
        if (pcm && k) memcpy(out->buffer + out->decoded_size, pcm + b.offset, k);
        out->decoded_size += (uint32_t)k;
        AMediaCodec_releaseOutputBuffer(a->c, (size_t)o, false);
        if (b.size) a->out++;
        return !(b.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM);
    }
}
/* After the file's last packet: what is held back, a piece at a time */
bool and_aac_rest(void *h, esp_audio_dec_out_frame_t *out);
bool and_aac_rest(void *h, esp_audio_dec_out_frame_t *out)
{
    aac_t *a = h;
    out->decoded_size = 0;
    if (!a->in || a->over) return false;
    if (!a->ending) {
        const ssize_t i = AMediaCodec_dequeueInputBuffer(a->c, 200000);
        if (i < 0 || AMediaCodec_queueInputBuffer(a->c, (size_t)i, 0, 0, 0, AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) != AMEDIA_OK) return false;
        a->ending = true;
    }
    if (!take(a, out)) {                                /* the next song may go on with this decoder (decoder_open) */
        a->over = true;
        a->ending = false;
        AMediaCodec_flush(a->c);
    }
    return out->decoded_size > 0;
}
esp_audio_err_t esp_aac_dec_decode(void *h, esp_audio_dec_in_raw_t *in, esp_audio_dec_out_frame_t *out, esp_audio_dec_info_t *info)
{
    aac_t *a = h;
    in->consumed = in->len;
    if (a->over) { a->over = false; a->in = a->out = 0; }
    out->decoded_size = 0;
    const ssize_t i = AMediaCodec_dequeueInputBuffer(a->c, 200000);
    if (i < 0) return ESP_AUDIO_ERR_FAIL;
    size_t cap = 0;
    uint8_t *to = AMediaCodec_getInputBuffer(a->c, (size_t)i, &cap);
    const size_t n = to && in->len <= cap ? in->len : 0;
    if (n) memcpy(to, in->buffer, n);
    if (AMediaCodec_queueInputBuffer(a->c, (size_t)i, 0, n, (uint64_t)a->in * 1024 * 1000000 / a->rate, 0) != AMEDIA_OK) return ESP_AUDIO_ERR_FAIL;
    a->in++;
    while (take(a, out)) ;
    info->sample_rate = (int)a->rate;
    info->channel = a->ch;
    info->bits_per_sample = 16;
    return ESP_AUDIO_ERR_OK;
}

/* Only recordings are written as AAC, which this app doesn't make */
esp_audio_err_t esp_aac_enc_open(void *c, uint32_t n, void **h) { (void)c; (void)n; *h = NULL; return ESP_AUDIO_ERR_NOT_SUPPORT; }
esp_audio_err_t esp_aac_enc_process(void *h, esp_audio_enc_in_frame_t *i, esp_audio_enc_out_frame_t *o) { (void)h; (void)i; (void)o; return ESP_AUDIO_ERR_NOT_SUPPORT; }
esp_audio_err_t esp_aac_enc_get_frame_size(void *h, int *in, int *out) { (void)h; *in = *out = 0; return ESP_AUDIO_ERR_NOT_SUPPORT; }
void esp_aac_enc_close(void *h) { (void)h; }
