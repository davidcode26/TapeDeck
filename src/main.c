/*
 * Tape Deck — Record off the radio with Tape Deck
 * ESP32-S31-Korvo-1 · ESP-IDF v6.1.1
 */
#include "nvs_flash.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "bsp/esp-bsp.h"

#include "app/app_events.h"
#include "app/app_state.h"
#include "app/app_controller.h"
#include "rec/recorder.h"
#include "lib/library.h"
#include "play/player.h"
#include "ui/ui.h"

static const char *TAG = "tapedeck";

void app_main(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    ESP_ERROR_CHECK(td_events_init());

    ESP_ERROR_CHECK(ui_init());          /* boot screen while everything else spins up */
    app_state_init();

    bool sd_ok = bsp_sdcard_mount() == ESP_OK;
    if (sd_ok) {
        /* recorder_init also repairs tracks interrupted by a power cut */
        if (recorder_init() != ESP_OK) ESP_LOGE(TAG, "recorder init failed");
        library_init();
        td_post(TD_EVT_SD_MOUNTED, NULL, 0);
    }
    player_init();

    vTaskDelay(pdMS_TO_TICKS(1500));     /* let the reels turn once on the boot screen */
    ui_show_deck();
    app_controller_init();
    if (!sd_ok) ui_flash("No SD card: insert one formatted FAT32");
    ESP_LOGI(TAG, "ready — press SET (or REC on screen) to record");
}
