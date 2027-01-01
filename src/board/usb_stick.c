/* See usb_stick.h */
#ifdef TAPEDECK_BOARD_COREBOARD1
#include "board/usb_stick.h"
#include <stdatomic.h>
#include <stddef.h>
#include "audio/usb_client.h"
#include "app/app_events.h"
#include "app/disk.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "ff.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "esp_heap_caps.h"
#include "usb/msc_host.h"
#include "usb/msc_host_vfs.h"
#include "usb/usb_host.h"

static const char *TAG = "stick";

/* One transfer of the USB host carries 128 KB less a byte at most, and the stick's driver hands a read on as one, however
 * long: a cover of 150 KB that lies in one piece on the stick was refused ("Enqueue URB error"), and the stick answered
 * nothing after that until it was pulled. So what is longer goes in pieces (the linker puts these in front: src/CMakeLists.txt). */
#define STICK_MOST (64u * 1024)
esp_err_t __real_scsi_cmd_read10(void *dev, uint8_t *data, uint32_t sector, uint32_t n, uint32_t size);
esp_err_t __real_scsi_cmd_write10(void *dev, const uint8_t *data, uint32_t sector, uint32_t n, uint32_t size);
/* A stick that is written to a lot may say nothing for longer than the driver waits (5 s). The driver gives the request up, but
 * doesn't tell the stick: from then on the two are out of step and every request ends like that, while everybody who wants
 * something of the stick waits for the file system. So the stick is told to begin anew (the "reset recovery" of the USB storage
 * standard) and asked again. That may be done with any sector, whatever became of it before. If it doesn't help, stick_task
 * switches the port off and on. ESP_FAIL is the stick's own answer: it is in step, and can't do that. */
#define STICK_TRIES 3                    /* each may take 20 s */
static uint32_t s_stalls, s_stall_ms, s_lost;
static volatile bool s_gone;             /* pulled, or its port was switched off: nothing is asked again until one is there */
static void __attribute__((noinline)) stick_dead(void *dev);
/* A stick that doesn't even answer that it is to begin anew: the driver waits for it without an end, and with it everybody who wants something of the
 * file system. With the port off it gives up */
#define STICK_RESET_MS 8000
static esp_timer_handle_t s_slow;
static void begin_anew(void *dev)
{
    const esp_timer_create_args_t a = { .callback = stick_dead, .arg = dev, .name = "stick" };
    const bool timed = esp_timer_create(&a, &s_slow) == ESP_OK && esp_timer_start_once(s_slow, STICK_RESET_MS * 1000ull) == ESP_OK;
    msc_host_reset_recovery(dev);
    if (timed) esp_timer_stop(s_slow);
    if (s_slow) esp_timer_delete(s_slow);
    s_slow = NULL;
}
static bool once_more(void *dev, esp_err_t e, int *tries, int64_t *since)
{
    if (e == ESP_OK || e == ESP_FAIL) {
        if (*tries) { s_stall_ms = (uint32_t)((esp_timer_get_time() - *since) / 1000); ESP_LOGW(TAG, "it answers again, after %u ms", (unsigned)s_stall_ms); }
        return false;
    }
    if (s_gone) return false;
    if (!*tries) { *since = esp_timer_get_time(); s_stalls++; }
    ESP_LOGW(TAG, "no answer (%s): it is told to begin anew", esp_err_to_name(e));
    if (++*tries < STICK_TRIES) { begin_anew(dev); return !s_gone; }
    s_lost++;
    stick_dead(dev);
    return false;
}
void usb_stick_stalls(uint32_t *n, uint32_t *ms, uint32_t *lost) { *n = s_stalls; *ms = s_stall_ms; *lost = s_lost; }
#define IN_PIECES(real, write) \
    const uint32_t most = size && size <= STICK_MOST ? STICK_MOST / size : 1; \
    esp_err_t e = ESP_OK; \
    int tries = 0; \
    int64_t since = 0; \
    for (uint32_t k; e == ESP_OK && n; n -= k, sector += k, data += (size_t)k * size) { \
        k = n < most ? n : most; \
        const int64_t from = esp_timer_get_time(); \
        do e = real(dev, data, sector, k, size); while (once_more(dev, e, &tries, &since)); \
        disk_did((uint64_t)from, write, k * size); \
        if (e == ESP_OK) tries = 0; \
    } \
    return e;
esp_err_t __wrap_scsi_cmd_read10(void *dev, uint8_t *data, uint32_t sector, uint32_t n, uint32_t size) { IN_PIECES(__real_scsi_cmd_read10, false) }
esp_err_t __wrap_scsi_cmd_write10(void *dev, const uint8_t *data, uint32_t sector, uint32_t n, uint32_t size) { IN_PIECES(__real_scsi_cmd_write10, true) }

typedef struct { bool came, dead; uint8_t address; msc_host_device_handle_t dev; } what_t;       /* dead: it is in, and says nothing any more */
static QueueHandle_t            s_what;
static SemaphoreHandle_t        s_tried;        /* given each time a stick that came was mounted, or couldn't be */
static msc_host_device_handle_t s_dev;
static msc_host_vfs_handle_t    s_vfs;
static const char              *s_root;
static int                      s_files;
static volatile bool            s_closed;       /* the deck starts anew in a moment: whatever the port says, nobody does anything about it */
static volatile bool            s_anew;         /* the deck runs without a stick: when one comes, it starts anew */

static void stick_dead(void *dev)
{
    const what_t w = { .dead = true, .dev = dev };
    if (s_what) xQueueSend(s_what, &w, 0);
}

static void on_msc(const msc_host_event_t *e, void *arg)
{
    (void)arg;
    what_t w = { .came = e->event == MSC_DEVICE_CONNECTED };
    s_gone = !w.came;
    if (w.came) w.address = e->device.address; else w.dev = e->device.handle;
    xQueueSend(s_what, &w, 0);
}

static void let_go(void)
{
    if (s_vfs) msc_host_vfs_unregister(s_vfs);
    if (s_dev) msc_host_uninstall_device(s_dev);
    s_vfs = NULL;
    s_dev = NULL;
}

void usb_stick_again(void);
static void msc_task(void *arg)
{
    (void)arg;
    while (msc_host_handle_events(portMAX_DELAY) == ESP_OK) { }
    vTaskDeleteWithCaps(NULL);
}

static void stick_task(void *arg)
{
    (void)arg;
    for (what_t w; xQueueReceive(s_what, &w, portMAX_DELAY) == pdTRUE;) {
        if (s_closed) continue;
        if (w.dead) {                                /* the port off: then it is gone, and comes back as one that is put in */
            if (w.dev == s_dev) { ESP_LOGE(TAG, "the stick answers nothing any more"); s_gone = true; usb_stick_again(); }
            continue;
        }
        if (!w.came) {
            if (w.dev != s_dev) continue;
            let_go(); s_anew = true; ESP_LOGE(TAG, "the stick is gone: put it back"); td_post(TD_EVT_SD_REMOVED, NULL, 0);
            /* pulled, or it is still in and stopped answering: then the port off and on may bring it back, once */
            if (xQueuePeek(s_what, &w, pdMS_TO_TICKS(3000)) != pdTRUE) usb_stick_again();
            continue;
        }
        if (s_dev) { ESP_LOGW(TAG, "a second stick: left alone"); continue; }
        const esp_vfs_fat_mount_config_t mount = { .format_if_mount_failed = false, .max_files = s_files, .allocation_unit_size = 16 * 1024 };
        esp_err_t e = msc_host_install_device(w.address, &s_dev);
        if (e == ESP_OK) e = msc_host_vfs_register(s_dev, s_root, &mount, &s_vfs);
        if (e != ESP_OK) {
            static int again;                    /* one that answers but can't be read may be read after the port was off: twice at most */
            ESP_LOGE(TAG, "the stick can't be read (%s): FAT32 or exFAT?", esp_err_to_name(e)); let_go(); s_anew = true;
            if (again++ < 2) { usb_stick_again(); continue; }
        }
        else {
            msc_host_device_info_t i;
            if (msc_host_get_device_info(s_dev, &i) == ESP_OK)
                ESP_LOGI(TAG, "stick %04x:%04x, %.1f GB, at %s", i.idVendor, i.idProduct, (double)i.sector_count * i.sector_size / 1e9, s_root);
        }
        xSemaphoreGive(s_tried);
        /* A stick that is put in while the deck runs: the library, the recorder and all else on the card are set up once, when
         * the deck starts, so it starts anew, with the stick. Not one that only was slow to answer at the start: the deck would
         * start again and again (it is put in by hand, so not in the first 20 seconds). */
        if (s_vfs && s_anew && esp_timer_get_time() > 20 * 1000000LL) {
            ESP_LOGW(TAG, "a stick was put in: the deck starts anew to read it");
            vTaskDelay(pdMS_TO_TICKS(300));
            esp_restart();
        }
    }
}

bool usb_stick_there(void) { return s_vfs != NULL; }

/* Before every restart but one after a crash (esp_restart calls it): a stick that is cut off in the middle of a transfer may wait for the
 * rest of it, and answer nothing until it is pulled. So whoever is at the file system finishes, nobody comes after them, and the stick
 * sees the port go off, with a moment for what it still has to write down. */
#define STICK_VOLUME 0                   /* FatFs's number for it: there is no other on this board */
static void stick_close(void)
{
    if (!s_vfs || s_closed) return;
    const int64_t from = esp_timer_get_time();
    const bool mine = ff_mutex_take(STICK_VOLUME);       /* never given back. Not within 10 s: then the restart doesn't wait for it any longer */
    s_closed = true;
    usb_host_lib_set_root_port_power(false);
    ESP_LOGI(TAG, "%s after %u ms: the port is off", mine ? "nobody is at it" : "STILL IN USE", (unsigned)((esp_timer_get_time() - from) / 1000));
    vTaskDelay(pdMS_TO_TICKS(500));
}

/* The port off and on again, which the stick sees as being put in anew, as far as the board can do that: there is no switch
 * in the socket's 5 V, so a stick that has stopped for want of power stays stopped. One that answers again is mounted by
 * stick_task as any that comes. */
void usb_stick_again(void)
{
    /* Whoever starts the deck and stick_task may both find that there is no stick, at the same moment. Once is enough: a second time
     * would cut off the stick that is just coming back */
    static atomic_bool busy;
    static atomic_llong done;
    if (atomic_exchange(&busy, true)) return;
    if (done && esp_timer_get_time() - done < 4000000) { busy = false; return; }
    ESP_LOGW(TAG, "the USB port off and on again");
    const esp_err_t off = usb_host_lib_set_root_port_power(false);
    vTaskDelay(pdMS_TO_TICKS(1000));
    const esp_err_t on = usb_host_lib_set_root_port_power(true);
    if (off != ESP_OK || on != ESP_OK) ESP_LOGE(TAG, "the port: off %s, on %s", esp_err_to_name(off), esp_err_to_name(on));
    done = esp_timer_get_time();
    busy = false;
}

esp_err_t usb_stick_mount(const char *root, int max_files, uint32_t wait_ms)
{
    if (!s_what) {
        s_root = root;
        s_files = max_files;
        s_what = xQueueCreate(4, sizeof(what_t));
        s_tried = xSemaphoreCreateBinary();
        if (!s_what || !s_tried) return ESP_ERR_NO_MEM;
        esp_register_shutdown_handler(stick_close);
        esp_err_t e = uc_install();              /* the same host the USB microphones and speakers are at */
        if (e == ESP_OK) e = uc_run();
        if (e != ESP_OK) return e;
        if (xTaskCreatePinnedToCoreWithCaps(stick_task, "stick", 6144, NULL, 5, NULL, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) return ESP_ERR_NO_MEM;
        const msc_host_driver_config_t cfg = { .create_backround_task = false, .callback = on_msc };      /* its own task would have its stack inside the chip */
        if ((e = msc_host_install(&cfg)) != ESP_OK) { ESP_LOGE(TAG, "memory sticks: %s", esp_err_to_name(e)); return e; }
        if (xTaskCreatePinnedToCoreWithCaps(msc_task, "usb_msc", 4096, NULL, 5, NULL, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) return ESP_ERR_NO_MEM;
    }
    if (!s_vfs) xSemaphoreTake(s_tried, pdMS_TO_TICKS(wait_ms));
    /* none came: the port off and on, and as long again for it. (Not while one is just being mounted: stick_task holds it then
     * and gives s_tried when it is done, which is what the wait above ended with.) */
    if (!s_vfs && !s_dev) { usb_stick_again(); xSemaphoreTake(s_tried, pdMS_TO_TICKS(wait_ms + 2000)); }
    if (!s_vfs) s_anew = true;                   /* the deck goes on without: one that comes later is a new start */
    return s_vfs ? ESP_OK : ESP_ERR_NOT_FOUND;
}
#endif
