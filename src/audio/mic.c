#include "audio/mic.h"
#include "audio/deck_sounds.h"
#include "audio/vu.h"
#include "board/board.h"
#include "app/app_events.h"
#include "rec/recorder.h"
#include "esp_codec_dev.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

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
static volatile bool s_run, s_clip;
static bool s_auto = true;
static int  s_level = AUTO_PREAMP;

static void apply(void)
{
    int rc = 0;
    if (s_auto) {
        rc |= esp_codec_dev_write_reg(s_dev, REG_ALC1, ALC1);
        rc |= esp_codec_dev_write_reg(s_dev, REG_ALC3, ALC3);
        rc |= esp_codec_dev_write_reg(s_dev, REG_ALC4, ALC4);
    }
    rc |= esp_codec_dev_write_reg(s_dev, REG_ALC2, s_auto ? ALC2_ON : 0);
    rc |= esp_codec_dev_set_in_gain(s_dev, 3.5f + 3.0f * (float)(s_auto ? AUTO_PREAMP : s_level));
    if (rc) ESP_LOGW(TAG, "could not set the microphone level");
}

void mic_set_level(bool automatic, int level)
{
    s_auto = automatic;
    s_level = level < 0 ? 0 : level >= MIC_LEVELS ? MIC_LEVELS - 1 : level;
    if (s_run) apply();
}

bool mic_clipped(void)
{
    bool c = s_clip;
    s_clip = false;
    return c;
}

static void mic_task(void *arg)
{
    int16_t *buf = arg;
    int bad = 0;
    while (s_run) {
        if (esp_codec_dev_read(s_dev, buf, BYTES) != ESP_CODEC_DEV_OK) {
            if (++bad == 50) {
                td_rec_error_t e = TD_REC_ERR_MIC;
                td_post(TD_EVT_REC_ERROR, &e, sizeof e);
            }
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        bad = 0;
        for (int i = 0; i < FRAMES * 2; i++) if (buf[i] >= 32760 || buf[i] <= -32760) { s_clip = true; break; }
        vu_feed(buf, FRAMES, 2, RATE, 0);
        recorder_push_pcm(buf, FRAMES);     /* ignored unless a tape is running */
    }
    heap_caps_free(buf);
    xSemaphoreGive(s_done);
    vTaskDelete(NULL);
}

esp_err_t mic_start(void)
{
    if (s_run) return ESP_OK;
    if (!s_done && !(s_done = xSemaphoreCreateBinary())) return ESP_ERR_NO_MEM;
    if (!deck_sounds_hold(true)) return ESP_FAIL;
    int16_t *buf = NULL;
    s_dev = board_codec();
    esp_codec_dev_sample_info_t fs = { .bits_per_sample = 16, .channel = 2, .sample_rate = RATE };
    if (!s_dev || esp_codec_dev_open(s_dev, &fs) != ESP_CODEC_DEV_OK) goto fail;
    board_amp_off();                        /* opening the codec switched it on: it would hiss at the mics */
    apply();
    vu_reset();
    s_clip = false;
    buf = heap_caps_malloc(BYTES, MALLOC_CAP_SPIRAM);
    if (!buf) goto fail;
    s_run = true;
    if (xTaskCreatePinnedToCore(mic_task, "mic", 4096, buf, 15, NULL, 0) == pdPASS) return ESP_OK;
    s_run = false;
fail:
    ESP_LOGE(TAG, "microphones unavailable");
    heap_caps_free(buf);
    if (s_dev) esp_codec_dev_close(s_dev);
    deck_sounds_hold(false);
    return ESP_FAIL;
}

void mic_stop(void)
{
    if (!s_run) return;
    s_run = false;
    xSemaphoreTake(s_done, portMAX_DELAY);  /* reads time out by themselves, so this always comes */
    esp_codec_dev_close(s_dev);
    vu_reset();
    deck_sounds_hold(false);
}
