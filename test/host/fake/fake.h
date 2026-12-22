#pragma once
/* Just enough of ESP-IDF, FreeRTOS and the codec libraries, on pthreads, to run src/rec/recorder.c
 * and src/audio/mic.c on the Mac. "Opus" packets are the number of the frame and its first samples. */
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MALLOC_CAP_SPIRAM 0
#define heap_caps_malloc(n, c) malloc(n)
#define heap_caps_calloc(a, b, c) calloc(a, b)
#define heap_caps_realloc(p, n, c) realloc(p, n)
#define heap_caps_free free
static inline uint32_t esp_random(void) { return (uint32_t)arc4random(); }
#define ESP_LOGI(t, ...) ((void)(t))
#define ESP_LOGD(t, ...) ((void)(t))
#define ESP_LOGW(t, ...) (fprintf(stderr, "W %s: ", t), fprintf(stderr, __VA_ARGS__), fputc('\n', stderr))
#define ESP_LOGE(t, ...) (fprintf(stderr, "E %s: ", t), fprintf(stderr, __VA_ARGS__), fputc('\n', stderr))

typedef int esp_err_t;
enum { ESP_OK = 0, ESP_FAIL = -1, ESP_ERR_NO_MEM = 0x101, ESP_ERR_INVALID_STATE = 0x103 };

typedef unsigned TickType_t;
typedef void *TaskHandle_t;
#define pdMS_TO_TICKS(ms) (ms)
#define portMAX_DELAY 0xffffffffu
#define pdTRUE 1
#define pdPASS 1
#define vTaskDelay(ms) usleep((ms) * 1000)
#define vTaskDelete(t) ((void)0)
typedef struct { void (*fn)(void *); void *arg; } fake_task_t;
static inline void *fake_task(void *p) { fake_task_t t = *(fake_task_t *)p; free(p); t.fn(t.arg); return NULL; }
static inline int xTaskCreatePinnedToCore(void (*fn)(void *), const char *n, int st, void *arg, int pr, TaskHandle_t *h, int core)
{
    (void)n; (void)st; (void)pr; (void)core; (void)h;
    fake_task_t *t = malloc(sizeof *t);
    *t = (fake_task_t){ fn, arg };
    pthread_t id;
    if (pthread_create(&id, NULL, fake_task, t)) return 0;
    return pthread_detach(id) == 0;
}

typedef struct { pthread_mutex_t m; pthread_cond_t c; int n; } *SemaphoreHandle_t;
static inline SemaphoreHandle_t fake_sem(int n)
{
    SemaphoreHandle_t s = calloc(1, sizeof *s);
    pthread_mutex_init(&s->m, NULL); pthread_cond_init(&s->c, NULL); s->n = n;
    return s;
}
#define xSemaphoreCreateMutex() fake_sem(1)
#define xSemaphoreCreateBinary() fake_sem(0)
static inline int xSemaphoreTake(SemaphoreHandle_t s, TickType_t w)
{
    pthread_mutex_lock(&s->m);
    while (!s->n && w) pthread_cond_wait(&s->c, &s->m);
    int ok = s->n > 0; if (ok) s->n--;
    pthread_mutex_unlock(&s->m);
    return ok;
}
static inline void xSemaphoreGive(SemaphoreHandle_t s)
{ pthread_mutex_lock(&s->m); s->n = 1; pthread_cond_signal(&s->c); pthread_mutex_unlock(&s->m); }

typedef struct fake_rb *RingbufHandle_t;
#define RINGBUF_TYPE_NOSPLIT 0
RingbufHandle_t xRingbufferCreateWithCaps(size_t n, int type, int caps);
int    xRingbufferSendAcquire(RingbufHandle_t r, void **p, size_t n, TickType_t w);
int    xRingbufferSendComplete(RingbufHandle_t r, void *p);
void  *xRingbufferReceive(RingbufHandle_t r, size_t *n, TickType_t w);
void   vRingbufferReturnItem(RingbufHandle_t r, void *p);
size_t xRingbufferGetCurFreeSize(RingbufHandle_t r);

typedef int nvs_handle_t;
#define NVS_READWRITE 1
static inline int nvs_open(const char *n, int m, nvs_handle_t *h) { (void)n; (void)m; *h = 1; return 0; }
static inline int nvs_get_u16(nvs_handle_t h, const char *k, uint16_t *v) { (void)h; (void)k; (void)v; return -1; }
static inline int nvs_set_u16(nvs_handle_t h, const char *k, uint16_t v) { (void)h; (void)k; (void)v; return 0; }
#define nvs_commit(h) ((void)(h))
#define nvs_close(h) ((void)(h))

#define ESP_EVENT_DECLARE_BASE(x) extern const char *x
typedef void (*esp_event_handler_t)(void *, const char *, int32_t, void *);

/* esp_audio_codec: the decoders are never reached from the microphones */
typedef int esp_audio_err_t;
enum { ESP_AUDIO_ERR_OK = 0, ESP_AUDIO_ERR_BUFF_NOT_ENOUGH = -3 };
typedef struct { uint8_t *buffer; uint32_t len, consumed; } esp_audio_dec_in_raw_t;
typedef struct { uint8_t *buffer; uint32_t len, needed_size, decoded_size; } esp_audio_dec_out_frame_t;
typedef struct { uint32_t sample_rate; uint8_t channel; } esp_audio_dec_info_t;
typedef struct { uint32_t sample_rate; uint8_t channel, bits_per_sample; bool no_adts_header; } esp_aac_dec_cfg_t;
typedef struct { int sbc_mode, ch_num; } esp_sbc_dec_cfg_t;
#define ESP_AAC_DEC_CONFIG_DEFAULT() { 0 }
#define ESP_SBC_DEC_CONFIG_DEFAULT() { 0 }
#define ESP_SBC_MODE_STD 0
esp_audio_err_t esp_aac_dec_open(void *c, uint32_t n, void **h);
esp_audio_err_t esp_aac_dec_decode(void *h, esp_audio_dec_in_raw_t *i, esp_audio_dec_out_frame_t *o, esp_audio_dec_info_t *f);
esp_audio_err_t esp_aac_dec_close(void *h);
#define esp_sbc_dec_open esp_aac_dec_open
#define esp_sbc_dec_decode esp_aac_dec_decode
#define esp_sbc_dec_close esp_aac_dec_close
typedef struct { int sample_rate, channel, bits_per_sample, bitrate, frame_duration, application_mode, complexity; bool enable_vbr; } esp_opus_enc_config_t;
#define ESP_OPUS_ENC_CONFIG_DEFAULT() { 0 }
#define ESP_OPUS_ENC_FRAME_DURATION_20_MS 20
#define ESP_OPUS_ENC_APPLICATION_AUDIO 1
typedef struct { uint8_t *buffer; uint32_t len; } esp_audio_enc_in_frame_t;
typedef struct { uint8_t *buffer; uint32_t len, encoded_bytes; } esp_audio_enc_out_frame_t;
typedef struct { uint8_t *codec_spec_info; uint32_t spec_info_len; } esp_audio_enc_info_t;
esp_audio_err_t esp_opus_enc_open(void *c, uint32_t n, void **h);
esp_audio_err_t esp_opus_enc_process(void *h, esp_audio_enc_in_frame_t *i, esp_audio_enc_out_frame_t *o);
esp_audio_err_t esp_opus_enc_get_info(void *h, esp_audio_enc_info_t *i);
esp_audio_err_t esp_opus_enc_get_frame_size(void *h, int *in, int *out);
void esp_opus_enc_close(void *h);

/* esp_codec_dev */
typedef void *esp_codec_dev_handle_t;
typedef struct { uint8_t bits_per_sample, channel; uint32_t sample_rate; } esp_codec_dev_sample_info_t;
#define ESP_CODEC_DEV_OK 0
int esp_codec_dev_open(esp_codec_dev_handle_t d, esp_codec_dev_sample_info_t *fs);
int esp_codec_dev_close(esp_codec_dev_handle_t d);
int esp_codec_dev_read(esp_codec_dev_handle_t d, void *p, int n);
int esp_codec_dev_write_reg(esp_codec_dev_handle_t d, int reg, int v);
int esp_codec_dev_set_in_gain(esp_codec_dev_handle_t d, float db);
