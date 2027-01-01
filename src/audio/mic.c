#include "audio/mic.h"
#include "soundkit/denoise.h"
#include "audio/usb_mic.h"
#include "bt/bt_mic.h"
#include "audio/vu.h"
#include "audio/monitor.h"
#include "audiofiles/pcm_conv.h"
#include "board/board.h"
#include "app/app_events.h"
#include "rec/recorder.h"
#include "esp_codec_dev.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>

static const char *TAG = "mic";

#define RATE   48000                        /* what Opus wants: no resampling */
#define FRAMES 960                          /* 20 ms */
#define BYTES  (FRAMES * 2 * (int)sizeof(int16_t))

/* ES8389 automatic level control, from the datasheet (rev 5.0, p. 24-25). The codec driver
 * doesn't touch these. A step of 0.125 dB per 512 samples is about 12 dB a second: quick enough
 * to catch a loud passage, slow enough not to pump. */
#define REG_ALC1   0x29                     /* 7:4 step every 2^(n+1) samples, 3:0 window of 2^(n+1) samples */
#define REG_ALC2   0x2B                     /* 7:6 on for both channels, 5:0 most gain it may add, dB + 31 */
#define REG_ALC3   0x2C                     /* 7:5 automute window (default 6), 4:0 target level */
#define REG_ALC4   0x2D                     /* 7:5 noise gate (0 = lowest), 4:0 most the level may reach */
#define ALC1       (8 << 4 | 10)
#define ALC2_ON    (3 << 6 | (31 + 24))     /* up to +24 dB */
#define ALC3       (6 << 5 | 15)            /* aim for -12 dB */
#define ALC4       (24)                     /* stay under -4 dB */
#define AUTO_PREAMP 5                       /* 18.5 dB: leaves loud sounds room before the converter */

static esp_codec_dev_handle_t s_dev;
static SemaphoreHandle_t s_done;
static _Atomic bool s_run, s_clip;
static _Atomic bool s_voice;
static mic_src_t s_src;                         /* which one, from mic_start to mic_stop */
static bool s_auto = true;
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;      /* starting and stopping: audio/ear has a task of its own */
static _Atomic mic_tap_t s_tap;
static int  s_level = AUTO_PREAMP;
static wav_fmt_t s_raw;                         /* .rate 0: not raw */

static void apply(void)
{
    if (s_src == MIC_USB) { usb_mic_set_level(s_auto, s_level); return; }
    if (s_src == MIC_HEADSET) { bt_mic_set_level(s_auto, s_level); return; }
    int rc = 0;
    const bool automatic = s_auto || s_tap;
#ifdef TAPEDECK_BOARD_COREBOARD1
    /* An ES8311: it has none of the ES8389's level control, and at those addresses the filter of its own microphone path */
    rc |= esp_codec_dev_set_in_gain(s_dev, 3.5f + 3.0f * (float)(automatic ? AUTO_PREAMP : s_level));
    if (rc) ESP_LOGW(TAG, "could not set the microphone level");
    return;
#endif
    if (automatic) {
        rc |= esp_codec_dev_write_reg(s_dev, REG_ALC1, ALC1);
        rc |= esp_codec_dev_write_reg(s_dev, REG_ALC3, ALC3);
        rc |= esp_codec_dev_write_reg(s_dev, REG_ALC4, ALC4);
    }
    rc |= esp_codec_dev_write_reg(s_dev, REG_ALC2, automatic ? ALC2_ON : 0);
    rc |= esp_codec_dev_set_in_gain(s_dev, 3.5f + 3.0f * (float)(automatic ? AUTO_PREAMP : s_level));
    if (rc) ESP_LOGW(TAG, "could not set the microphone level");
}

void mic_set_level(bool automatic, int level)
{
    s_auto = automatic;
    s_level = level < 0 ? 0 : level >= MIC_LEVELS ? MIC_LEVELS - 1 : level;
    if (s_run && !s_tap) apply();
}

void mic_set_voice(bool on) { s_voice = on; }
wav_fmt_t mic_raw_format(void) { return s_raw; }

/* The meter for any number of channels: the loudest of them */
static void raw_levels(const uint8_t *b, int16_t *out)
{
    const size_t bytes = s_raw.bits / 8, each = s_raw.channels * pconv_div(&s_raw), n = s_raw.rate / 100 / pconv_div(&s_raw);
    for (size_t i = 0; i < n; i++) {
        int16_t pk = 0;
        for (size_t k = 0; k < each; k++, b += bytes) {
            int16_t v = (int16_t)(b[bytes - 2] | b[bytes - 1] << 8);          /* the top 16 bits will do */
            if (abs(v) > abs(pk)) pk = v;
            if (v == 32767 || v == -32768) s_clip = true;
        }
        out[i] = pk;
    }
    vu_feed(out, n, 1, s_raw.rate / pconv_div(&s_raw), 0);
}

bool mic_clipped(void)
{
    return atomic_exchange(&s_clip, false);
}

static void mic_task(void *arg)
{
    int16_t *buf = arg;
    const size_t raw = s_raw.rate / 100 * wav_frame_bytes(&s_raw);
    int bad = 0;
    dn_t *dn = NULL;                        /* kept running while waiting to be started: it knows the room by then */
    int16_t voice[FRAMES / 3];
    while (s_run) {
        bool clip = false;
        esp_err_t e = raw ? usb_mic_read_raw(buf) : s_src == MIC_USB ? usb_mic_read(buf, FRAMES, &clip) : s_src == MIC_HEADSET ? bt_mic_read(buf, FRAMES, &clip)
                    : esp_codec_dev_read(s_dev, buf, BYTES) == ESP_CODEC_DEV_OK ? ESP_OK : ESP_FAIL;
        if (e == ESP_ERR_NOT_FINISHED) continue;            /* a headset still connecting */
        if (e != ESP_OK) {
            if (++bad == 50 && !s_tap) {
                td_rec_error_t err = TD_REC_ERR_MIC;
                td_post(TD_EVT_REC_ERROR, &err, sizeof err);
            }
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        bad = 0;
        const mic_tap_t tap = s_tap;
        if (tap) { tap(buf, FRAMES); continue; }
        if (raw) {
            raw_levels((const uint8_t *)buf, (int16_t *)(void *)((uint8_t *)buf + ((raw + 3) & ~(size_t)3)));
            recorder_push_raw(buf, raw);
            monitor_feed_raw(buf, s_raw.rate / 100, &s_raw);
            continue;
        }
        if (clip) s_clip = true;
        if (s_src == MIC_BOARD) for (int i = 0; i < FRAMES * 2; i++) if (buf[i] >= 32760 || buf[i] <= -32760) { s_clip = true; break; }
        vu_feed(buf, FRAMES, 2, RATE, 0);
        if (s_voice && !dn && !(dn = dn_create())) { ESP_LOGE(TAG, "no memory for noise reduction"); s_voice = false; }
        if (!s_voice && dn) { dn_destroy(dn); dn = NULL; }
        /* ignored unless a tape is running, and then the format is the one it was started with */
        if (dn) recorder_push_pcm(voice, dn_process(dn, buf, FRAMES, voice), 1);
        else recorder_push_pcm(buf, FRAMES, 2);
        monitor_feed(buf, FRAMES, 2, RATE);     /* before the noise reduction: that takes its time */
    }
    dn_destroy(dn);
    heap_caps_free(buf);
    xSemaphoreGive(s_done);
    vTaskDelete(NULL);
}

static esp_err_t begin(mic_src_t src, uint32_t raw_max_rate, mic_tap_t tap)      /* s_lock held */
{
    s_tap = tap;
    s_src = src;
    s_raw = (wav_fmt_t){ 0 };
    if (!s_done && !(s_done = xSemaphoreCreateBinary())) return ESP_ERR_NO_MEM;
    int16_t *buf = NULL;
    if (src == MIC_USB && raw_max_rate) {
        if (usb_mic_start_raw(raw_max_rate, &s_raw) != ESP_OK) goto fail;
    } else if (src != MIC_BOARD) {
        apply();
        if ((src == MIC_USB ? usb_mic_start() : bt_mic_start()) != ESP_OK) goto fail;
    } else {
        s_dev = board_codec();
        esp_codec_dev_sample_info_t fs = { .bits_per_sample = 16, .channel = 2, .sample_rate = RATE };
        if (!s_dev || esp_codec_dev_open(s_dev, &fs) != ESP_CODEC_DEV_OK) goto fail;
        board_amp_off();                    /* opening the codec switched it on: it would hiss at the mics */
        apply();
    }
    if (!tap) vu_reset();
    s_clip = false;
    /* raw: 10 ms as it comes, and behind it the same for the meters */
    buf = heap_caps_malloc(BYTES + s_raw.rate / 100 * wav_frame_bytes(&s_raw), MALLOC_CAP_SPIRAM);
    if (!buf) goto fail;
    s_run = true;
    if (xTaskCreatePinnedToCore(mic_task, "mic", 6144, buf, 15, NULL, 0) == pdPASS) return ESP_OK;
    s_run = false;
fail:
    ESP_LOGE(TAG, "microphones unavailable");
    heap_caps_free(buf);
    if (src == MIC_USB) usb_mic_stop();
    else if (src == MIC_HEADSET) bt_mic_stop();
    else if (s_dev) esp_codec_dev_close(s_dev);
    return ESP_FAIL;
}

static void end(void)                        /* s_lock held */
{
    if (!s_run) return;
    s_run = false;
    xSemaphoreTake(s_done, portMAX_DELAY);  /* reads time out by themselves, so this always comes */
    if (s_src == MIC_USB) usb_mic_stop();
    else if (s_src == MIC_HEADSET) bt_mic_stop();
    else esp_codec_dev_close(s_dev);
    if (!s_tap) vu_reset();
    s_tap = NULL;
}

esp_err_t mic_start(mic_src_t src, uint32_t raw_max_rate)
{
    pthread_mutex_lock(&s_lock);
    if (s_tap) end();
    const esp_err_t e = s_run ? ESP_OK : begin(src, raw_max_rate, NULL);
    pthread_mutex_unlock(&s_lock);
    return e;
}

void mic_stop(void)
{
    pthread_mutex_lock(&s_lock);
    if (!s_tap) end();
    pthread_mutex_unlock(&s_lock);
}

esp_err_t mic_ear(mic_tap_t tap)
{
    esp_err_t e = ESP_OK;
    pthread_mutex_lock(&s_lock);
    if (!tap) { if (s_tap) end(); }
    else if (s_run || (e = begin(MIC_BOARD, 0, tap)) != ESP_OK) { if (!s_run) s_tap = NULL; e = ESP_FAIL; }
    pthread_mutex_unlock(&s_lock);
    return e;
}
bool mic_ear_on(void) { return s_tap != NULL; }
#if defined(ESP_PLATFORM) && !defined(__ANDROID__)
uint32_t mic_late_ms(void) { return 10; }   /* read as it comes, 20 ms at once: half of that */
#else
uint32_t mac_in_late_ms(void);
uint32_t mic_late_ms(void) { return mac_in_late_ms() + 10; }
#endif
