#include "esp_log.h"
#include "audio/vu.h"
#include "esp_log.h"
#include "decoder/impl/esp_aac_dec.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include <math.h>
#include <pthread.h>
#include <string.h>

#define BLOCK_MS 20
#define RING     64                 /* 1.28 s of blocks: covers the player's lead + speaker latency */

typedef struct { int64_t due_ms; uint16_t pk; } blk_t;

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static blk_t    s_ring[RING];
static unsigned s_head, s_tail;      /* push at head, pop at tail */
static uint16_t s_acc;
static uint32_t s_acc_n, s_acc_need;

/* side decoder for AAC that is passed through untouched. The recorder's, the monitor's or the player's: whose turn changes with a button */
static pthread_mutex_t s_dec_lock = PTHREAD_MUTEX_INITIALIZER;
static void    *s_dec;
static uint32_t s_dec_rate;
static uint8_t  s_dec_ch;
static int16_t *s_pcm;
static uint32_t s_pcm_cap;

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

void vu_feed(const int16_t *pcm, size_t frames, uint8_t ch, uint32_t rate, uint32_t heard_in_ms)
{
    if (!pcm || !frames || !rate || !ch) return;
    s_acc_need = rate * BLOCK_MS / 1000;
    for (size_t i = 0; i < frames; i++) {
        for (int k = 0; k < ch; k++) {
            int v = pcm[i * ch + k];
            uint16_t a = (uint16_t)(v < 0 ? (v == -32768 ? 32767 : -v) : v);
            if (a > s_acc) s_acc = a;
        }
        if (++s_acc_n >= s_acc_need) {
            /* the block ends (frames - i) samples from the end of what we were given */
            int64_t due = now_ms() + heard_in_ms - (int64_t)((frames - i) * 1000 / rate);
            portENTER_CRITICAL(&s_mux);
            if (s_head - s_tail >= RING) s_tail++;               /* full: drop the oldest */
            s_ring[s_head++ % RING] = (blk_t){ due, s_acc };
            portEXIT_CRITICAL(&s_mux);
            s_acc = 0;
            s_acc_n = 0;
        }
    }
}

static void feed_aac(const uint8_t *au, size_t len, uint32_t rate, uint8_t ch, uint32_t heard_in_ms,
                     void (*to)(const int16_t *pcm, size_t frames, uint8_t ch, uint32_t rate))
{
    if (s_dec && (s_dec_rate != rate || s_dec_ch != ch)) { esp_aac_dec_close(s_dec); s_dec = NULL; }
    if (!s_dec) {
        esp_aac_dec_cfg_t c = ESP_AAC_DEC_CONFIG_DEFAULT();
        c.sample_rate = rate;
        c.channel = ch ? ch : 2;
        c.bits_per_sample = 16;
        c.no_adts_header = true;
        const esp_audio_err_t rc = esp_aac_dec_open(&c, sizeof c, &s_dec);
        if (rc != ESP_AUDIO_ERR_OK) {             /* said, and not at every packet: without it the meters stand still and nothing is heard */
            static uint32_t n;
            if (n++ % 500 == 0) ESP_LOGW("vu", "the AAC decoder for the meters and the speaker didn't open (%d), %u times", (int)rc, (unsigned)n);
            s_dec = NULL;
            return;
        }
        s_dec_rate = rate;
        s_dec_ch = ch;
    }
    if (!s_pcm) {
        s_pcm_cap = 2048 * 2 * 2 * 2;
        s_pcm = heap_caps_malloc(s_pcm_cap, MALLOC_CAP_SPIRAM);
        if (!s_pcm) return;
    }
    esp_audio_dec_in_raw_t in = { .buffer = (uint8_t *)au, .len = (uint32_t)len };
    esp_audio_dec_out_frame_t out = { .buffer = (uint8_t *)s_pcm, .len = s_pcm_cap };
    esp_audio_dec_info_t info = { 0 };
    const esp_audio_err_t rc = esp_aac_dec_decode(s_dec, &in, &out, &info);
    if (rc != ESP_AUDIO_ERR_OK || !out.decoded_size) {
        static uint32_t n;
        if (n++ % 500 == 0) ESP_LOGW("vu", "a packet of %u bytes of AAC gave no sound (%d, %u bytes out), %u times", (unsigned)len, (int)rc, (unsigned)out.decoded_size, (unsigned)n);
        return;
    }
    uint8_t c = info.channel ? info.channel : (ch ? ch : 2);
    const size_t frames = out.decoded_size / (2u * c);
    if (info.sample_rate) rate = info.sample_rate;
    vu_feed(s_pcm, frames, c, rate, heard_in_ms);
    if (to) to(s_pcm, frames, c, rate);
}

void vu_feed_aac(const uint8_t *au, size_t len, uint32_t rate, uint8_t ch, uint32_t heard_in_ms,
                 void (*to)(const int16_t *pcm, size_t frames, uint8_t ch, uint32_t rate))
{
    if (!au || !len) return;
    pthread_mutex_lock(&s_dec_lock);
    feed_aac(au, len, rate, ch, heard_in_ms, to);
    pthread_mutex_unlock(&s_dec_lock);
}

void vu_reset(void)
{
    portENTER_CRITICAL(&s_mux);
    s_tail = s_head;
    portEXIT_CRITICAL(&s_mux);
    s_acc = 0;
    s_acc_n = 0;
}

void vu_sooner(uint32_t ms)
{
    portENTER_CRITICAL(&s_mux);
    for (unsigned i = s_tail; i != s_head; i++) s_ring[i % RING].due_ms -= ms;
    portEXIT_CRITICAL(&s_mux);
}

static int16_t to_db10(uint16_t pk)
{
    if (pk < 33) return -600;                                    /* below −60 dBFS */
    return (int16_t)lroundf(200.0f * log10f((float)pk / 32767.0f));
}

bool vu_take(int16_t *db10)
{
    int64_t t = now_ms();
    uint16_t pk = 0;
    bool any = false;
    portENTER_CRITICAL(&s_mux);
    while (s_tail != s_head && s_ring[s_tail % RING].due_ms <= t) {
        blk_t *b = &s_ring[s_tail++ % RING];
        if (b->pk > pk) pk = b->pk;
        any = true;
    }
    portEXIT_CRITICAL(&s_mux);
    if (!any) return false;
    *db10 = to_db10(pk);
    return true;
}
