#pragma once
/*
 * The parts of ESP-IDF and FreeRTOS that the deck's code uses, for the apps. mac/headers.sh makes a one-line header of
 * each name the code includes ("esp_timer.h", "freertos/task.h", …) that leads here. The codecs' own headers are real.
 */
#include <assert.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <malloc/malloc.h>
#define chip_size_of(p) malloc_size(p)
#else
#include <malloc.h>
#define chip_size_of(p) malloc_usable_size(p)
#endif
#define TD_APP 1                                        /* an app, for the deck's code: with ESP_PLATFORM and without this it is a board */

/* ---- errors, log ---- */
typedef int esp_err_t;
enum { ESP_OK = 0, ESP_FAIL = -1, ESP_ERR_NO_MEM = 0x101, ESP_ERR_INVALID_ARG, ESP_ERR_INVALID_STATE, ESP_ERR_INVALID_SIZE, ESP_ERR_NOT_FOUND, ESP_ERR_NOT_SUPPORTED,
       ESP_ERR_TIMEOUT, ESP_ERR_NOT_FINISHED = 0x10C, ESP_ERR_NVS_NOT_FOUND = 0x1102, ESP_ERR_NVS_INVALID_LENGTH = 0x110C, ESP_ERR_NVS_NO_FREE_PAGES = 0x110D, ESP_ERR_NVS_NEW_VERSION_FOUND = 0x1110 };
const char *esp_err_to_name(esp_err_t e);
#define ESP_ERROR_CHECK(x) do { const esp_err_t e_ = (x); if (e_) { chip_log('E', "chip", "%s: %s", #x, esp_err_to_name(e_)); abort(); } } while (0)
#define ESP_RETURN_ON_ERROR(x, t, ...) do { const esp_err_t e_ = (x); if (e_) { chip_log('E', t, __VA_ARGS__); return e_; } } while (0)
void chip_log(char level, const char *tag, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
#define ESP_LOGE(t, ...) chip_log('E', t, __VA_ARGS__)
#define ESP_LOGW(t, ...) chip_log('W', t, __VA_ARGS__)
#define ESP_LOGI(t, ...) chip_log('I', t, __VA_ARGS__)
#define ESP_LOGD(t, ...) ((void)(t))
#define IRAM_ATTR
#define BIT0 1u
void     esp_restart(void);
uint32_t esp_random(void);
void esp_fill_random(void *p, size_t n);
typedef struct { char version[32], time[16], date[16], idf_ver[32]; } esp_app_desc_t;
const esp_app_desc_t *esp_app_get_description(void);
#ifndef APP_KIND
#define APP_KIND "Mac"
#endif
#define IDF_VER "the " APP_KIND
#define esp_get_idf_version() IDF_VER

/* ---- memory: the Mac has plenty ---- */
enum { MALLOC_CAP_8BIT = 1, MALLOC_CAP_INTERNAL = 2, MALLOC_CAP_SPIRAM = 4, MALLOC_CAP_DMA = 8, MALLOC_CAP_DEFAULT = 16 };
#define heap_caps_malloc(n, c)      malloc(n)
#define heap_caps_aligned_alloc(a, n, c) aligned_alloc(a, ((size_t)(n) + (a) - 1) / (a) * (a))
#define heap_caps_calloc(a, b, c)   ((void)(c), calloc(a, b))
#define heap_caps_malloc_prefer(n, k, ...)    malloc(n)
#define heap_caps_calloc_prefer(a, b, k, ...) calloc(a, b)
static inline void *heap_caps_aligned_calloc(size_t a, size_t n, size_t size, unsigned c)
{
    (void)c;
    const size_t all = (n * size + a - 1) / a * a;
    void *p = aligned_alloc(a, all);
    if (p) memset(p, 0, all);
    return p;
}
#define heap_caps_realloc(p, n, c)  realloc(p, n)
#define heap_caps_free              free
#define heap_caps_get_allocated_size(p) chip_size_of(p)
#define heap_caps_get_free_size(c)          ((size_t)((c) & MALLOC_CAP_INTERNAL ? 256 : 8192) * 1024)
#define heap_caps_get_largest_free_block(c) heap_caps_get_free_size(c)
#define heap_caps_get_minimum_free_size(c)  heap_caps_get_free_size(c)

/* ---- tasks ---- a tick is a millisecond, as in sdkconfig */
typedef uint32_t TickType_t;
typedef int BaseType_t;
typedef struct chip_task *TaskHandle_t;
#define pdMS_TO_TICKS(ms) ((TickType_t)(ms))
#define portMAX_DELAY 0xffffffffu
enum { pdFALSE = 0, pdTRUE = 1, pdFAIL = 0, pdPASS = 1 };
#define portYIELD_FROM_ISR(x) ((void)(x))
BaseType_t xTaskCreatePinnedToCore(void (*fn)(void *), const char *name, uint32_t stack, void *arg, unsigned prio, TaskHandle_t *h, int core);
#define xTaskCreatePinnedToCoreWithCaps(fn, n, st, a, pr, h, core, caps) xTaskCreatePinnedToCore(fn, n, st, a, pr, h, core)
#define vTaskDeleteWithCaps(h) vTaskDelete(h)
void       vTaskDelete(TaskHandle_t t);                 /* NULL only */
void       vTaskDelay(TickType_t t);
TickType_t xTaskGetTickCount(void);
void       xTaskNotifyGive(TaskHandle_t t);
#define vTaskNotifyGiveFromISR(t, hp) ((void)(hp), xTaskNotifyGive(t))
uint32_t   ulTaskNotifyTake(BaseType_t clear, TickType_t w);
typedef pthread_mutex_t portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED PTHREAD_MUTEX_INITIALIZER
#define portENTER_CRITICAL(m) pthread_mutex_lock(m)
#define portEXIT_CRITICAL(m)  pthread_mutex_unlock(m)
#define taskENTER_CRITICAL portENTER_CRITICAL
#define taskEXIT_CRITICAL  portEXIT_CRITICAL
#define configASSERT assert

typedef struct chip_sem *SemaphoreHandle_t;
SemaphoreHandle_t chip_sem(int n);
#define xSemaphoreCreateMutex()          chip_sem(1)
#define xSemaphoreCreateRecursiveMutex() chip_sem(1)
#define xSemaphoreCreateBinary()         chip_sem(0)
BaseType_t xSemaphoreTake(SemaphoreHandle_t s, TickType_t w);
BaseType_t xSemaphoreGive(SemaphoreHandle_t s);
BaseType_t xSemaphoreTakeRecursive(SemaphoreHandle_t s, TickType_t w);
BaseType_t xSemaphoreGiveRecursive(SemaphoreHandle_t s);
void       vSemaphoreDelete(SemaphoreHandle_t s);

typedef struct chip_queue *QueueHandle_t;
QueueHandle_t xQueueCreate(size_t cap, size_t item);
BaseType_t    xQueueSend(QueueHandle_t q, const void *p, TickType_t w);
BaseType_t    xQueueReceive(QueueHandle_t q, void *p, TickType_t w);
#define xQueueCreateWithCaps(cap, item, caps) xQueueCreate(cap, item)
BaseType_t    xQueueReset(QueueHandle_t q);

typedef struct chip_stream *StreamBufferHandle_t;
StreamBufferHandle_t xStreamBufferCreateWithCaps(size_t n, size_t trigger, int caps);
void       vStreamBufferDeleteWithCaps(StreamBufferHandle_t s);
size_t     xStreamBufferSend(StreamBufferHandle_t s, const void *p, size_t n, TickType_t w);
size_t     xStreamBufferReceive(StreamBufferHandle_t s, void *p, size_t n, TickType_t w);
size_t     xStreamBufferSpacesAvailable(StreamBufferHandle_t s);
size_t     xStreamBufferBytesAvailable(StreamBufferHandle_t s);
BaseType_t xStreamBufferReset(StreamBufferHandle_t s);

typedef struct chip_ring *RingbufHandle_t;              /* whole pieces only */
#define RINGBUF_TYPE_NOSPLIT 0
RingbufHandle_t xRingbufferCreateWithCaps(size_t n, int type, int caps);
BaseType_t xRingbufferSendAcquire(RingbufHandle_t r, void **p, size_t n, TickType_t w);
BaseType_t xRingbufferSendComplete(RingbufHandle_t r, void *p);
void      *xRingbufferReceive(RingbufHandle_t r, size_t *n, TickType_t w);
void       vRingbufferReturnItem(RingbufHandle_t r, void *p);
size_t     xRingbufferGetCurFreeSize(RingbufHandle_t r);

typedef uint32_t EventBits_t;
typedef struct chip_flags *EventGroupHandle_t;
EventGroupHandle_t xEventGroupCreate(void);
EventBits_t xEventGroupSetBits(EventGroupHandle_t g, EventBits_t b);
EventBits_t xEventGroupClearBits(EventGroupHandle_t g, EventBits_t b);
EventBits_t xEventGroupGetBits(EventGroupHandle_t g);
EventBits_t xEventGroupWaitBits(EventGroupHandle_t g, EventBits_t b, BaseType_t clear, BaseType_t all, TickType_t w);

/* ---- timers, events, settings ---- */
typedef struct chip_timer *esp_timer_handle_t;
typedef struct { void (*callback)(void *); void *arg; int dispatch_method; const char *name; bool skip_unhandled_events; } esp_timer_create_args_t;
int64_t   esp_timer_get_time(void);
esp_err_t esp_timer_create(const esp_timer_create_args_t *a, esp_timer_handle_t *h);
esp_err_t esp_timer_start_once(esp_timer_handle_t h, uint64_t us);
esp_err_t esp_timer_start_periodic(esp_timer_handle_t h, uint64_t us);
esp_err_t esp_timer_stop(esp_timer_handle_t h);

typedef const char *esp_event_base_t;
#define ESP_EVENT_DECLARE_BASE(x) extern esp_event_base_t const x
#define ESP_EVENT_DEFINE_BASE(x)  esp_event_base_t const x = #x
#define ESP_EVENT_ANY_ID (-1)
typedef void (*esp_event_handler_t)(void *arg, esp_event_base_t base, int32_t id, void *data);
typedef struct chip_loop *esp_event_loop_handle_t;
typedef struct { int32_t queue_size; const char *task_name; unsigned task_priority; uint32_t task_stack_size; int task_core_id; } esp_event_loop_args_t;
esp_err_t esp_event_loop_create(const esp_event_loop_args_t *a, esp_event_loop_handle_t *l);
esp_err_t esp_event_post_to(esp_event_loop_handle_t l, esp_event_base_t b, int32_t id, const void *d, size_t n, TickType_t w);
esp_err_t esp_event_handler_register_with(esp_event_loop_handle_t l, esp_event_base_t b, int32_t id, esp_event_handler_t f, void *arg);
esp_err_t esp_event_loop_create_default(void);
esp_err_t esp_event_handler_register(esp_event_base_t b, int32_t id, esp_event_handler_t f, void *arg);
esp_err_t chip_event_post(esp_event_base_t b, int32_t id, const void *d, size_t n);     /* to the default one */

typedef int nvs_handle_t;
typedef enum { NVS_READONLY, NVS_READWRITE } nvs_open_mode_t;
esp_err_t nvs_flash_init(void);
esp_err_t nvs_flash_erase(void);
esp_err_t nvs_open(const char *ns, nvs_open_mode_t m, nvs_handle_t *h);
#define nvs_close(h) ((void)(h))
#define nvs_commit(h) ((void)(h), ESP_OK)
esp_err_t nvs_get_blob(nvs_handle_t h, const char *k, void *v, size_t *n);
esp_err_t nvs_set_blob(nvs_handle_t h, const char *k, const void *v, size_t n);
esp_err_t nvs_erase_key(nvs_handle_t h, const char *k);
esp_err_t nvs_get_str(nvs_handle_t h, const char *k, char *v, size_t *n);
esp_err_t nvs_set_str(nvs_handle_t h, const char *k, const char *v);
#define NVS_NUMBER(name, type) \
    static inline esp_err_t nvs_get_##name(nvs_handle_t h, const char *k, type *v) { type t; size_t n = sizeof t; const esp_err_t e = nvs_get_blob(h, k, &t, &n); \
        if (!e && n != sizeof t) return ESP_ERR_NVS_NOT_FOUND; if (!e) *v = t; return e; } \
    static inline esp_err_t nvs_set_##name(nvs_handle_t h, const char *k, type v) { return nvs_set_blob(h, k, &v, sizeof v); }
NVS_NUMBER(u8, uint8_t) NVS_NUMBER(i8, int8_t) NVS_NUMBER(u16, uint16_t) NVS_NUMBER(i16, int16_t) NVS_NUMBER(u32, uint32_t) NVS_NUMBER(i32, int32_t) NVS_NUMBER(u64, uint64_t) NVS_NUMBER(i64, int64_t)

/* ---- the clock ---- the deck sets its own and keeps local time in it; the Mac's stays as it is */
time_t chip_time(time_t *out);
int    chip_settimeofday(const struct timeval *tv, const void *tz);
#define time(p) chip_time(p)
#define settimeofday(tv, tz) chip_settimeofday(tv, tz)

/* ---- the network ---- the Mac's, but only while the deck's Wi-Fi is on: net.c */
int chip_socket(int domain, int type, int proto);
#ifndef CHIP_NET
#define socket(d, t, p) chip_socket(d, t, p)
#endif
typedef struct esp_tls esp_tls_t;
typedef struct { esp_err_t (*crt_bundle_attach)(void *); bool is_plain_tcp, non_block; int timeout_ms; } esp_tls_cfg_t;
#define ESP_TLS_ERR_SSL_WANT_READ  (-0x6900)
#define ESP_TLS_ERR_SSL_WANT_WRITE (-0x6880)
esp_err_t  esp_crt_bundle_attach(void *conf);
esp_tls_t *esp_tls_init(void);
int        esp_tls_conn_new_async(const char *host, int n, int port, const esp_tls_cfg_t *c, esp_tls_t *t);
ssize_t    esp_tls_conn_write(esp_tls_t *t, const void *p, size_t n);
ssize_t    esp_tls_conn_read(esp_tls_t *t, void *p, size_t n);
int        esp_tls_conn_destroy(esp_tls_t *t);
ssize_t    esp_tls_get_bytes_avail(esp_tls_t *t);
esp_err_t  esp_tls_get_conn_sockfd(esp_tls_t *t, int *fd);

ESP_EVENT_DECLARE_BASE(WIFI_EVENT);
ESP_EVENT_DECLARE_BASE(IP_EVENT);
enum { WIFI_EVENT_SCAN_DONE = 1, WIFI_EVENT_STA_DISCONNECTED = 5, IP_EVENT_STA_GOT_IP = 0, IP_EVENT_STA_LOST_IP = 1 };
enum { WIFI_REASON_MIC_FAILURE = 14, WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT = 15, WIFI_REASON_ASSOC_LEAVE = 8, WIFI_REASON_NO_AP_FOUND = 201, WIFI_REASON_AUTH_FAIL = 202, WIFI_REASON_HANDSHAKE_TIMEOUT = 204,
       WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY = 210, WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD = 211, WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD = 212 };
typedef enum { WIFI_AUTH_OPEN, WIFI_AUTH_WEP, WIFI_AUTH_WPA_PSK, WIFI_AUTH_WPA2_PSK, WIFI_AUTH_WPA_WPA2_PSK, WIFI_AUTH_WPA3_PSK, WIFI_AUTH_WPA2_WPA3_PSK, WIFI_AUTH_OWE } wifi_auth_mode_t;
typedef struct { uint32_t addr; } esp_ip4_addr_t;
typedef struct { struct { esp_ip4_addr_t ip; } ip_info; } ip_event_got_ip_t;
#define IPSTR "%d.%d.%d.%d"
#define IP2STR(a) (int)((a)->addr & 255), (int)((a)->addr >> 8 & 255), (int)((a)->addr >> 16 & 255), (int)((a)->addr >> 24)
typedef struct { uint32_t status; } wifi_event_sta_scan_done_t;
typedef struct { uint8_t reason; } wifi_event_sta_disconnected_t;
typedef struct { uint8_t ssid[33], primary; int8_t rssi; wifi_auth_mode_t authmode; } wifi_ap_record_t;
typedef struct { int nvs_enable; } wifi_init_config_t;
#define WIFI_INIT_CONFIG_DEFAULT() { 0 }
enum { WIFI_STORAGE_RAM, WIFI_MODE_STA, WIFI_IF_STA, WIFI_ALL_CHANNEL_SCAN, WIFI_CONNECT_AP_BY_SIGNAL, WPA3_SAE_PWE_BOTH };
typedef struct { struct { uint8_t ssid[32], password[64]; int scan_method, sort_method; struct { wifi_auth_mode_t authmode; } threshold; int sae_pwe_h2e; struct { bool capable; } pmf_cfg; bool owe_enabled; int failure_retry_cnt; } sta; } wifi_config_t;
esp_err_t esp_wifi_init(const wifi_init_config_t *c);
esp_err_t esp_wifi_deinit(void);
#define esp_wifi_set_storage(x) ((void)(x), ESP_OK)
#define esp_wifi_set_mode(x)    ((void)(x), ESP_OK)
esp_err_t esp_wifi_start(void);
esp_err_t esp_wifi_stop(void);
esp_err_t esp_wifi_set_config(int itf, wifi_config_t *c);
esp_err_t esp_wifi_connect(void);
esp_err_t esp_wifi_disconnect(void);
esp_err_t esp_wifi_scan_start(const void *cfg, bool block);
esp_err_t esp_wifi_scan_get_ap_records(uint16_t *n, wifi_ap_record_t *r);
#define esp_wifi_clear_ap_list() ((void)0)
#define esp_netif_init() ESP_OK
#define esp_netif_create_default_wifi_sta() true
typedef struct { bool wait_for_sync; } esp_sntp_config_t;
#define ESP_NETIF_SNTP_DEFAULT_CONFIG(server) { true }
esp_err_t esp_netif_sntp_init(const esp_sntp_config_t *c);
#define esp_netif_sntp_deinit() ((void)0)

/* ---- speaker and microphones ---- sound.c */
typedef struct chip_codec *esp_codec_dev_handle_t;
typedef struct { uint8_t bits_per_sample, channel; uint16_t channel_mask; uint32_t sample_rate; int mclk_multiple; } esp_codec_dev_sample_info_t;
#define ESP_CODEC_DEV_OK 0
int esp_codec_dev_open(esp_codec_dev_handle_t d, esp_codec_dev_sample_info_t *fs);
int esp_codec_dev_close(esp_codec_dev_handle_t d);
int esp_codec_dev_write(esp_codec_dev_handle_t d, void *p, int n);
int esp_codec_dev_read(esp_codec_dev_handle_t d, void *p, int n);
int esp_codec_dev_set_out_vol(esp_codec_dev_handle_t d, int v);
int esp_codec_dev_set_in_gain(esp_codec_dev_handle_t d, float db);
#define esp_codec_dev_write_reg(d, reg, v) ((void)(d), (void)(reg), chip_codec_reg(reg, v))
int chip_codec_reg(int reg, int v);

/* ---- pins, sleep ---- the touch line only: board.c */
typedef int gpio_num_t;
typedef enum { GPIO_INTR_LOW_LEVEL = 4, GPIO_INTR_HIGH_LEVEL = 5 } gpio_int_type_t;
int  gpio_get_level(gpio_num_t p);
void gpio_intr_enable(gpio_num_t p);
void gpio_intr_disable(gpio_num_t p);
void gpio_isr_handler_add(gpio_num_t p, void (*f)(void *), void *arg);
void gpio_isr_handler_remove(gpio_num_t p);
#define gpio_set_intr_type(p, t)       ((void)(p), (void)(t))
#define gpio_wakeup_enable(p, t)       ((void)(p), (void)(t))
#define gpio_wakeup_disable(p)         ((void)(p))
#define gpio_install_isr_service(f)    ((void)(f))
#define esp_sleep_enable_gpio_wakeup() ((void)0)
typedef int esp_pm_lock_handle_t;
#define ESP_PM_NO_LIGHT_SLEEP 0
typedef struct { int max_freq_mhz, min_freq_mhz; bool light_sleep_enable; } esp_pm_config_t;
#define esp_pm_configure(c) ((void)(c), ESP_OK)
#define esp_pm_lock_create(t, a, n, h) (*(h) = 1, ESP_OK)
void mac_says(bool asleep, bool on);                      /* main.m: in the window's title. asleep: or Wi-Fi */
#define esp_pm_lock_acquire(l) ((void)(l), mac_says(true, false), ESP_OK)
#define esp_pm_lock_release(l) ((void)(l), mac_says(true, true), ESP_OK)
#define CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ 320

/* ---- the second program slot ---- there is none: an update is found and downloaded no further than its head */
typedef struct { uint32_t size; } esp_partition_t;
typedef uint32_t esp_ota_handle_t;
typedef enum { ESP_OTA_IMG_NEW, ESP_OTA_IMG_PENDING_VERIFY, ESP_OTA_IMG_VALID } esp_ota_img_states_t;
#define OTA_WITH_SEQUENTIAL_WRITES 0xfffffffe
const esp_partition_t *esp_ota_get_running_partition(void);
const esp_partition_t *esp_ota_get_next_update_partition(const esp_partition_t *from);
#define esp_ota_get_last_invalid_partition() ((const esp_partition_t *)NULL)
#define esp_ota_get_state_partition(p, st) ((void)(p), *(st) = ESP_OTA_IMG_VALID, ESP_OK)
#define esp_ota_begin(p, n, h) ((void)(p), *(h) = 0, ESP_ERR_NOT_SUPPORTED)
#define esp_ota_write(h, d, n) ((void)(h), (void)(d), (void)(n), ESP_ERR_NOT_SUPPORTED)
#define esp_ota_end(h)   ((void)(h), ESP_ERR_NOT_SUPPORTED)
#define esp_ota_abort(h) ((void)(h), ESP_OK)
#define esp_ota_set_boot_partition(p) ((void)(p), ESP_ERR_NOT_SUPPORTED)
#define esp_ota_mark_app_valid_cancel_rollback() ESP_OK
#define esp_partition_read(p, at, out, n) ((void)(p), (void)(at), (void)(out), (void)(n), ESP_ERR_NOT_SUPPORTED)
