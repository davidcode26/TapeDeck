#include "app/led.h"
#include "board/board.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#ifdef TAPEDECK_BOARD_COREBOARD1
#include "board/usb_stick.h"
#include "esp_system.h"
#endif

static SemaphoreHandle_t s_lock;                 /* NULL: no LED */
static esp_timer_handle_t s_flash;
static int     s_left;                           /* so many halves of the flashes are to come */
static int32_t s_wants[LED_WHOS], s_shown;

static void want(led_who_t who, int32_t rgb)     /* lock held */
{
    s_wants[who] = rgb;
    int32_t to = LED_DARK;
    for (int i = 0; i < LED_WHOS; i++) if (s_wants[i] != LED_FREE) { to = s_wants[i]; break; }
    if (to == s_shown) return;
    s_shown = to;
    board_rec_led(to);
}

void led_want(led_who_t who, int32_t rgb)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    want(who, rgb);
    xSemaphoreGive(s_lock);
}

static void flash_step(void *arg)
{
    (void)arg;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_left) s_left--;
    want(LED_FLASHES, !s_left ? LED_FREE : s_left & 1 ? LED_WHITE : LED_DARK);
    if (!s_left) esp_timer_stop(s_flash);
    xSemaphoreGive(s_lock);
}

void led_flash(int ms)
{
    if (!s_flash) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_left = 10;
    want(LED_FLASHES, LED_DARK);                 /* the first is seen as one, whatever was there */
    esp_timer_stop(s_flash);
    esp_timer_start_periodic(s_flash, ms * 1000);
    xSemaphoreGive(s_lock);
}

/* The run before this one didn't end as it should: it crashed, hung, or the power dipped. Not after it was switched on, flashed, or began anew by itself */
static void flash_dirty(void)
{
#ifdef TAPEDECK_BOARD_COREBOARD1
    const esp_reset_reason_t why = esp_reset_reason();
    const char *what = NULL;
    switch (why) {
    case ESP_RST_PANIC: case ESP_RST_CPU_LOCKUP:                       what = "a crash"; break;
    case ESP_RST_INT_WDT: case ESP_RST_TASK_WDT: case ESP_RST_WDT:     what = "the watchdog, something hung"; break;
    case ESP_RST_BROWNOUT: case ESP_RST_PWR_GLITCH:                    what = "the power, which dipped"; break;
    default: break;
    }
    if (!what) { ESP_LOGI("led", "a clean start (reset reason %d)", (int)why); return; }
    ESP_LOGW("led", "what ended the run before this one was %s (reset reason %d): the LED flashes white, slowly", what, (int)why);
    led_flash(400);
#endif
}

void led_init(void)
{
    for (int i = 0; i < LED_WHOS; i++) s_wants[i] = LED_FREE;
    s_shown = LED_DARK;
    if (board_rec_led_init() != ESP_OK || !(s_lock = xSemaphoreCreateMutex())) { ESP_LOGW("led", "no LED"); return; }
    const esp_timer_create_args_t a = { .callback = flash_step, .name = "flash" };
    if (esp_timer_create(&a, &s_flash) != ESP_OK) s_flash = NULL;
    flash_dirty();
}

void led_stick(void)
{
#ifdef TAPEDECK_BOARD_COREBOARD1
    static uint8_t n;
    led_want(LED_STICK, usb_stick_there() ? LED_FREE : ++n / 4 % 2 ? LED_DIM_GREEN : LED_DARK);      /* a second each */
#endif
}
