#include "audio/hfp_pcm.h"
#include "audio/usb_pcm.h"
#include "decoder/impl/esp_sbc_dec.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/stream_buffer.h"
#include <string.h>

static const char *TAG = "hfp_pcm";

#define MSBC_LEN  57                        /* a frame: 7.5 ms, 120 samples */
#define MSBC_PCM  240
#define ITEM_MAX  255
#define QUEUE     8192                      /* over 250 ms of either */

struct hp {
    StreamBufferHandle_t q;                 /* items: bad, length, bytes; each sent whole */
    _Atomic unsigned calls;                /* counts hp_begin, so the reader starts afresh */
    _Atomic bool wide;
    unsigned seen;
    void  *dec;
    up_t  *up;
    bool   automatic;
    int    level;
    _Alignas(4) uint8_t in[640 + ITEM_MAX];             /* 16-bit mono at the call's rate; a block is 640 or 320 bytes */
    size_t in_n;
    int16_t fifo[2 * UP_MAX_OUT * 2];
    size_t fifo_n;
};

hp_t *hp_create(void)
{
    hp_t *h = heap_caps_calloc(1, sizeof *h, MALLOC_CAP_SPIRAM);
    if (!h) return NULL;
    h->automatic = true;
    h->q = xStreamBufferCreateWithCaps(QUEUE, 1, MALLOC_CAP_SPIRAM);
    if (!h->q) { heap_caps_free(h); return NULL; }
    return h;
}

void hp_destroy(hp_t *h)
{
    if (!h) return;
    if (h->dec) esp_sbc_dec_close(h->dec);
    up_destroy(h->up);
    vStreamBufferDeleteWithCaps(h->q);
    heap_caps_free(h);
}

void hp_begin(hp_t *h, bool wide) { h->wide = wide; h->calls++; }

void hp_put(hp_t *h, const uint8_t *data, size_t len, bool bad)
{
    uint8_t item[2 + ITEM_MAX];
    if (len > ITEM_MAX) len = ITEM_MAX;
    item[0] = bad;
    item[1] = (uint8_t)len;
    memcpy(item + 2, data, len);
    if (xStreamBufferSpacesAvailable(h->q) >= len + 2) xStreamBufferSend(h->q, item, len + 2, 0);
}

void hp_set_level(hp_t *h, bool automatic, int level)
{
    h->automatic = automatic;
    h->level = level;
    if (h->up) up_set_level(h->up, automatic, level);
}

static bool start(hp_t *h)
{
    if (h->dec) { esp_sbc_dec_close(h->dec); h->dec = NULL; }
    up_destroy(h->up);
    h->in_n = h->fifo_n = 0;
    h->up = up_create(1, 2, h->wide ? 16000 : 8000);
    if (h->up) up_set_level(h->up, h->automatic, h->level);
    esp_sbc_dec_cfg_t c = { .sbc_mode = ESP_SBC_MODE_MSBC, .ch_num = 1, .enable_plc = true };
    if (h->wide && esp_sbc_dec_open(&c, sizeof c, &h->dec) != ESP_AUDIO_ERR_OK) { h->dec = NULL; ESP_LOGE(TAG, "no mSBC decoder"); }
    return h->up && (h->dec || !h->wide);
}

/* one packet to samples at h->in + h->in_n; lost ones are filled in, so the recording keeps its time */
static void decode(hp_t *h, uint8_t *d, size_t len, bool bad)
{
    uint8_t *out = h->in + h->in_n;
    if (!h->wide) {
        len &= ~(size_t)1;
        if (bad) memset(out, 0, len); else memcpy(out, d, len);
        h->in_n += len;
        return;
    }
    size_t at = 0;                          /* the frame starts with 0xAD, after what's left of its header */
    while (at < 3 && at < len && d[at] != 0xAD) at++;
    if (at + MSBC_LEN > len || d[at] != 0xAD) bad = true;
    esp_audio_dec_in_raw_t in = { .buffer = d + (bad ? 0 : at), .len = MSBC_LEN,
                                  .frame_recover = bad ? ESP_AUDIO_DEC_RECOVERY_PLC : ESP_AUDIO_DEC_RECOVERY_NONE };
    esp_audio_dec_out_frame_t pcm = { .buffer = out, .len = MSBC_PCM };
    esp_audio_dec_info_t info;
    if (esp_sbc_dec_decode(h->dec, &in, &pcm, &info) != ESP_AUDIO_ERR_OK || pcm.decoded_size != MSBC_PCM) memset(out, 0, MSBC_PCM);
    h->in_n += MSBC_PCM;
}

esp_err_t hp_read(hp_t *h, int16_t *out, size_t frames, bool *clipped)
{
    if (h->seen != h->calls) { h->seen = h->calls; xStreamBufferReset(h->q); if (!start(h)) return ESP_ERR_NO_MEM; }
    if (!h->up || (h->wide && !h->dec) || frames > UP_MAX_OUT) return ESP_ERR_INVALID_STATE;
    const size_t need = up_in_bytes(h->up);
    while (h->fifo_n < frames) {
        if (h->in_n >= need) {
            h->fifo_n += up_process(h->up, h->in, h->fifo + 2 * h->fifo_n, clipped);
            memmove(h->in, h->in + need, h->in_n -= need);
            continue;
        }
        uint8_t head[2], d[ITEM_MAX];
        if (xStreamBufferReceive(h->q, head, 2, pdMS_TO_TICKS(100)) != 2) return ESP_FAIL;
        if (head[1] && xStreamBufferReceive(h->q, d, head[1], 0) != head[1]) return ESP_FAIL;
        decode(h, d, head[1], head[0]);
    }
    memcpy(out, h->fifo, frames * 4);
    h->fifo_n -= frames;
    memmove(h->fifo, h->fifo + 2 * frames, h->fifo_n * 4);
    return ESP_OK;
}
