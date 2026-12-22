#include "play/decoder.h"
#include "decoder/impl/esp_aac_dec.h"
#include "decoder/impl/esp_opus_dec.h"
#include "decoder/impl/esp_mp3_dec.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

static const char *TAG = "decoder";

void decoder_close(decoder_t *d)
{
    if (d->h) {
        if (d->fmt == MF_M4A) esp_aac_dec_close(d->h);
        else if (d->fmt == MF_OPUS) esp_opus_dec_close(d->h);
        else if (d->fmt == MF_MP3) esp_mp3_dec_close(d->h);
    }
    d->h = NULL;
    d->fmt = MF_UNKNOWN;
}

static bool aac_open(decoder_t *d)
{
    esp_aac_dec_cfg_t c = ESP_AAC_DEC_CONFIG_DEFAULT();
    c.sample_rate = d->rate;
    c.channel = d->ch;
    c.bits_per_sample = 16;
    c.no_adts_header = true;
    return esp_aac_dec_open(&c, sizeof c, &d->h) == ESP_AUDIO_ERR_OK;
}

bool decoder_open(decoder_t *d, const media_info_t *mi)
{
    uint32_t rate = mi->fmt == MF_OPUS ? 48000 : mi->sample_rate;
    if (d->fmt == mi->fmt && d->rate == rate && d->ch == mi->channels) {
        if (d->fmt != MF_M4A) decoder_reset(d);
        return true;
    }
    decoder_close(d);
    if (!d->pcm) {
        d->cap = 6 * 1024 * 4;
        if (!(d->pcm = heap_caps_malloc(d->cap, MALLOC_CAP_SPIRAM))) return false;
    }
    d->rate = rate;
    d->ch = mi->channels;
    bool ok = true;
    if (mi->fmt == MF_M4A) {
        ok = aac_open(d);
    } else if (mi->fmt == MF_MP3) {
        ok = esp_mp3_dec_open(NULL, 0, &d->h) == ESP_AUDIO_ERR_OK;
    } else if (mi->fmt == MF_OPUS) {
        esp_opus_dec_cfg_t c = ESP_OPUS_DEC_CONFIG_DEFAULT();
        c.sample_rate = 48000;
        c.channel = mi->channels;
        c.frame_duration = ESP_OPUS_DEC_FRAME_DURATION_INVALID;   /* any packet length */
        c.self_delimited = false;
        c.enable_plc = false;
        ok = esp_opus_dec_open(&c, sizeof c, &d->h) == ESP_AUDIO_ERR_OK;
    }                                                             /* WAV: nothing to do */
    if (!ok) { d->h = NULL; ESP_LOGE(TAG, "can't decode format %d", mi->fmt); return false; }
    d->fmt = mi->fmt;
    return true;
}

void decoder_reset(decoder_t *d)
{
    if (d->fmt == MF_OPUS) esp_opus_dec_reset(d->h);
    else if (d->fmt == MF_MP3) esp_mp3_dec_reset(d->h);
    else if (d->fmt == MF_M4A) {
        esp_aac_dec_close(d->h);
        if (!aac_open(d)) { d->h = NULL; d->fmt = MF_UNKNOWN; }
    }
}

int decoder_run(decoder_t *d, const uint8_t *data, size_t len, decoder_out_t give, void *ctx)
{
    if (d->fmt == MF_WAV) {                                       /* PCM already; the buffer may be written to */
        give(ctx, (int16_t *)(uintptr_t)data, len / (2u * d->ch), d->ch);
        return 0;
    }
    if (d->fmt == MF_UNKNOWN) return -1;
    esp_audio_dec_in_raw_t in = { .buffer = (uint8_t *)(uintptr_t)data, .len = (uint32_t)len };
    for (int guard = 0; in.len && guard < 4; guard++) {
        esp_audio_dec_out_frame_t out = { .buffer = (uint8_t *)d->pcm, .len = (uint32_t)d->cap };
        esp_audio_dec_info_t info = { 0 };
        esp_audio_err_t rc = d->fmt == MF_M4A ? esp_aac_dec_decode(d->h, &in, &out, &info)
                           : d->fmt == MF_MP3 ? esp_mp3_dec_decode(d->h, &in, &out, &info)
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
        if (out.decoded_size) give(ctx, d->pcm, out.decoded_size / (2u * ch), ch);
        if (d->fmt != MF_M4A || !in.consumed) break;              /* Opus, MP3: one packet per call */
        in.buffer += in.consumed;
        in.len -= in.consumed;
    }
    return 0;
}
