#include "app/update.h"
#include "app/app_events.h"
#include "app/awake.h"
#include "netkit/net_hold.h"
#include "net/net_wifi.h"
#include "radio/fetch.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <ctype.h>
#include <stdatomic.h>
#include <string.h>
#ifndef TD_VERSION
#include "app/version_stamp.h"               /* tools/version/stamp.py */
#endif

static const char *TAG = "update";

#if defined(TAPEDECK_BOARD_WS43C)
#define BOARD "ws43c"
#elif defined(TAPEDECK_BOARD_KORVO1)
#define BOARD "korvo1"
#elif defined(TAPEDECK_BOARD_COREBOARD1)
#define BOARD "coreboard1"
#endif
#define URL "https://github.com/davidcode26/TapeDeck/releases/download/latest-build/tapedeck-" BOARD "-update.bin"

#define STACK     (12 * 1024)                /* internal memory: while the flash is written, PSRAM may be out of reach */
#define WAIT_US   (25 * 1000000ll)           /* for the Wi-Fi */
#define PROVE_US  (10 * 1000000ull)          /* a new one that has run for so long after booting stays */

/* ---- what a firmware file says about itself ---- */
#define DESC_AT    288                       /* image header 24, segment header 8, ESP-IDF's description 256 */
#define DESC_MAGIC 0x4B434454u               /* "TDCK" */
typedef struct { uint32_t magic; char board[12], version[UP_VERSION]; } desc_t;
_Static_assert(DESC_AT + sizeof(desc_t) == UP_HEAD, "UP_HEAD");
#ifdef __APPLE__
#define DESC_SECTION
#else
#define DESC_SECTION __attribute__((section(".rodata_custom_desc")))
#endif
__attribute__((used)) DESC_SECTION static const desc_t k_desc = { DESC_MAGIC, BOARD, TD_VERSION };

bool up_read_head(const uint8_t *p, size_t n, const char *board, char version[UP_VERSION])
{
    desc_t d;
    if (n < UP_HEAD || p[0] != 0xE9) return false;
    memcpy(&d, p + DESC_AT, sizeof d);
    if (d.magic != DESC_MAGIC || !memchr(d.board, 0, sizeof d.board) || !memchr(d.version, 0, sizeof d.version) || strcmp(d.board, board)) return false;
    for (const char *c = d.version; *c; c++) if (!isprint((unsigned char)*c)) return false;
    memcpy(version, d.version, UP_VERSION);
    return true;
}

#define WHEN 16                              /* "2026-12-22 20:15" */
static bool dated(const char *v)
{
    static const char like[] = "0000-00-00 00:00";
    for (int i = 0; i < WHEN; i++) if (like[i] == '0' ? !isdigit((unsigned char)v[i]) : v[i] != like[i]) return false;
    return true;
}
bool up_newer(const char *there, const char *here) { return dated(there) && (!dated(here) || strncmp(there, here, WHEN) > 0); }

const char *update_version(void) { return k_desc.version; }

/* ---- the state ---- */
static SemaphoreHandle_t s_lock;
static up_info_t         s_info;
static atomic_bool       s_net, s_no_net, s_busy;
static TaskHandle_t      s_task;

static void set_free(up_state_t st, up_trouble_t why, bool over)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_info.state = st;
    s_info.trouble = why;
    if (st == UP_INSTALLING) s_info.permille = 0;
    if (over) s_busy = false;
    xSemaphoreGive(s_lock);
    td_post(TD_EVT_UPDATE, NULL, 0);
}
static void set(up_state_t st, up_trouble_t why) { set_free(st, why, false); }

void update_info(up_info_t *out)
{
    memset(out, 0, sizeof *out);
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = s_info;
    xSemaphoreGive(s_lock);
}
bool update_installing(void) { up_info_t i; update_info(&i); return i.state == UP_INSTALLING || i.state == UP_READY; }

#ifndef TD_NO_UPDATE                        /* boards without https (src/CMakeLists.txt): new firmware comes over USB */
#ifdef UP_HOST
void test_forget(void);
void test_forget(void) { set(UP_IDLE, UP_FINE); }
#endif

/* ---- getting it ---- */
typedef struct {
    air_t        *air;
    bool          install, stop;             /* stop: there is nothing more to read, for better or worse */
    up_trouble_t  why;
    uint8_t       head[UP_HEAD];
    size_t        head_n;
    char          version[UP_VERSION];
    const esp_partition_t *to;
    esp_ota_handle_t ota;
    bool          open;
    uint64_t      got;
    uint16_t      told;
} get_t;

static bool go_on(void *arg) { return !((get_t *)arg)->stop; }
static void give_up(get_t *g, up_trouble_t why) { g->why = why; g->stop = true; }

static void put(get_t *g, const uint8_t *d, size_t n)
{
    if (!n || g->stop) return;
    if (esp_ota_write(g->ota, d, n) != ESP_OK) { give_up(g, UP_FLASH); return; }
    g->got += n;
    if (g->air->length == UINT64_MAX || !g->air->length) return;
    const uint16_t pm = (uint16_t)(g->got * 1000 / g->air->length);
    if (pm / 10 == g->told / 10) return;
    g->told = pm;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_info.permille = pm;
    xSemaphoreGive(s_lock);
    td_post(TD_EVT_UPDATE, NULL, 0);
}

static void on_body(void *ctx, const uint8_t *d, size_t n)
{
    get_t *g = ctx;
    if (g->stop) return;
    if (g->head_n < UP_HEAD) {
        const size_t k = n < UP_HEAD - g->head_n ? n : UP_HEAD - g->head_n;
        memcpy(g->head + g->head_n, d, k);
        g->head_n += k;
        d += k;
        n -= k;
        if (g->head_n < UP_HEAD) return;
        if (!up_read_head(g->head, UP_HEAD, BOARD, g->version)) { give_up(g, UP_NOT_OURS); return; }
        if (!g->install) { g->stop = true; return; }
        /* what stands there can have changed since we looked */
        if (!up_newer(g->version, k_desc.version) || (g->air->length != UINT64_MAX && g->air->length > g->to->size)) { give_up(g, UP_NOT_OURS); return; }
        if (esp_ota_begin(g->to, OTA_WITH_SEQUENTIAL_WRITES, &g->ota) != ESP_OK) { give_up(g, UP_FLASH); return; }
        g->open = true;
        put(g, g->head, UP_HEAD);
    }
    put(g, d, n);
}

/* did the one of this version give up its place because it didn't start? */
static bool failed_before(const char *version)
{
    uint8_t head[UP_HEAD];
    char v[UP_VERSION];
    const esp_partition_t *p = esp_ota_get_last_invalid_partition();
    return p && esp_partition_read(p, 0, head, sizeof head) == ESP_OK && up_read_head(head, sizeof head, BOARD, v) && !strcmp(v, version);
}

static void on_net(bool available, void *arg)
{
    (void)arg;
    s_net = available;
    s_no_net = !available;
    xTaskNotifyGive(s_task);
}

static up_trouble_t get(get_t *g)
{
    if (g->install && !(g->to = esp_ota_get_next_update_partition(NULL))) return UP_FLASH;
    if (!(g->air = heap_caps_malloc(sizeof *g->air, MALLOC_CAP_SPIRAM))) return UP_NO_MEMORY;
    const air_to_t to = { .ctx = g, .body = on_body, .file = true };
    const fetch_t r = fetch(g->air, URL, &to, false, go_on, g);
    heap_caps_free(g->air);
    if (g->why == UP_FINE) {
        if (r == FETCH_NO_MEMORY) g->why = UP_NO_MEMORY;
        else if (g->install ? r != FETCH_OK : !g->stop) g->why = r == FETCH_OK ? UP_NOT_OURS : UP_NO_ANSWER;        /* OK: shorter than its head */
        else if (g->install && !g->open) g->why = UP_NOT_OURS;
    }
    if (!g->open) return g->why;
    if (g->why != UP_FINE) { esp_ota_abort(g->ota); return g->why; }
    if (esp_ota_end(g->ota) != ESP_OK) return UP_DAMAGED;            /* looks at all of it, with its checksum */
    return esp_ota_set_boot_partition(g->to) == ESP_OK ? UP_FINE : UP_FLASH;
}

static void update_task(void *arg)
{
    const bool install = arg != NULL;
    awake_t *awake = awake_acquire("update");
    s_net = s_no_net = false;
    net_hold_t *net = net_acquire(on_net, NULL);
    for (const int64_t t0 = esp_timer_get_time(); net && !s_net && !s_no_net && net_on() && esp_timer_get_time() - t0 < WAIT_US;) ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500));
    get_t *g = s_net ? heap_caps_calloc(1, sizeof *g, MALLOC_CAP_SPIRAM) : NULL;
    if (g) g->install = install;
    const up_trouble_t why = !s_net ? UP_NO_WIFI : g ? get(g) : UP_NO_MEMORY;
    net_release(net);
    bool newer = false;
    if (why == UP_FINE) {
        newer = up_newer(g->version, k_desc.version);
        const bool again = newer && failed_before(g->version);
        xSemaphoreTake(s_lock, portMAX_DELAY);
        memcpy(s_info.version, g->version, sizeof s_info.version);
        s_info.again = again;
        xSemaphoreGive(s_lock);
        ESP_LOGI(TAG, "here: %s, there: %s", k_desc.version, g->version);
    } else ESP_LOGW(TAG, "%s: trouble %d", install ? "installing" : "looking", (int)why);
    heap_caps_free(g);
    awake_release(awake);
    set_free(why != UP_FINE ? UP_FAILED : install ? UP_READY : newer ? UP_THERE : UP_NEWEST, why, true);
    vTaskDelete(NULL);
}

static void begin(bool install)
{
    if (!s_lock && !(s_lock = xSemaphoreCreateMutex())) return;
    if (atomic_exchange(&s_busy, true)) return;
    set(install ? UP_INSTALLING : UP_CHECKING, UP_FINE);
    if (xTaskCreatePinnedToCore(update_task, "update", STACK, install ? &s_info : NULL, 3, &s_task, 0) == pdPASS) return;
    set_free(UP_FAILED, UP_NO_MEMORY, true);
}

void update_check(void) { if (!update_installing()) begin(false); }
void update_install(void)
{
    up_info_t i;
    update_info(&i);
    if (i.state == UP_THERE) begin(true);
}

/* ---- after a restart ---- */
#else                                        /* TD_NO_UPDATE: nothing is looked for and nothing fetched */
void update_check(void) { }
void update_install(void) { }
#endif
static void proven(void *arg)
{
    (void)arg;
    if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) ESP_LOGI(TAG, "the new firmware stays");
}

bool update_init(void)
{
    esp_ota_img_states_t st;
    if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &st) != ESP_OK || st != ESP_OTA_IMG_PENDING_VERIFY) return false;
    esp_timer_handle_t t;
    const esp_timer_create_args_t a = { .callback = proven, .name = "update" };
    if (esp_timer_create(&a, &t) != ESP_OK || esp_timer_start_once(t, PROVE_US) != ESP_OK) proven(NULL);
    return true;
}
