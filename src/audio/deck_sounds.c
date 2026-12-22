#include "audio/deck_sounds.h"
#include "app/app_state.h"
#include "board/board.h"
#include "esp_codec_dev.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <math.h>

static const char *TAG = "sounds";
#define RATE 16000                       /* works on both boards' codec clocking (no MCLK) */

static esp_codec_dev_handle_t s_spk;
static QueueHandle_t s_q;
static SemaphoreHandle_t s_released;
static _Atomic bool s_held;
static int16_t *s_buf[SND_COUNT];
static size_t   s_len[SND_COUNT];        /* frames, stereo interleaved */

/* small deterministic noise source */
static uint32_t s_rng = 0x1234567u;
static float noise(void) { s_rng = s_rng * 1664525u + 1013904223u; return (float)(int32_t)s_rng / 2147483648.0f; }

static int16_t *alloc(deck_sound_t k, float seconds)
{
    s_len[k] = (size_t)(seconds * RATE);
    s_buf[k] = heap_caps_calloc(s_len[k] * 2, sizeof(int16_t), MALLOC_CAP_SPIRAM);
    return s_buf[k];
}

static void put(int16_t *b, size_t i, float v)
{
    v = v > 1.0f ? 1.0f : v < -1.0f ? -1.0f : v;
    b[2 * i] = b[2 * i + 1] = (int16_t)(v * 30000.0f);
}

/* a low thump (body of the mechanism) plus a short filtered noise burst (the latch) */
static void thump(int16_t *b, size_t n, size_t at, float f0, float body, float latch)
{
    float lp = 0;
    for (size_t i = at; i < n; i++) {
        float t = (float)(i - at) / RATE;
        float f = f0 * (1.0f + 0.6f * expf(-t / 0.01f));                     /* pitch drops as it settles */
        float v = body * sinf(2.0f * (float)M_PI * f * t) * expf(-t / 0.018f);
        lp += 0.35f * (noise() - lp);
        v += latch * lp * expf(-t / 0.004f);
        float o = (float)b[2 * i] / 30000.0f;
        put(b, i, o + v);
    }
}

static void synth(void)
{
    int16_t *b;
    if ((b = alloc(SND_CLUNK, 0.12f))) thump(b, s_len[SND_CLUNK], 0, 95.0f, 0.75f, 0.6f);
    if ((b = alloc(SND_CLICK, 0.03f))) {
        float hp = 0, prev = 0;
        for (size_t i = 0; i < s_len[SND_CLICK]; i++) {
            float t = (float)i / RATE, x = noise();
            hp = 0.7f * (hp + x - prev);                                      /* bright tick */
            prev = x;
            put(b, i, 0.5f * hp * expf(-t / 0.003f));
        }
    }
    if ((b = alloc(SND_WHIRR, 0.45f))) {
        float bp1 = 0, bp2 = 0, n = (float)s_len[SND_WHIRR];
        for (size_t i = 0; i < s_len[SND_WHIRR]; i++) {
            float t = (float)i / RATE;
            float env = fminf(1.0f, (float)i / (0.05f * RATE)) * fminf(1.0f, (n - (float)i) / (0.12f * RATE));
            float speed = 1.0f + 0.5f * t;                                    /* reels spinning up */
            float wob = 1.0f + 0.03f * sinf(2.0f * (float)M_PI * 7.0f * t);
            float tone = 0.25f * sinf(2.0f * (float)M_PI * 170.0f * speed * wob * t) +
                         0.12f * sinf(2.0f * (float)M_PI * 340.0f * speed * wob * t);
            bp1 += 0.15f * (noise() - bp1);                                   /* tape hiss past the heads */
            bp2 += 0.15f * (bp1 - bp2);
            put(b, i, env * (tone + 0.5f * (bp1 - bp2)));
        }
    }
    if ((b = alloc(SND_AUTOSTOP, 0.25f))) {
        thump(b, s_len[SND_AUTOSTOP], 0, 70.0f, 0.9f, 0.4f);
        thump(b, s_len[SND_AUTOSTOP], (size_t)(0.045f * RATE), 120.0f, 0.5f, 0.7f);
    }
}

static void sound_task(void *arg)
{
    (void)arg;
    synth();
    esp_codec_dev_sample_info_t fs = { .bits_per_sample = 16, .channel = 2, .sample_rate = RATE };
    bool open = false, released = false;
    deck_sound_t k;
    for (;;) {
        TickType_t wait = open ? pdMS_TO_TICKS(3000) : portMAX_DELAY;
        if (xQueueReceive(s_q, &k, wait) != pdTRUE) {
            esp_codec_dev_close(s_spk);                                       /* amp off when quiet */
            open = false;
            continue;
        }
        if (k == SND_COUNT) {                                                 /* deck_sounds_hold */
            if (open) { vTaskDelay(pdMS_TO_TICKS(250)); esp_codec_dev_close(s_spk); }   /* let the last sound out */
            open = false;
            released = true;
            xSemaphoreGive(s_released);
            continue;
        }
        if (released && s_held) continue;                                     /* asked for just as the codec was handed over */
        released = false;
        uint8_t lvl = app_settings()->sounds;
        if (!lvl || k >= SND_COUNT || !s_buf[k]) continue;
        if (!open) {
            if (esp_codec_dev_open(s_spk, &fs) != ESP_CODEC_DEV_OK) continue;
            open = true;
        }
        esp_codec_dev_set_out_vol(s_spk, lvl == 1 ? 45 : 70);
        esp_codec_dev_write(s_spk, s_buf[k], (int)(s_len[k] * 2 * sizeof(int16_t)));
    }
}

esp_err_t deck_sounds_init(void)
{
    s_spk = board_codec();
    if (!s_spk) { ESP_LOGW(TAG, "no speaker codec: deck sounds off"); return ESP_FAIL; }
    s_q = xQueueCreate(4, sizeof(deck_sound_t));
    s_released = xSemaphoreCreateBinary();
    if (!s_q || !s_released) { s_q = NULL; return ESP_ERR_NO_MEM; }
    if (xTaskCreatePinnedToCore(sound_task, "sounds", 4096, NULL, 2, NULL, 0) != pdPASS) { s_q = NULL; return ESP_ERR_NO_MEM; }
    return ESP_OK;
}

bool deck_sounds_hold(bool hold)
{
    s_held = hold;
    if (!hold || !s_q) return true;
    const deck_sound_t release = SND_COUNT;
    xSemaphoreTake(s_released, 0);
    if (xQueueSend(s_q, &release, pdMS_TO_TICKS(2000)) == pdTRUE &&
        xSemaphoreTake(s_released, pdMS_TO_TICKS(3000)) == pdTRUE) return true;
    s_held = false;
    return false;
}

void deck_sound(deck_sound_t s)
{
    if (s_q && !s_held && app_settings()->sounds) xQueueSend(s_q, &s, 0);
}
