#include "audio/monitor.h"
#include "audio/spk_out.h"
#include "audio/usb_spk.h"
#include "audio/vu.h"
#include "audiofiles/chan_mix.h"
#include "soundkit/drift.h"
#include "audiofiles/pcm_conv.h"
#include "soundkit/resample.h"
#include "decoder/impl/esp_sbc_dec.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/ringbuf.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "monitor";

#define STEP(rate)  ((rate) / 100)          /* 10 ms */
#define PHONE_MS    200
#define MIC_MS      40                      /* they come in blocks of up to 20 */
#define USB_LEAD_US 30000                   /* kept in the USB speaker's queue */
#define PHONE_BYTES (64 * 1024)             /* 1.5 s of what a phone sends at most */
#define PHONE_STEP  4                       /* packets, some 90 ms: decoded at most for each 10 ms that are written */
#define SBC         (1u << 31)
#define STACK       (12 * 1024)             /* the decoders'; in PSRAM */

static SemaphoreHandle_t s_lock, s_done;    /* s_lock: what the feeding side uses */
static _Atomic monitor_t s_on;
static _Atomic bool s_run;
static _Atomic bool s_mic;
static drift_t *s_q;
static RingbufHandle_t s_phone;             /* packets: a word with the rate, from bit 24 the channels, and SBC; then the AAC or SBC */
static void *s_sbc;                         /* the monitor task's own: its decoder, and what comes out of it */
static int16_t *s_sbc_pcm;
static size_t s_sbc_n;

/* under s_lock */
static uint32_t s_out_rate;                 /* 0: nothing is wanted yet */
static uint32_t s_in_rate;
static cm_t *s_cm;
static uint8_t s_ch;
static rs_t *s_rs;
static pconv_t *s_pc;
static wav_fmt_t s_pc_fmt;
static int16_t *s_a, *s_b, *s_c;            /* 16 bit as it came, stereo, at the speaker's rate */
static size_t s_a_n, s_b_n, s_c_n;

static bool room(int16_t **p, size_t *have, size_t n)
{
    if (*have >= n) return true;
    int16_t *q = heap_caps_realloc(*p, n * sizeof **p, MALLOC_CAP_SPIRAM);
    if (!q) return false;
    *p = q;
    *have = n;
    return true;
}

static void feed(const int16_t *pcm, size_t n, uint8_t ch, uint32_t rate)      /* lock held */
{
    if (!s_out_rate || !n || !ch || ch > CM_MAX) return;
    if (ch != s_ch) {
        cm_map_t in, out;
        cm_unplaced(&in, ch);
        cm_default(&out, 2);
        cm_setup(s_cm, &in, &out, rate);
        s_ch = ch;
    }
    if (ch != 2) {
        if (!room(&s_b, &s_b_n, n * 2)) return;
        cm_run(s_cm, pcm, n, s_b);
        pcm = s_b;
    }
    if (rate != s_in_rate) {
        rs_destroy(s_rs);
        s_rs = rate == s_out_rate ? NULL : rs_create_rate(2, rate, s_out_rate);
        if (!s_rs && rate != s_out_rate) ESP_LOGW(TAG, "can't play %lu Hz", (unsigned long)rate);
        s_in_rate = rate;
    }
    if (s_rs) {
        const size_t most = rs_max_out_of(s_rs, n);
        if (!room(&s_c, &s_c_n, most * 2)) return;
        n = rs_process(s_rs, pcm, n, s_c, most);
        pcm = s_c;
    } else if (rate != s_out_rate) return;
    drift_push(s_q, pcm, n);
}

void monitor_feed(const int16_t *pcm, size_t frames, uint8_t ch, uint32_t rate)
{
    if (!s_on) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    feed(pcm, frames, ch, rate);
    xSemaphoreGive(s_lock);
}

void monitor_feed_raw(const void *samples, size_t frames, const wav_fmt_t *f)
{
    if (!s_on) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_out_rate) {
        if (!s_pc || s_pc_fmt.rate != f->rate || s_pc_fmt.channels != f->channels || s_pc_fmt.bits != f->bits) {
            pconv_free(s_pc);
            s_pc = pconv_new(f, 0, f->channels);
            s_pc_fmt = *f;
        }
        if (s_pc && room(&s_a, &s_a_n, (frames / pconv_div(f) + 1) * f->channels))
            feed(s_a, pconv_run(s_pc, samples, frames, s_a), (uint8_t)f->channels, pconv_rate(s_pc));
    }
    xSemaphoreGive(s_lock);
}

bool monitor_feed_phone(bool sbc, const uint8_t *data, size_t len, uint8_t ch, uint32_t rate)
{
    if (!s_on || s_mic || !s_phone) return false;
    const uint32_t head = rate | (uint32_t)ch << 24 | (sbc ? SBC : 0);
    void *slot;
    if (xRingbufferSendAcquire(s_phone, &slot, sizeof head + len, 0) == pdTRUE) {        /* full: the speaker is stuck, and this isn't heard */
        memcpy(slot, &head, sizeof head);
        memcpy((uint8_t *)slot + sizeof head, data, len);
        xRingbufferSendComplete(s_phone, slot);
    }
    return true;
}

static void sbc_close(void) { if (s_sbc) esp_sbc_dec_close(s_sbc); s_sbc = NULL; }

/* the recorder has a decoder of its own for the file: it may be a while behind this one */
static void sbc(uint8_t *data, size_t len, uint32_t rate)
{
    if (!s_sbc) {
        esp_sbc_dec_cfg_t c = ESP_SBC_DEC_CONFIG_DEFAULT();
        c.sbc_mode = ESP_SBC_MODE_STD;
        c.ch_num = 2;                       /* mono sources come out duplicated */
        if (esp_sbc_dec_open(&c, sizeof c, &s_sbc) != ESP_AUDIO_ERR_OK) { s_sbc = NULL; return; }
    }
    if (!room(&s_sbc_pcm, &s_sbc_n, 4096)) return;
    esp_audio_dec_in_raw_t in = { .buffer = data, .len = (uint32_t)len };
    while (in.len) {
        esp_audio_dec_out_frame_t out = { .buffer = (uint8_t *)s_sbc_pcm, .len = (uint32_t)(s_sbc_n * sizeof *s_sbc_pcm) };
        esp_audio_dec_info_t info = { 0 };
        const esp_audio_err_t rc = esp_sbc_dec_decode(s_sbc, &in, &out, &info);
        if (rc == ESP_AUDIO_ERR_BUFF_NOT_ENOUGH && out.needed_size > out.len) {
            if (!room(&s_sbc_pcm, &s_sbc_n, out.needed_size / sizeof *s_sbc_pcm + 1)) return;
            continue;
        }
        if (rc != ESP_AUDIO_ERR_OK) return;
        if (out.decoded_size && info.channel) {
            const size_t n = out.decoded_size / (sizeof *s_sbc_pcm * info.channel);
            vu_feed(s_sbc_pcm, n, info.channel, info.sample_rate ? info.sample_rate : rate, 0);
            monitor_feed(s_sbc_pcm, n, info.channel, info.sample_rate ? info.sample_rate : rate);
        }
        if (!in.consumed || in.consumed > in.len) return;
        in.buffer += in.consumed;
        in.len -= in.consumed;
    }
}

static void decode(int most)                /* what has come, for the meters and, once the speaker runs, for that */
{
    size_t n;
    for (uint8_t *it; most-- > 0 && (it = xRingbufferReceive(s_phone, &n, 0)); vRingbufferReturnItem(s_phone, it)) {
        uint32_t head;
        memcpy(&head, it, sizeof head);
        if (head & SBC) sbc(it + sizeof head, n - sizeof head, head & 0xffffff);
        else vu_feed_aac(it + sizeof head, n - sizeof head, head & 0xffffff, (uint8_t)(head >> 24), 0, monitor_feed);
    }
}

static void begin(uint32_t rate)            /* the speaker runs: from now on it is fed */
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    drift_reset(s_q, rate / 1000 * (s_mic ? MIC_MS : PHONE_MS));
    s_out_rate = rate;
    s_in_rate = 0;
    rs_destroy(s_rs);
    s_rs = NULL;
    s_ch = 0;
    if (s_pc) pconv_reset(s_pc);
    xSemaphoreGive(s_lock);
}

static void end(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_out_rate = 0;
    xSemaphoreGive(s_lock);
}

static void mon_task(void *arg)
{
    const monitor_t to = (monitor_t)(intptr_t)arg;
    cm_t *cm = NULL;
    int16_t *st = malloc(STEP(48000) * 2 * sizeof *st), *hi = NULL, *out = NULL;
    rs_t *up = NULL;                        /* a speaker over 48 kHz */
    uint32_t base = SPK_RATE;               /* the queue's rate */
    bool on = false;
    while (s_run && st) {
        if (!on) {
            bool ok = to == MON_USB ? usb_spk_start() : spk_out_start();
            base = SPK_RATE;
            if (ok && to == MON_USB) {
                cm_map_t in, m;
                const uint32_t rate = usb_spk_rate();
                for (base = rate; base > 48000;) base /= 2;
                rs_destroy(up);
                up = base < rate ? rs_create_rate(2, base, rate) : NULL;
                free(hi);
                hi = up ? malloc((STEP(rate) + 8) * 2 * sizeof *hi) : NULL;
                usb_spk_map(&m);
                cm_default(&in, 2);
                if (!cm) cm = malloc(sizeof *cm);
                free(out);
                out = malloc((STEP(rate) + 8) * m.n * sizeof *out);
                ok = cm && out && (base == rate || (up && hi));
                if (ok) cm_setup(cm, &in, &m, rate);
            }
            if (!ok) { for (int i = 0; i < 20 && s_run; i++) { decode(PHONE_STEP); vTaskDelay(pdMS_TO_TICKS(10)); } continue; }      /* unplugged, perhaps */
            begin(base);
            on = true;
        }
        decode(PHONE_STEP);
        if (to == MON_USB) {
            if (!usb_spk_running()) { end(); on = false; continue; }
            if (usb_spk_queued_us() > USB_LEAD_US) { vTaskDelay(pdMS_TO_TICKS(2)); continue; }
            size_t n = STEP(base);
            drift_take(s_q, st, n);
            if (up) n = rs_process(up, st, n, hi, STEP(usb_spk_rate()) + 8);
            cm_run(cm, up ? hi : st, n, out);
            on = usb_spk_write(out, n);
        } else {
            drift_take(s_q, st, STEP(SPK_RATE));
            on = spk_out_write(st, STEP(SPK_RATE));      /* waits: the speaker sets the pace */
        }
        if (!on) end();
    }
    end();
    rs_destroy(up);
    free(hi);
    free(st);
    free(out);
    free(cm);
    sbc_close();
    xSemaphoreGive(s_done);
    vTaskDeleteWithCaps(NULL);
}

monitor_t monitor_on(void) { return s_on; }

void monitor_set(monitor_t out, bool mic)
{
    if (out == s_on && (mic == s_mic || out == MON_OFF)) return;
    if (s_on) {
        s_run = false;
        xSemaphoreTake(s_done, portMAX_DELAY);
        if (s_on == MON_USB) usb_spk_select(false); else spk_out_select(false);
        s_on = MON_OFF;
    }
    if (out == MON_OFF) return;
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    if (!s_done) s_done = xSemaphoreCreateBinary();
    if (!s_q) s_q = drift_new();
    if (!s_cm) s_cm = malloc(sizeof *s_cm);
    if (!s_phone) s_phone = xRingbufferCreateWithCaps(PHONE_BYTES, RINGBUF_TYPE_NOSPLIT, MALLOC_CAP_SPIRAM);
    if (!s_lock || !s_done || !s_q || !s_cm || !s_phone) { ESP_LOGE(TAG, "no memory"); return; }
    s_mic = mic;
    size_t sz;
    for (void *it; (it = xRingbufferReceive(s_phone, &sz, 0)); ) vRingbufferReturnItem(s_phone, it);     /* of the time before */
    if (out == MON_USB) usb_spk_select(true); else spk_out_select(true);
    s_run = true;
    s_on = out;
    if (xTaskCreatePinnedToCoreWithCaps(mon_task, "monitor", STACK, (void *)(intptr_t)out, 14, NULL, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS) return;
    s_on = MON_OFF;
    if (out == MON_USB) usb_spk_select(false); else spk_out_select(false);
}
