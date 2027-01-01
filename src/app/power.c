#include "app/power.h"
#include "app/awake.h"
#include "app/power_log.h"
#include "app/power_rule.h"
#include "app/app_events.h"
#include "app/app_state.h"
#include "audio/usb_client.h"
#include "board/board.h"
#include "bt/bt_core.h"
#include "work/twins.h"
#include "lib/slicebook.h"
#include "ui/ui.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_sleep.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

static const char *TAG = "power";

static TaskHandle_t       s_task;
static _Atomic bool       s_ready;               /* power_init is through: the event loop asks before that */
static EventGroupHandle_t s_flags;
#define AWAKE BIT0
static _Atomic bool       s_touched;
static atomic_int         s_guests;         /* in the event loop just now */
static atomic_int         s_work;           /* power_work */
#define WORK_ENDS_MS 3000
static esp_pm_lock_handle_t s_no_sleep;     /* held except while asleep, so automatic light sleep can stay set up */

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static void IRAM_ATTR on_touch(void *arg)
{
    const gpio_num_t pin = (gpio_num_t)(intptr_t)arg;
    gpio_intr_disable(pin);                 /* it is a level: once is enough */
    s_touched = true;
    BaseType_t hp = pdFALSE;
    vTaskNotifyGiveFromISR(s_task, &hp);
    portYIELD_FROM_ISR(hp);
}

/* the line rests at one level and shows a touch by the other; which one is up to the controller's settings */
static void watch_touch(bool on)
{
    const int pin = board_touch_int();
    if (pin < 0) return;
    if (!on) {
        gpio_intr_disable(pin);
        gpio_wakeup_disable(pin);
        gpio_isr_handler_remove(pin);
        return;
    }
    const gpio_int_type_t other = gpio_get_level(pin) ? GPIO_INTR_LOW_LEVEL : GPIO_INTR_HIGH_LEVEL;
    gpio_set_intr_type(pin, other);
    gpio_isr_handler_add(pin, on_touch, (void *)(intptr_t)pin);
    gpio_wakeup_enable(pin, other);
    gpio_intr_enable(pin);
}

/* ---- the log ---- */
static pl_t s_log;

static pl_reading_t reading(const board_battery_t *b) { return (pl_reading_t){ b->mv, b->ma, b->left_mah, b->count, b->percent }; }
static pl_reading_t read_now(void) { board_battery_t b = { 0 }; board_battery_read(&b); return reading(&b); }

static const char *doing(deck_state_t st, bool dark, char *out, size_t cap)
{
    static const char *const state[] = { "starting", "stopped", "ready to record", "recording", "recording paused", "waiting for a speaker", "playing", "paused" };
    static const char *const from[] = { "phone", "microphones", "usb microphone", "headset" }, *const to[] = { "bluetooth", "this device", "usb" };
    const deck_settings_t *c = app_settings();
    const bool play = st == DECK_PLAYING || st == DECK_PAUSED || st == DECK_SPEAKER_PICK;
    snprintf(out, cap, "%s,%s,%s", state[st], st == DECK_STOPPED ? "" : play ? to[c->output] : from[c->rec_source], dark ? "off" : "on");
    return out;
}

static void log_awake(deck_state_t st, bool dark, const board_battery_t *b, bool on_battery)
{
    char what[PL_WHAT], line[160];
    const pl_reading_t r = reading(b);
    if (pl_add(&s_log, on_battery ? doing(st, dark, what, sizeof what) : NULL, &r, now_ms(), line, sizeof line)) power_log_write(line);
}

#define TOUCH_WAKES_MS (30 * 60000u)         /* asleep longer than that, only the button does */

static void sleep_now(void)
{
    const bool can_touch = board_touch_int() >= 0;
    ESP_LOGI(TAG, "light sleep");
    ulTaskNotifyTake(pdTRUE, 0);            /* an old one; from the next line on they count */
    xEventGroupClearBits(s_flags, AWAKE);
    /* someone may have come in just before that */
    if (atomic_load(&s_guests) || awake_held() || app_state_get() != DECK_STOPPED || !ui_is_dark()) { xEventGroupSetBits(s_flags, AWAKE); return; }
    for (int ms = 0; atomic_load(&s_work); ms += 20) {
        if (ms >= WORK_ENDS_MS) { ESP_LOGW(TAG, "somebody is still at work"); xEventGroupSetBits(s_flags, AWAKE); return; }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    twins_rest();
    slicebook_rest();
    board_display_lock(0);                  /* the LVGL task waits for it from now on */
    board_display_tick(false);
    s_touched = false;
    bool woken = false, deeper = false, card = false;
    const pl_reading_t before = read_now();
    pl_reading_t between = before;
    const uint32_t t0 = now_ms();
    uint32_t t1 = t0;

    if (can_touch) {
        watch_touch(true);
        esp_pm_lock_release(s_no_sleep);
        woken = ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(TOUCH_WAKES_MS));
        esp_pm_lock_acquire(s_no_sleep);
        watch_touch(false);
        between = read_now();
        t1 = now_ms();
    }
    if (!woken) {
        deeper = true;
        board_touch_sleep(true);
        card = board_sd_sleep(true);
        ESP_LOGI(TAG, "touch%s off: the BOOT button wakes", card ? " and card" : "");
        esp_pm_lock_release(s_no_sleep);
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        esp_pm_lock_acquire(s_no_sleep);
    }

    const pl_reading_t after = deeper ? read_now() : between;
    const uint32_t t2 = now_ms();
    if (deeper) {
        board_touch_sleep(false);
        if (card && !board_sd_sleep(false)) td_post(TD_EVT_SD_REMOVED, NULL, 0);
    }
    board_display_tick(true);
    board_display_unlock();
    xEventGroupSetBits(s_flags, AWAKE);
    if (s_touched) ui_wake_by_touch();
    ESP_LOGI(TAG, "awake again");
    char line[160];
    if (pl_slept("light sleep,touch on,off", &before, &between, t1 - t0, line, sizeof line)) power_log_write(line);
    if (deeper && pl_slept("light sleep,touch off,off", &between, &after, t2 - t1, line, sizeof line)) power_log_write(line);
}

bool power_enter(void)
{
    atomic_fetch_add(&s_guests, 1);         /* first this, then the look: sleep_now does it the other way round */
    if (!s_ready || (xEventGroupGetBits(s_flags) & AWAKE)) return false;
    xTaskNotifyGive(s_task);
    xEventGroupWaitBits(s_flags, AWAKE, pdFALSE, pdTRUE, portMAX_DELAY);
    return true;
}

void power_leave(void) { atomic_fetch_sub(&s_guests, 1); }

bool power_rest(void) { return s_ready && !(xEventGroupGetBits(s_flags) & AWAKE); }
void power_work(bool on)
{
    if (!on) { atomic_fetch_sub(&s_work, 1); return; }
    for (;;) {
        atomic_fetch_add(&s_work, 1);       /* first this, then the look, as above */
        if (!power_rest()) return;
        atomic_fetch_sub(&s_work, 1);
        xEventGroupWaitBits(s_flags, AWAKE, pdFALSE, pdTRUE, portMAX_DELAY);
    }
}

static _Atomic bool s_plugged = true;
bool power_plugged(void) { return s_plugged; }

static void power_task(void *arg)
{
    (void)arg;
    pr_t rule = { 0 };
    bool batt = false;
    uint32_t n = 0;
    awake_t *usb = NULL;
    char who[80] = "", was[80] = "";
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        const bool dark = ui_is_dark();
        const deck_state_t st = app_state_get();
        if (!dark && ++n % 5) { rule.quiet = false; continue; }         /* the gauge is asked every 5 s, in the dark every second */
        board_battery_t b = { 0 };
        const bool known = board_battery_read(&b);
        batt = pr_on_battery(batt, known, b.on_battery, b.charging, dark);
        s_plugged = !batt;
        if (!dark || ++n % 5 == 0) log_awake(st, dark, &b, batt);
        awake_keep(&usb, "USB", uc_plugged());              /* whatever is plugged in wouldn't survive; nobody else knows */
        awake_names(who, sizeof who);
        if (dark && batt && strcmp(who, was)) ESP_LOGI(TAG, "kept awake by: %s", who[0] ? who : "nobody");
        strcpy(was, who);
        const pr_in_t in = {
            .dark = dark, .on_battery = batt,
            .held = who[0] != 0, .waiting = st != DECK_STOPPED && st != DECK_PLAYING && st != DECK_RECORDING, .radio = bt_core_up(),
        };
        switch (pr_next(&rule, &in, now_ms())) {
        case PR_AWAKE:     break;
        case PR_LET_GO:    td_post(TD_EVT_POWER_LET_GO, NULL, 0); break;       /* the event loop does it: it owns the state */
        case PR_RADIO_OFF: td_post(TD_EVT_POWER_RADIO_OFF, NULL, 0); break;
        case PR_SLEEP:
            log_awake(st, dark, &b, false);                 /* that stretch ends here */
            sleep_now();
            rule.quiet = false;
            break;
        }
    }
}

#if defined(ESP_PLATFORM) && !defined(TD_APP)
#include "esp_attr.h"
/* ESP-IDF 6.1.1 sets the speed of flash and PSRAM anew each time the processor's speed changes, although it stays the same down to 80 MHz. It shuts
 * both off for that and, on the S31, lets the other core run on: if that one wants something from there just then, both hang until the watchdog
 * restarts the board. So it is done only where the speed does change: for light sleep, when the other core stands still. */
void __real_mspi_timing_change_speed_mode_cache_safe(bool down);
void __wrap_mspi_timing_change_speed_mode_cache_safe(bool down);
void IRAM_ATTR __wrap_mspi_timing_change_speed_mode_cache_safe(bool down)
{
    static DRAM_ATTR bool s_down;           /* it starts at full speed */
    if (down == s_down) return;
    __real_mspi_timing_change_speed_mode_cache_safe(down);
    s_down = down;
}
#endif

void power_init(void)
{
    s_flags = xEventGroupCreate();
    if (!s_flags) return;
    xEventGroupSetBits(s_flags, AWAKE);
    if (esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "deck", &s_no_sleep) != ESP_OK || esp_pm_lock_acquire(s_no_sleep) != ESP_OK) return;
    const esp_pm_config_t cfg = { .max_freq_mhz = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ, .min_freq_mhz = 80, .light_sleep_enable = true };
    const esp_err_t e = esp_pm_configure(&cfg);
    if (e != ESP_OK) { ESP_LOGE(TAG, "power management: %s", esp_err_to_name(e)); return; }
    gpio_install_isr_service(0);            /* the buttons may have done it already */
    esp_sleep_enable_gpio_wakeup();
#ifndef TD_HEADLESS                       /* without a screen it is never dark, so it never sleeps: nothing to watch for */
    s_ready = xTaskCreatePinnedToCore(power_task, "power", 4096, NULL, 2, &s_task, 0) == pdPASS;
#endif
}
