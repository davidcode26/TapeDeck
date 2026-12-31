/* See usb_stick.h */
#ifdef ESP_PLATFORM
#include "esp_err.h"
#include <stdint.h>
/* One transfer of the USB host carries 128 KB less a byte at most, and the stick's driver hands a read on as one, however
 * long: a cover of 150 KB that lies in one piece on the stick was refused ("Enqueue URB error"), and the stick answered
 * nothing after that until it was pulled. So what is longer goes in pieces (the linker puts these in front: src/CMakeLists.txt). */
#define STICK_MOST (64u * 1024)
esp_err_t __real_scsi_cmd_read10(void *dev, uint8_t *data, uint32_t sector, uint32_t n, uint32_t size);
esp_err_t __real_scsi_cmd_write10(void *dev, const uint8_t *data, uint32_t sector, uint32_t n, uint32_t size);
esp_err_t __wrap_scsi_cmd_read10(void *dev, uint8_t *data, uint32_t sector, uint32_t n, uint32_t size)
{
    const uint32_t most = size && size <= STICK_MOST ? STICK_MOST / size : 1;
    esp_err_t e = ESP_OK;
    for (uint32_t k; e == ESP_OK && n; n -= k, sector += k, data += (size_t)k * size) e = __real_scsi_cmd_read10(dev, data, sector, k = n < most ? n : most, size);
    return e;
}
esp_err_t __wrap_scsi_cmd_write10(void *dev, const uint8_t *data, uint32_t sector, uint32_t n, uint32_t size)
{
    const uint32_t most = size && size <= STICK_MOST ? STICK_MOST / size : 1;
    esp_err_t e = ESP_OK;
    for (uint32_t k; e == ESP_OK && n; n -= k, sector += k, data += (size_t)k * size) e = __real_scsi_cmd_write10(dev, data, sector, k = n < most ? n : most, size);
    return e;
}
#endif
#ifdef TAPEDECK_BOARD_COREBOARD1
#include "board/usb_stick.h"
#include "audio/usb_client.h"
#include "app/app_events.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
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

typedef struct { bool came; uint8_t address; msc_host_device_handle_t dev; } what_t;
static QueueHandle_t            s_what;
static SemaphoreHandle_t        s_tried;        /* given each time a stick that came was mounted, or couldn't be */
static msc_host_device_handle_t s_dev;
static msc_host_vfs_handle_t    s_vfs;
static const char              *s_root;
static int                      s_files;
static volatile bool            s_anew;         /* the deck runs without a stick: when one comes, it starts anew */

static void on_msc(const msc_host_event_t *e, void *arg)
{
    (void)arg;
    what_t w = { .came = e->event == MSC_DEVICE_CONNECTED };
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
static void stick_task(void *arg)
{
    (void)arg;
    for (what_t w; xQueueReceive(s_what, &w, portMAX_DELAY) == pdTRUE;) {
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

/* The port off and on again, which the stick sees as being put in anew, as far as the board can do that: there is no switch
 * in the socket's 5 V, so a stick that has stopped for want of power stays stopped. One that answers again is mounted by
 * stick_task as any that comes. */
void usb_stick_again(void)
{
    ESP_LOGW(TAG, "the USB port off and on again");
    const esp_err_t off = usb_host_lib_set_root_port_power(false);
    vTaskDelay(pdMS_TO_TICKS(1000));
    const esp_err_t on = usb_host_lib_set_root_port_power(true);
    if (off != ESP_OK || on != ESP_OK) ESP_LOGE(TAG, "the port: off %s, on %s", esp_err_to_name(off), esp_err_to_name(on));
}

esp_err_t usb_stick_mount(const char *root, int max_files, uint32_t wait_ms)
{
    if (!s_what) {
        s_root = root;
        s_files = max_files;
        s_what = xQueueCreate(4, sizeof(what_t));
        s_tried = xSemaphoreCreateBinary();
        if (!s_what || !s_tried) return ESP_ERR_NO_MEM;
        esp_err_t e = uc_install();              /* the same host the USB microphones and speakers are at */
        if (e == ESP_OK) e = uc_run();
        if (e != ESP_OK) return e;
        if (xTaskCreatePinnedToCoreWithCaps(stick_task, "stick", 6144, NULL, 5, NULL, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) return ESP_ERR_NO_MEM;
        const msc_host_driver_config_t cfg = { .create_backround_task = true, .task_priority = 5, .stack_size = 4096, .callback = on_msc };
        if ((e = msc_host_install(&cfg)) != ESP_OK) { ESP_LOGE(TAG, "memory sticks: %s", esp_err_to_name(e)); return e; }
    }
    if (!s_vfs) xSemaphoreTake(s_tried, pdMS_TO_TICKS(wait_ms));
    /* none came: the port off and on, and as long again for it. (Not while one is just being mounted: stick_task holds it then
     * and gives s_tried when it is done, which is what the wait above ended with.) */
    if (!s_vfs && !s_dev) { usb_stick_again(); xSemaphoreTake(s_tried, pdMS_TO_TICKS(wait_ms + 2000)); }
    if (!s_vfs) s_anew = true;                   /* the deck goes on without: one that comes later is a new start */
    return s_vfs ? ESP_OK : ESP_ERR_NOT_FOUND;
}
#endif
