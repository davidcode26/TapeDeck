/* See usb_stick.h */
#ifdef TAPEDECK_BOARD_COREBOARD1
#include "board/usb_stick.h"
#include "audio/usb_client.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "usb/msc_host.h"
#include "usb/msc_host_vfs.h"

static const char *TAG = "stick";

typedef struct { bool came; uint8_t address; msc_host_device_handle_t dev; } what_t;
static QueueHandle_t            s_what;
static SemaphoreHandle_t        s_tried;        /* given each time a stick that came was mounted, or couldn't be */
static msc_host_device_handle_t s_dev;
static msc_host_vfs_handle_t    s_vfs;
static const char              *s_root;
static int                      s_files;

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

static void stick_task(void *arg)
{
    (void)arg;
    for (what_t w; xQueueReceive(s_what, &w, portMAX_DELAY) == pdTRUE;) {
        if (!w.came) {
            if (w.dev == s_dev) { let_go(); ESP_LOGE(TAG, "the stick is gone: put it back and restart"); }
            continue;
        }
        if (s_dev) { ESP_LOGW(TAG, "a second stick: left alone"); continue; }
        const esp_vfs_fat_mount_config_t mount = { .format_if_mount_failed = false, .max_files = s_files, .allocation_unit_size = 16 * 1024 };
        esp_err_t e = msc_host_install_device(w.address, &s_dev);
        if (e == ESP_OK) e = msc_host_vfs_register(s_dev, s_root, &mount, &s_vfs);
        if (e != ESP_OK) { ESP_LOGE(TAG, "the stick can't be read (%s): FAT32 or exFAT?", esp_err_to_name(e)); let_go(); }
        else {
            msc_host_device_info_t i;
            if (msc_host_get_device_info(s_dev, &i) == ESP_OK)
                ESP_LOGI(TAG, "stick %04x:%04x, %.1f GB, at %s", i.idVendor, i.idProduct, (double)i.sector_count * i.sector_size / 1e9, s_root);
        }
        xSemaphoreGive(s_tried);
    }
}

bool usb_stick_there(void) { return s_vfs != NULL; }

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
        if (xTaskCreatePinnedToCore(stick_task, "stick", 6144, NULL, 5, NULL, 0) != pdPASS) return ESP_ERR_NO_MEM;
        const msc_host_driver_config_t cfg = { .create_backround_task = true, .task_priority = 5, .stack_size = 4096, .callback = on_msc };
        if ((e = msc_host_install(&cfg)) != ESP_OK) { ESP_LOGE(TAG, "memory sticks: %s", esp_err_to_name(e)); return e; }
    }
    if (!s_vfs) xSemaphoreTake(s_tried, pdMS_TO_TICKS(wait_ms));
    return s_vfs ? ESP_OK : ESP_ERR_NOT_FOUND;
}
#endif
