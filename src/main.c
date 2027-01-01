/*
 * Tape Deck — Record off the radio with Tape Deck
 * ESP32-S31-Korvo-1 or Waveshare ESP32-S31-Touch-LCD-4.3C · ESP-IDF v6.1.1
 */
#include "nvs_flash.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "board/board.h"
#ifdef TD_HEADLESS
#include "board/headless.h"
#endif
#include "app/app_events.h"
#include "app/app_state.h"
#include "app/app_controller.h"
#include "rec/recorder.h"
#include "lib/labels.h"
#include "radio/directory.h"
#include "lib/library.h"
#include "lib/thumbs.h"
#include "lib/extras.h"
#include "lib/filters.h"
#include "lib/names.h"
#include "app/called.h"
#include "lib/fits.h"
#include "lib/tapes.h"
#include "lib/history.h"
#include "lib/plays.h"
#include "app/clock.h"
#include "app/power.h"
#include "app/disk.h"
#include "app/update.h"
#include "server/server.h"
#include "net/net_clock.h"
#include "net/net_wifi.h"
#include "net/group.h"
#include "play/media_scape.h"
#include "play/player.h"
#include "audio/ear.h"
#include "audio/usb_client.h"
#include "audio/usb_mic.h"
#include "audio/usb_spk.h"
#include "ui/ui.h"
#include "work/jobs.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#ifdef CONFIG_SPI_FLASH_AUTO_SUSPEND
#include "soc/hp_system_reg.h"
#endif

static const char *TAG = "tapedeck";

#ifdef CONFIG_SPI_FLASH_AUTO_SUSPEND
/* The chip lets a core wait for a read for 65535 ticks, and then it is a load access fault. While the flash is written and paused
   for every read in between, some take longer: the deck crashed while it wrote an update (docs/BRINGUP.md). So they may take as
   long as they need; a core that waits for ever is the watchdog's business. */
static void wait_for_reads(void)
{
    REG_CLR_BIT(HP_SYSTEM_CORE_IBUS_TIMEOUT_CONF_REG, HP_SYSTEM_CORE_IBUS_TIMEOUT_PROTECT_EN);
    REG_CLR_BIT(HP_SYSTEM_CORE_DBUS_TIMEOUT_CONF_REG, HP_SYSTEM_CORE_DBUS_TIMEOUT_PROTECT_EN);
}
#endif

/* Every ten minutes: if memory leaked or went to pieces, these numbers would creep down over days. */
static void log_memory(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "memory: internal %u KB free, largest block %u KB, least ever %u KB; PSRAM %u, %u, %u KB",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024), (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024), (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
             (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024), (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM) / 1024));
    disk_log();
}

static void put_on_card(const lib_track_t *t) { history_added(t->title, t->artist, t->album, t->path, t->duration_ms, t->album); }

#ifdef TD_PERF                                               /* the firmware of test/perf: no screen, no sound, only the search over what is on the card */
#include "../test/perf/perf.h"
#include "esp_task_wdt.h"
static void perf_task(void *arg)
{
    (void)arg;
    esp_task_wdt_deinit();                                   /* a question may keep the processor to itself for longer than the watchdog likes */
    if (board_sd_mount() != ESP_OK) printf("PERF FAILED: no card\n");
    else perf_run_card();
    perf_locks_print();
    printf("PERF DONE\n");
    fflush(stdout);
    perf_scan_card();                                        /* who only wants the questions stops here */
    printf("SCAN DONE\n");
    fflush(stdout);
    vTaskDelete(NULL);
}
#endif

void app_main(void)
{
#ifdef CONFIG_SPI_FLASH_AUTO_SUSPEND
    wait_for_reads();                    /* before anything is written to the flash */
#endif
    media_scape_init();
#ifdef TD_PERF
    xTaskCreatePinnedToCore(perf_task, "perf", 32768, NULL, 5, NULL, 1);      /* on one core: perf_esp.c counts that one's cycles */
    return;
#endif
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    ESP_ERROR_CHECK(td_events_init());

    ESP_ERROR_CHECK(ui_init());          /* boot screen while everything else spins up */
    app_state_init();

    clock_init();

    bool sd_ok = board_sd_mount() == ESP_OK;
    if (sd_ok) {
        uint64_t total, free_bytes;      /* the first call may scan the card; later ones are instant */
        if (board_sd_space(&total, &free_bytes))
            ESP_LOGI(TAG, "SD card: %.1f GB, %.1f GB free", total / 1e9, free_bytes / 1e9);
        /* recorder_init also repairs tracks interrupted by a power cut */
        if (recorder_init() != ESP_OK) ESP_LOGE(TAG, "recorder init failed");
        library_init();                  /* from its index; the controller then checks the card */
        thumbs_init(TD_ROOT);
        saved_init(TD_ROOT "/stations.m3u");
        labels_init(TD_ROOT "/labels.txt");
        history_init(TD_ROOT);
        extras_init(TD_ROOT);
        tapes_init(TD_ROOT, TD_TAPE_DIR);
        filters_init(TD_ROOT);
        char called[NAMES_TEXT] = "";
#ifdef TD_APP
        app_device_called(called, sizeof called);
#else
        snprintf(called, sizeof called, "%s", deck_called());
#endif
        names_init(TD_ROOT, called);
        plays_init(TD_ROOT);
        history_ids(library_ids);
        history_on_played(library_heard);
        library_on_new(put_on_card);
#ifdef TD_FEW_SETTINGS                      /* no setting for it there: always */
        history_enable(true);
#else
        history_enable(app_settings()->history);
#endif
        td_post(TD_EVT_SD_MOUNTED, NULL, 0);
    }
    fits_init(TD_ROOT);                  /* the library is there, if there is a card: a search has waited for this */
    player_init();
    if (sd_ok && !jobs_init()) ESP_LOGE(TAG, "no memory for the workbench");
    if (sd_ok && !ear_init()) ESP_LOGE(TAG, "no memory for listening to the room");

    vTaskDelay(pdMS_TO_TICKS(1500));     /* let the reels turn once on the boot screen */
    ui_show_find();
    app_controller_init();
    usb_mic_init();                      /* after the controller: they report what is plugged in */
    usb_spk_init();
    uc_run();
    net_init();
#ifdef TD_HEADLESS
    headless_web_start();                /* the screen as a web page */
#endif
    sv_init();
    if (sd_ok) group_init(TD_ROOT);
    net_clock_init();
    if (!sd_ok) ui_flash("No SD card: insert one (exFAT or FAT32)");
    esp_timer_handle_t t;
    const esp_timer_create_args_t ta = { .callback = log_memory, .name = "memory" };
    if (esp_timer_create(&ta, &t) == ESP_OK) esp_timer_start_periodic(t, 10 * 60 * 1000000ull);
    log_memory(NULL);
    power_init();
    if (update_init()) ui_flash("The new firmware is running");
    ESP_LOGI(TAG, "ready on %s: press REC to record", board_name());
}
