/*
 * Waveshare ESP32-S31-Touch-LCD-4.3C.
 * Pins, LCD timings and polarities: Waveshare's waveshare_boards component
 * (boards/esp32_s31_touch_lcd_4_3c, Apache-2.0), checked against the board schematic.
 */
#ifdef TAPEDECK_BOARD_WS43C
#include "board/turn.h"
#include "board/board.h"
#include "app/app_events.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/i2s_types.h"
#include "driver/ledc.h"
#include "driver/sdmmc_host.h"
#include "sdmmc_cmd.h"
#include "esp_vfs_fat.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_lcd_touch_gt911.h"
#include "esp_lvgl_port.h"
#include "board/es8389_duplex.h"
#include "iot_button.h"
#include "button_gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "board";

#define LCD_W 800
#define LCD_H 480

#define PIN_I2C_SDA    GPIO_NUM_0
#define PIN_I2C_SCL    GPIO_NUM_1
#define PIN_TOUCH_INT  GPIO_NUM_2
#define PIN_TOUCH_RST  GPIO_NUM_46
#define PIN_BACKLIGHT  GPIO_NUM_47      /* PWM into the boost converter's feedback: low = bright */
#define PIN_LCD_PCLK   GPIO_NUM_40
#define PIN_LCD_DE     GPIO_NUM_43
#define PIN_LCD_HSYNC  GPIO_NUM_44
#define PIN_LCD_VSYNC  GPIO_NUM_45
#define PIN_I2S_BCLK   GPIO_NUM_37      /* no MCLK line: the ES8389 clocks itself from BCLK */
#define PIN_I2S_WS     GPIO_NUM_38
#define PIN_I2S_DOUT   GPIO_NUM_39
#define PIN_I2S_DIN    GPIO_NUM_42
#define PIN_AMP        GPIO_NUM_57      /* high = speaker amplifier on */
#define PIN_SD_POWER   GPIO_NUM_56      /* low = card powered */
#define PIN_USER_LED   GPIO_NUM_55      /* LED to 3V3: low = lit */
#define PIN_BOOT_KEY   GPIO_NUM_61      /* low = pressed */

#define BQ27220_ADDR       0x55
#define BQ27220_VOLTAGE    0x08         /* mV */
#define BQ27220_CURRENT    0x0C         /* signed mA, positive while charging */
#define BQ27220_LEFT       0x10         /* mAh */
#define BQ27220_COUNT      0x22         /* raw coulomb count, mAh */
#define BQ27220_SOC        0x2C         /* % */

#define PCF85063_ADDR      0x51
#define PCF85063_CONTROL1  0x00         /* bit 5 stop, bit 1 12-hour, bit 0 crystal load 12.5 pF */
#define PCF85063_SECONDS   0x04         /* seconds (bit 7: the clock has stopped), min, h, day, weekday, month, year */

static i2c_master_bus_handle_t s_i2c;

const char *board_name(void) { return "Waveshare ESP32-S31-Touch-LCD-4.3C"; }

static esp_err_t i2c_init(void)
{
    if (s_i2c) return ESP_OK;
    const i2c_master_bus_config_t cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = PIN_I2C_SDA,
        .scl_io_num = PIN_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    return i2c_new_master_bus(&cfg, &s_i2c);
}

/* ---- display ------------------------------------------------------------------------ */
static esp_err_t backlight_init(void)
{
    const ledc_timer_config_t timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_10_BIT,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = 5000,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_RETURN_ON_ERROR(ledc_timer_config(&timer), TAG, "backlight timer");
    const ledc_channel_config_t ch = {
        .gpio_num = PIN_BACKLIGHT,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .timer_sel = LEDC_TIMER_0,
        .duty = 0,                      /* dark until the first frame is ready */
        .flags.output_invert = 1,
    };
    return ledc_channel_config(&ch);
}

void board_backlight(bool on)
{
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, on ? 1024 : 0);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

/* The framebuffers and the LVGL display are ours, so the panel driver can go and come back. While it exists
 * it keeps the chip from sleeping and memory busy at 26 million pixels a second. */
static esp_lcd_panel_handle_t s_panel;
static void                  *s_fb[2];
static lv_display_t          *s_disp;
static SemaphoreHandle_t      s_vsync;
static uint16_t              *s_up;                          /* upright, LVGL draws stripes here, and they are turned into the framebuffer that isn't shown */
static uint32_t               s_up_n;
static bool                   s_turned;
static int                    s_shown;

static bool IRAM_ATTR on_vsync(esp_lcd_panel_handle_t p, const esp_lcd_rgb_panel_event_data_t *e, void *arg)
{
    (void)p; (void)e; (void)arg;
    BaseType_t hp = pdFALSE;
    xSemaphoreGiveFromISR(s_vsync, &hp);
    return hp == pdTRUE;
}

static esp_err_t lcd_new(esp_lcd_panel_handle_t *panel)
{
    const esp_lcd_rgb_panel_config_t cfg = {
        .clk_src = LCD_CLK_SRC_DEFAULT,
        .data_width = 16,
        .in_color_format = LCD_COLOR_FMT_RGB565,
        .num_fbs = 2,
        .user_fbs = { s_fb[0], s_fb[1] },
        .dma_burst_size = 128,
        .hsync_gpio_num = PIN_LCD_HSYNC,
        .vsync_gpio_num = PIN_LCD_VSYNC,
        .de_gpio_num = PIN_LCD_DE,
        .pclk_gpio_num = PIN_LCD_PCLK,
        .disp_gpio_num = GPIO_NUM_NC,
        .data_gpio_nums = { 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 33, 34, 35, 36 },
        .timings = {
            .pclk_hz = 26 * 1000 * 1000,
            .h_res = LCD_W,
            .v_res = LCD_H,
            .hsync_pulse_width = 4, .hsync_back_porch = 8, .hsync_front_porch = 8,
            .vsync_pulse_width = 4, .vsync_back_porch = 8, .vsync_front_porch = 8,
            .flags.pclk_active_neg = true,
        },
        .flags.fb_in_psram = 1,
    };
    const esp_lcd_rgb_panel_event_callbacks_t cb = { .on_vsync = on_vsync };
    ESP_RETURN_ON_ERROR(esp_lcd_new_rgb_panel(&cfg, panel), TAG, "RGB panel");
    ESP_RETURN_ON_ERROR(esp_lcd_rgb_panel_register_event_callbacks(*panel, &cb, NULL), TAG, "vsync");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(*panel), TAG, "panel reset");
    return esp_lcd_panel_init(*panel);
}

/* LVGL has drawn a whole screen into one of the two buffers: show it, and wait until the other is free */
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    (void)a;
    if (s_panel && lv_display_flush_is_last(d)) {
        s_shown = px == s_fb[1];
        esp_lcd_panel_draw_bitmap(s_panel, 0, 0, LCD_W, LCD_H, px);
        xSemaphoreTake(s_vsync, 0);
        xSemaphoreTake(s_vsync, pdMS_TO_TICKS(100));
    }
    lv_display_flush_ready(d);
}
static void flush_up(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    if (s_panel) turn_put(a, px, s_fb[!s_shown], LCD_W, LCD_H);
    flush(d, a, s_fb[!s_shown]);
}
static void sync_up(lv_display_t *d, const lv_area_t *a) { turn_copy(a, s_fb[s_shown], s_fb[!s_shown], LCD_W, LCD_H); lv_display_sync_ready(d); }

void board_display_turn(bool upright)
{
    if (!s_disp || upright == s_turned) return;
    if (upright && !s_up && !(s_up = turn_stripe(LCD_H, &s_up_n))) { ESP_LOGE(TAG, "no memory to turn the display"); return; }
    s_turned = upright;
    if (upright) lv_display_set_buffers(s_disp, s_up, NULL, s_up_n, LV_DISPLAY_RENDER_MODE_PARTIAL);
    else lv_display_set_buffers(s_disp, s_fb[!s_shown], s_fb[s_shown], LCD_W * LCD_H * 2, LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(s_disp, upright ? flush_up : flush);
    lv_display_set_sync_cb(s_disp, upright ? sync_up : NULL);
    lv_display_set_rotation(s_disp, upright ? LV_DISPLAY_ROTATION_90 : LV_DISPLAY_ROTATION_0);
}

static void redraw(lv_event_t *e) { (void)e; lvgl_port_task_wake(LVGL_PORT_EVENT_DISPLAY, NULL); }

void board_panel(bool on)
{
    if (on == (s_panel != NULL)) return;
    if (on) {
        if (lcd_new(&s_panel) != ESP_OK) { ESP_LOGE(TAG, "the display didn't come back"); return; }
        lv_display_enable_invalidation(s_disp, true);
        lv_obj_invalidate(lv_display_get_screen_active(s_disp));
    } else {
        lv_display_enable_invalidation(s_disp, false);
        esp_lcd_panel_del(s_panel);
        s_panel = NULL;
    }
}

/* LVGL's time, read from the chip's clock when LVGL asks. The port's own way is a timer every 5 ms that takes a mutex the
 * drawing task holds for as long as it handles a touch, a whole scroll's work: the timer's task (priority 22) waited for
 * it, so the drawing task ran at 22 meanwhile, above the speaker's task, and the sound ran dry for 80 to 100 ms */
static uint32_t lvgl_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }
void board_display_tick(bool on) { lv_timer_enable(on); }       /* what the port's stop and resume did, without its timer */

/* The GT911 samples INT when reset is released: low selects I2C address 0x5D. */
static void touch_reset(void)
{
    const gpio_config_t out = {
        .pin_bit_mask = BIT64(PIN_TOUCH_RST) | BIT64(PIN_TOUCH_INT),
        .mode = GPIO_MODE_OUTPUT,
    };
    gpio_config(&out);
    gpio_set_level(PIN_TOUCH_INT, 0);
    gpio_set_level(PIN_TOUCH_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(PIN_TOUCH_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_direction(PIN_TOUCH_INT, GPIO_MODE_INPUT);
    vTaskDelay(pdMS_TO_TICKS(60));
}

static esp_lcd_touch_handle_t s_touch;

static esp_err_t touch_new(esp_lcd_touch_handle_t *tp)
{
    ESP_RETURN_ON_ERROR(i2c_init(), TAG, "I2C bus");
    touch_reset();
    esp_lcd_panel_io_i2c_config_t io_cfg = ESP_LCD_TOUCH_IO_I2C_GT911_CONFIG();
    io_cfg.scl_speed_hz = 400000;
    if (i2c_master_probe(s_i2c, ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS, 100) != ESP_OK)
        io_cfg.dev_addr = ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS_BACKUP;
    esp_lcd_panel_io_handle_t io = NULL;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_i2c(s_i2c, &io_cfg, &io), TAG, "touch IO");
    const esp_lcd_touch_config_t cfg = {
        .x_max = LCD_W,
        .y_max = LCD_H,
        .rst_gpio_num = GPIO_NUM_NC,    /* reset above; a second reset could change the address */
        .int_gpio_num = GPIO_NUM_NC,    /* polled by LVGL */
    };
    return esp_lcd_touch_new_i2c_gt911(io, &cfg, tp);
}

esp_err_t board_display_start(void)
{
    lvgl_port_cfg_t port = ESP_LVGL_PORT_INIT_CONFIG();
    port.task_stack = 12288;                /* the library and history screens read files */
    ESP_RETURN_ON_ERROR(lvgl_port_init(&port), TAG, "LVGL port");
    ESP_RETURN_ON_ERROR(backlight_init(), TAG, "backlight");
    s_vsync = xSemaphoreCreateBinary();
    for (int i = 0; i < 2; i++) s_fb[i] = heap_caps_aligned_calloc(128, 1, LCD_W * LCD_H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA);
    ESP_RETURN_ON_FALSE(s_vsync && s_fb[0] && s_fb[1], ESP_ERR_NO_MEM, TAG, "framebuffers");
    ESP_RETURN_ON_ERROR(lcd_new(&s_panel), TAG, "LCD");

    lvgl_port_lock(0);
    lvgl_port_stop();                       /* its timer; that switches LVGL's own timers off too */
    lv_timer_enable(true);
    lv_tick_set_cb(lvgl_ms);
    lv_display_t *disp = s_disp = lv_display_create(LCD_W, LCD_H);
    if (disp) {
        lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
        lv_display_set_buffers(disp, s_fb[1], s_fb[0], LCD_W * LCD_H * 2, LV_DISPLAY_RENDER_MODE_FULL);    /* the panel starts with 0 */
        lv_display_set_flush_cb(disp, flush);
        lv_display_add_event_cb(disp, redraw, LV_EVENT_INVALIDATE_AREA, NULL);
        lv_display_add_event_cb(disp, redraw, LV_EVENT_REFR_REQUEST, NULL);
    }
    lvgl_port_unlock();
    ESP_RETURN_ON_FALSE(disp, ESP_FAIL, TAG, "LVGL display");

    /* what light sleep would otherwise let go of: light, card and amplifier switches, touch, buttons */
    static const uint8_t keep[] = { PIN_BACKLIGHT, PIN_SD_POWER, PIN_AMP, PIN_USER_LED, PIN_TOUCH_RST, PIN_TOUCH_INT, PIN_BOOT_KEY,
                                    PIN_I2C_SDA, PIN_I2C_SCL, 20, 21, 22, 23, 24, 25 };
    for (size_t i = 0; i < sizeof keep; i++) gpio_sleep_sel_dis(keep[i]);

    /* without touch the display still works, so report it and carry on */
    if (touch_new(&s_touch) == ESP_OK) {
        const lvgl_port_touch_cfg_t touch_cfg = { .disp = disp, .handle = s_touch };
        if (!lvgl_port_add_touch(&touch_cfg)) ESP_LOGE(TAG, "LVGL touch input failed");
    } else {
        s_touch = NULL;
        ESP_LOGE(TAG, "GT911 touch not found");
    }
    return ESP_OK;
}

int board_touch_int(void) { return s_touch ? PIN_TOUCH_INT : -1; }

/* 0.1 mA instead of 3.3 (datasheet, typical). INT low, then the command; INT high for 2 to 5 ms ends it. */
void board_touch_sleep(bool on)
{
    if (!s_touch) return;
    if (on) {
        gpio_set_level(PIN_TOUCH_INT, 0);
        gpio_set_direction(PIN_TOUCH_INT, GPIO_MODE_OUTPUT);
        esp_lcd_touch_enter_sleep(s_touch);
        vTaskDelay(pdMS_TO_TICKS(60));                       /* not to be woken sooner than 58 ms */
        return;
    }
    gpio_set_level(PIN_TOUCH_INT, 1);
    vTaskDelay(pdMS_TO_TICKS(4));
    gpio_set_level(PIN_TOUCH_INT, 0);
    gpio_set_direction(PIN_TOUCH_INT, GPIO_MODE_INPUT);
}

bool board_display_lock(uint32_t timeout_ms) { return lvgl_port_lock(timeout_ms); }
void board_display_unlock(void)              { lvgl_port_unlock(); }

/* ---- SD card ------------------------------------------------------------------------- */
static sdmmc_card_t *s_card;

esp_err_t board_sd_mount(void)
{
    const gpio_config_t pwr = { .pin_bit_mask = BIT64(PIN_SD_POWER), .mode = GPIO_MODE_OUTPUT };
    ESP_RETURN_ON_ERROR(gpio_config(&pwr), TAG, "SD power pin");
    gpio_set_level(PIN_SD_POWER, 0);
    vTaskDelay(pdMS_TO_TICKS(10));

    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SDMMC_HOST_SLOT_0;
    host.max_freq_khz = SDMMC_FREQ_HIGHSPEED;
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 4;
    slot.clk = GPIO_NUM_24;
    slot.cmd = GPIO_NUM_25;
    slot.d0 = GPIO_NUM_20;
    slot.d1 = GPIO_NUM_21;
    slot.d2 = GPIO_NUM_22;
    slot.d3 = GPIO_NUM_23;
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
    const esp_vfs_fat_sdmmc_mount_config_t mount = {
        .format_if_mount_failed = false,
        .max_files = BOARD_SD_FILES,
        .allocation_unit_size = 16 * 1024,
    };
    const esp_err_t e = esp_vfs_fat_sdmmc_mount(BOARD_SD_ROOT, &host, &slot, &mount, &s_card);
    if (e != ESP_OK) s_card = NULL;
    return e;
}

bool board_sd_sleep(bool on)
{
    if (!on) return board_sd_mount() == ESP_OK;
    if (!s_card || esp_vfs_fat_sdcard_unmount(BOARD_SD_ROOT, s_card) != ESP_OK) return false;
    s_card = NULL;
    for (int p = 20; p <= 25; p++) { gpio_reset_pin(p); gpio_set_pull_mode(p, GPIO_FLOATING); }     /* or it is fed through its lines */
    gpio_set_level(PIN_SD_POWER, 1);
    return true;
}

/* ---- speaker and microphones (ES8389 + NS4150B; the amplifier takes the left channel only) -------------- */
void board_amp_off(void) { gpio_set_level(PIN_AMP, 0); }

esp_codec_dev_handle_t board_codec(void)
{
    static esp_codec_dev_handle_t dev;
    if (dev || i2c_init() != ESP_OK) return dev;
    const es8389_pins_t pins = {
        .bclk = PIN_I2S_BCLK, .ws = PIN_I2S_WS, .dout = PIN_I2S_DOUT, .din = PIN_I2S_DIN,
        .amp = PIN_AMP, .i2s_port = I2S_NUM_0, .i2c_port = I2C_NUM_0,
    };
    return dev = es8389_duplex_new(&pins, s_i2c);
}

/* ---- the one usable button, BOOT: short PLAY / pause / resume, long STOP ----------------- */
static void btn_short(void *h, void *arg) { (void)h; (void)arg; td_key(TD_KEY_TOGGLE, false); }
static void btn_long(void *h, void *arg)  { (void)h; (void)arg; td_key(TD_KEY_STOP, true); }

void board_buttons_init(void)
{
    const button_config_t cfg = { 0 };
    const button_gpio_config_t gpio = { .gpio_num = PIN_BOOT_KEY, .active_level = 0, .enable_power_save = true };   /* no polling, and it wakes the chip */
    button_handle_t b = NULL;
    if (iot_button_new_gpio_device(&cfg, &gpio, &b) != ESP_OK) {
        ESP_LOGW(TAG, "BOOT button unavailable");
        return;
    }
    iot_button_register_cb(b, BUTTON_SINGLE_CLICK, NULL, btn_short, NULL);
    iot_button_register_cb(b, BUTTON_LONG_PRESS_START, NULL, btn_long, NULL);
}

bool board_has_volume_keys(void) { return false; }

/* ---- USER LED ---- */
esp_err_t board_rec_led_init(void)
{
    gpio_set_level(PIN_USER_LED, 1);
    const gpio_config_t cfg = { .pin_bit_mask = BIT64(PIN_USER_LED), .mode = GPIO_MODE_OUTPUT };
    return gpio_config(&cfg);
}

void board_rec_led_set(bool on) { gpio_set_level(PIN_USER_LED, !on); }
void board_rec_led_blue(bool blue) { (void)blue; }

/* ---- clock (PCF85063A, kept going by the coin cell) ---- */
static bool rtc_open(i2c_master_dev_handle_t *out)
{
    static i2c_master_dev_handle_t dev;
    if (!dev) {
        const i2c_device_config_t cfg = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = PCF85063_ADDR,
            .scl_speed_hz = 400000,
        };
        if (i2c_init() != ESP_OK || i2c_master_bus_add_device(s_i2c, &cfg, &dev) != ESP_OK) return false;
    }
    *out = dev;
    return true;
}

static int from_bcd(uint8_t v) { return (v >> 4) * 10 + (v & 15); }
static uint8_t to_bcd(int v) { return (uint8_t)(v / 10 << 4 | v % 10); }

bool board_rtc_read(struct tm *out)
{
    i2c_master_dev_handle_t dev;
    const uint8_t reg = PCF85063_SECONDS;
    uint8_t r[7];
    if (!rtc_open(&dev) || i2c_master_transmit_receive(dev, &reg, 1, r, sizeof r, 50) != ESP_OK) return false;
    if (r[0] & 0x80) return false;              /* no coin cell, or it ran down */
    *out = (struct tm){ .tm_sec = from_bcd(r[0]), .tm_min = from_bcd(r[1] & 0x7F), .tm_hour = from_bcd(r[2] & 0x3F),
                        .tm_mday = from_bcd(r[3] & 0x3F), .tm_mon = from_bcd(r[5] & 0x1F) - 1, .tm_year = 100 + from_bcd(r[6]) };
    return out->tm_mon >= 0 && out->tm_mon < 12 && out->tm_mday >= 1;
}

bool board_rtc_write(const struct tm *t)
{
    i2c_master_dev_handle_t dev;
    const uint8_t stop[] = { PCF85063_CONTROL1, 0x21 }, run[] = { PCF85063_CONTROL1, 0x01 };
    const uint8_t set[] = { PCF85063_SECONDS, to_bcd(t->tm_sec), to_bcd(t->tm_min), to_bcd(t->tm_hour), to_bcd(t->tm_mday),
                            (uint8_t)t->tm_wday, to_bcd(t->tm_mon + 1), to_bcd(t->tm_year % 100) };
    return rtc_open(&dev) && i2c_master_transmit(dev, stop, sizeof stop, 50) == ESP_OK &&
           i2c_master_transmit(dev, set, sizeof set, 50) == ESP_OK && i2c_master_transmit(dev, run, sizeof run, 50) == ESP_OK;
}

/* ---- battery (BQ27220) ---------------------------------------------------------------------
 * The gauge is powered by the battery itself, so it does not answer when none is connected. */
static bool gauge_word(i2c_master_dev_handle_t dev, uint8_t cmd, uint16_t *v)
{
    uint8_t raw[2];
    if (i2c_master_transmit_receive(dev, &cmd, 1, raw, sizeof raw, 50) != ESP_OK) return false;
    *v = (uint16_t)(raw[0] | raw[1] << 8);
    return true;
}

bool board_battery_read(board_battery_t *out)
{
    static i2c_master_dev_handle_t dev;
    if (i2c_init() != ESP_OK || i2c_master_probe(s_i2c, BQ27220_ADDR, 50) != ESP_OK) return false;
    if (!dev) {
        const i2c_device_config_t cfg = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = BQ27220_ADDR,
            .scl_speed_hz = 400000,
        };
        if (i2c_master_bus_add_device(s_i2c, &cfg, &dev) != ESP_OK) return false;
    }
    uint16_t mv, ma, soc, left = 0, count = 0;
    if (!gauge_word(dev, BQ27220_VOLTAGE, &mv) || !gauge_word(dev, BQ27220_CURRENT, &ma) ||
        !gauge_word(dev, BQ27220_SOC, &soc) || mv < 2500 || soc > 100)
        return false;
    gauge_word(dev, BQ27220_LEFT, &left);
    gauge_word(dev, BQ27220_COUNT, &count);
    out->mv = mv;
    out->ma = -(int16_t)ma;
    out->left_mah = left;
    out->count = count;
    out->percent = (uint8_t)soc;
    out->charging = (int16_t)ma > 10;
    /* No pin tells the processor about USB or DC power (schematic: VBUS goes to the charger, the
     * USB-serial chip and Q11). But Q11 switches the battery's boost converter off while VBUS is
     * there, so then the battery supplies nothing, even when it is full. */
    out->on_battery = (int16_t)ma < -20;
    return true;
}
#endif
