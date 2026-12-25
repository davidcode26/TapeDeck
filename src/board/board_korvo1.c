/* Espressif ESP32-S31-Korvo-1: a thin wrapper around Espressif's BSP component. */
#ifdef TAPEDECK_BOARD_KORVO1
#include "board/board.h"
#include "app/app_events.h"
#include "board/es8389_duplex.h"
#include "bsp/esp-bsp.h"
#include "driver/gpio.h"
#include "iot_button.h"
#include "led_indicator.h"
#include "esp_log.h"

static const char *TAG = "board";
static led_indicator_handle_t s_led;

const char *board_name(void) { return "ESP32-S31-Korvo-1"; }

/* ---- display, SD, speaker ---- */
esp_err_t board_display_start(void)
{
    bsp_display_cfg_t cfg = {           /* bsp_display_start()'s own, with a larger stack */
        .lvgl_port_cfg = ESP_LVGL_PORT_INIT_CONFIG(),
        .buffer_size = BSP_LCD_H_RES * CONFIG_BSP_LCD_DRAW_BUF_HEIGHT,
#if CONFIG_BSP_LCD_DRAW_BUF_DOUBLE
        .double_buffer = 1,
#endif
        .flags.buff_dma = true,
    };
    cfg.lvgl_port_cfg.task_stack = 12288;       /* the library and history screens read files */
    return bsp_display_start_with_config(&cfg) ? ESP_OK : ESP_FAIL;
}
bool      board_display_lock(uint32_t t)        { return bsp_display_lock(t); }
void      board_display_unlock(void)            { bsp_display_unlock(); }
void      board_backlight(bool on)              { (void)on; }       /* not switchable on this board */
/* no battery either, so it never sleeps */
void      board_panel(bool on)                  { (void)on; }
void      board_display_tick(bool on)           { (void)on; }
int       board_touch_int(void)                 { return -1; }
void      board_touch_sleep(bool on)            { (void)on; }
bool      board_sd_sleep(bool on)               { return !on; }
esp_err_t board_sd_mount(void)
{
    const esp_vfs_fat_sdmmc_mount_config_t mount = { .format_if_mount_failed = false, .max_files = BOARD_SD_FILES, .allocation_unit_size = 16 * 1024 };
    bsp_sdcard_cfg_t cfg = { .mount = &mount };
    return bsp_sdcard_sdmmc_mount(&cfg);
}
void      board_amp_off(void)                   { gpio_set_level(BSP_POWER_AMP_IO, 0); }
esp_codec_dev_handle_t board_codec(void)
{
    static esp_codec_dev_handle_t dev;
    if (dev || bsp_i2c_init() != ESP_OK) return dev;
    const es8389_pins_t pins = {
        .bclk = BSP_I2S_SCLK, .ws = BSP_I2S_LCLK, .dout = BSP_I2S_DOUT, .din = BSP_I2S_DSIN,
        .amp = BSP_POWER_AMP_IO, .i2s_port = CONFIG_BSP_I2S_NUM, .i2c_port = BSP_I2C_NUM,
    };
    return dev = es8389_duplex_new(&pins, bsp_i2c_get_handle());
}

/* ---- buttons --------------------------------------------------------------------
 *   PLAY (BSP "MODE")  short: PLAY / pause / resume   · long: STOP
 *   SET                short: REC                    · long: SPLIT track
 *   VOL+ / VOL−        short: speaker volume         · long: next / previous track
 *                                                      (the phone's while recording, ours while playing)
 */
typedef struct { td_key_t short_key, long_key; } btn_map_t;
static const btn_map_t k_map[BSP_BUTTON_NUM] = {
    [BSP_BUTTON_SET]  = { TD_KEY_REC,      TD_KEY_SPLIT },
    [BSP_BUTTON_MODE] = { TD_KEY_TOGGLE,   TD_KEY_STOP  },
    [BSP_BUTTON_VOLP] = { TD_KEY_VOL_UP,   TD_KEY_FF    },
    [BSP_BUTTON_VOLM] = { TD_KEY_VOL_DOWN, TD_KEY_REW   },
};

static void btn_short(void *h, void *arg) { (void)h; td_key(k_map[(int)(intptr_t)arg].short_key, false); }
static void btn_long(void *h, void *arg)  { (void)h; td_key(k_map[(int)(intptr_t)arg].long_key, true); }

void board_buttons_init(void)
{
    button_handle_t btns[BSP_BUTTON_NUM] = { 0 };
    int n = 0;
    if (bsp_iot_button_create(btns, &n, BSP_BUTTON_NUM) != ESP_OK) {
        ESP_LOGW(TAG, "buttons unavailable");
        return;
    }
    for (int i = 0; i < n && i < BSP_BUTTON_NUM; i++) {
        iot_button_register_cb(btns[i], BUTTON_SINGLE_CLICK, NULL, btn_short, (void *)(intptr_t)i);
        iot_button_register_cb(btns[i], BUTTON_LONG_PRESS_START, NULL, btn_long, (void *)(intptr_t)i);
    }
}

bool board_has_volume_keys(void) { return true; }

/* ---- RGB LED ---- */
esp_err_t board_rec_led_init(void)
{
    led_indicator_handle_t leds[BSP_LED_NUM];
    int n = 0;
    if (bsp_led_indicator_create(leds, &n, BSP_LED_NUM) != ESP_OK || n < 1) return ESP_FAIL;
    s_led = leds[0];
    led_indicator_set_rgb(s_led, 0x7FFF2A1E);       /* all LEDs (index 127), REC red #FF2A1E */
    led_indicator_set_on_off(s_led, false);
    return ESP_OK;
}

void board_rec_led_set(bool on)
{
    if (!s_led) return;
    if (on) led_indicator_set_rgb(s_led, 0x7FFF2A1E);
    led_indicator_set_on_off(s_led, on);
}

bool board_rtc_read(struct tm *out) { (void)out; return false; }             /* no clock chip */
bool board_rtc_write(const struct tm *t) { (void)t; return false; }
bool board_battery_read(board_battery_t *out) { (void)out; return false; }   /* no fuel gauge */
#endif
