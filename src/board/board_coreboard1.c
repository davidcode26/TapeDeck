/*
 * Espressif ESP32-S31-Function-CoreBoard-1: the module, an ES8311 codec with one microphone and a speaker amplifier, Ethernet (not
 * used here), a USB Type-A socket, an RGB LED and the BOOT button. No display, no touch, no card slot, no clock chip, no battery.
 *   the screen: in memory, seen and touched through the console (board/headless.h)
 *   the card:   a memory stick in the USB socket (board/usb_stick.h); it shares the port with USB microphones and speakers,
 *               so those need a hub, and must be plugged in after the deck has started
 * Pins: Espressif's board definition (esp-board-manager, esp_boards/esp32_s31_function_coreboard_1), which marks the codec's
 * I2C and MCLK pins as not confirmed. So they are found out here: it is one of GPIO 50 to 52 each.
 */
#ifdef TAPEDECK_BOARD_COREBOARD1
#ifndef TD_HEADLESS
#error "The Function-CoreBoard-1 has no display: build it with -DTD_HEADLESS=1 (platformio.ini, env:coreboard1)"
#endif
#include "board/board.h"
#include "board/headless.h"
#include "board/usb_stick.h"
#include "app/app_events.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "esp_codec_dev_defaults.h"
#include "esp_log.h"
#include "esp_timer.h"
#include <stdatomic.h>
#include "esp_lvgl_port.h"
#include "iot_button.h"
#include "button_gpio.h"
#include "led_strip.h"
#include "net/net_wifi.h"

static const char *TAG = "board";

#define PIN_I2S_BCLK   GPIO_NUM_53
#define PIN_I2S_DIN    GPIO_NUM_54      /* from the codec's ADC */
#define PIN_I2S_WS     GPIO_NUM_55
#define PIN_I2S_DOUT   GPIO_NUM_56      /* to the codec's DAC */
#define PIN_AMP        GPIO_NUM_57      /* high = speaker amplifier on */
#define PIN_RGB_LED    GPIO_NUM_60      /* one WS2812 */
#define PIN_BOOT_KEY   GPIO_NUM_61      /* low = pressed */
#define ES8311_ADDR    0x18
#define STICK_WAIT_MS  6000             /* a stick takes a second or two to answer after power */

const char *board_name(void) { return "ESP32-S31-Function-CoreBoard-1"; }

/* ---- the screen ---- */
esp_err_t board_display_start(void)             { return headless_start(); }
void      board_display_turn(bool upright)      { headless_turn(upright); }
bool      board_display_lock(uint32_t t)        { return lvgl_port_lock(t); }
void      board_display_unlock(void)            { lvgl_port_unlock(); }
void      board_backlight(bool on)              { (void)on; }
/* no battery, so it never sleeps */
void      board_panel(bool on)                  { (void)on; }
void      board_display_tick(bool on)           { (void)on; }
int       board_touch_int(void)                 { return -1; }
void      board_touch_sleep(bool on)            { (void)on; }

/* ---- the card ---- */
bool      board_sd_sleep(bool on)               { return !on; }
esp_err_t board_sd_mount(void)                  { return usb_stick_mount(BOARD_SD_ROOT, BOARD_SD_FILES, STICK_WAIT_MS); }

/* ---- speaker and microphone (ES8311 + NS4150B) ---- */
static i2c_master_bus_handle_t s_i2c;
static int                     s_mclk = GPIO_NUM_NC;

/* Which two of the three pins the codec answers at; the third is its clock */
static bool codec_bus(void)
{
    static const uint8_t pins[][3] = { { 51, 50, 52 }, { 51, 52, 50 }, { 50, 51, 52 }, { 52, 51, 50 }, { 50, 52, 51 }, { 52, 50, 51 } };      /* SDA, SCL, MCLK */
    if (s_i2c) return true;
    for (size_t i = 0; i < sizeof pins / sizeof *pins; i++) {
        const i2c_master_bus_config_t cfg = {
            .i2c_port = I2C_NUM_0, .sda_io_num = pins[i][0], .scl_io_num = pins[i][1], .clk_source = I2C_CLK_SRC_DEFAULT,
            .glitch_ignore_cnt = 7, .flags.enable_internal_pullup = true,
        };
        if (i2c_new_master_bus(&cfg, &s_i2c) != ESP_OK) { s_i2c = NULL; continue; }
        if (i2c_master_probe(s_i2c, ES8311_ADDR, 50) == ESP_OK) {
            s_mclk = pins[i][2];
            ESP_LOGI(TAG, "codec: SDA %d, SCL %d, so MCLK %d", pins[i][0], pins[i][1], pins[i][2]);
            return true;
        }
        i2c_del_master_bus(s_i2c);
        s_i2c = NULL;
    }
    ESP_LOGE(TAG, "the codec doesn't answer");
    return false;
}

void board_amp_off(void) { gpio_set_level(PIN_AMP, 0); }

/* The longest the speaker's I2S went between two of its interrupts (10 ms is right), for the stutter hunt: spk_out.c asks */
static _Atomic uint32_t s_tx_gap;
static int64_t s_tx_last;
static bool on_tx_sent(i2s_chan_handle_t h, i2s_event_data_t *e, void *u)
{
    (void)h; (void)e; (void)u;
    const int64_t now = esp_timer_get_time();
    const uint32_t gap = s_tx_last ? (uint32_t)(now - s_tx_last) : 0;
    s_tx_last = now;
    if (gap > s_tx_gap) s_tx_gap = gap;
    return false;
}
uint32_t board_i2s_gap_ms(void) { return atomic_exchange(&s_tx_gap, 0) / 1000; }

/* Silence while a song plays on (2027-01-01): has the codec lost its settings, is the amplifier off? 00 is 80 while it runs, 0D 01, 12 00,
 * 31 00 (60: muted), 32 the volume (BF: as it is) */
void board_codec_look(char *out, size_t n)
{
    static const uint8_t regs[] = { 0x00, 0x01, 0x02, 0x06, 0x09, 0x0A, 0x0D, 0x0E, 0x12, 0x13, 0x14, 0x31, 0x32, 0x37, 0xFD };
    gpio_input_enable(PIN_AMP);                             /* what is on the pin, not what was asked for */
    size_t at = (size_t)snprintf(out, n, "amplifier %d;", gpio_get_level(PIN_AMP));
    for (size_t i = 0; i < sizeof regs && at + 12 < n; i++) {
        int v = -1;
        const int e = esp_codec_dev_read_reg(board_codec(), regs[i], &v);
        at += (size_t)(e ? snprintf(out + at, n - at, " %02X ??", regs[i]) : snprintf(out + at, n - at, " %02X %02X", regs[i], v & 0xFF));
    }
}

esp_codec_dev_handle_t board_codec(void)
{
    static esp_codec_dev_handle_t dev;
    static bool tried;
    if (dev || tried) return dev;
    tried = true;
    if (!codec_bus()) return NULL;
    i2s_chan_handle_t tx = NULL, rx = NULL;
    i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan.auto_clear = true;
    chan.dma_desc_num = 4;                                  /* 40 ms at 48 kHz, each way: 15 KB less inside the chip than 80 took */
    chan.dma_frame_num = 480;
    if (i2s_new_channel(&chan, &tx, &rx) != ESP_OK) return NULL;
    const i2s_std_config_t std = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(16000),       /* esp_codec_dev_open sets the real rate */
        .slot_cfg = I2S_STD_PHILIP_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = { .mclk = s_mclk, .bclk = PIN_I2S_BCLK, .ws = PIN_I2S_WS, .dout = PIN_I2S_DOUT, .din = PIN_I2S_DIN },
    };
    const i2s_event_callbacks_t cbs = { .on_sent = on_tx_sent };
    if (i2s_channel_init_std_mode(tx, &std) != ESP_OK || i2s_channel_init_std_mode(rx, &std) != ESP_OK ||
        i2s_channel_register_event_callback(tx, &cbs, NULL) != ESP_OK ||
        i2s_channel_enable(tx) != ESP_OK || i2s_channel_enable(rx) != ESP_OK) {
        i2s_del_channel(tx);
        i2s_del_channel(rx);
        return NULL;
    }
    ESP_LOGI(TAG, "the codec's I2S was opened on core %d: its interrupt is there", (int)xPortGetCoreID());
    audio_codec_i2s_cfg_t i2s_cfg = { .port = I2S_NUM_0, .tx_handle = tx, .rx_handle = rx };
    audio_codec_i2c_cfg_t i2c_cfg = { .port = I2C_NUM_0, .addr = ES8311_CODEC_DEFAULT_ADDR, .bus_handle = s_i2c };
    const audio_codec_data_if_t *data_if = audio_codec_new_i2s_data(&i2s_cfg);
    const audio_codec_ctrl_if_t *ctrl_if = audio_codec_new_i2c_ctrl(&i2c_cfg);
    const audio_codec_gpio_if_t *gpio_if = audio_codec_new_gpio();
    if (!data_if || !ctrl_if || !gpio_if) return NULL;
    es8311_codec_cfg_t codec = {
        .ctrl_if = ctrl_if,
        .gpio_if = gpio_if,
        .codec_mode = ESP_CODEC_DEV_WORK_MODE_BOTH,
        .pa_pin = PIN_AMP,
        .use_mclk = true,
        .hw_gain = { .pa_voltage = 5.0f, .codec_dac_voltage = 3.3f },
        .no_dac_ref = true,                                 /* the one microphone on the left, nothing on the right */
    };
    const audio_codec_if_t *codec_if = es8311_codec_new(&codec);
    if (!codec_if) return NULL;
    esp_codec_dev_cfg_t cfg = { .dev_type = ESP_CODEC_DEV_TYPE_IN_OUT, .codec_if = codec_if, .data_if = data_if };
    return dev = esp_codec_dev_new(&cfg);
}

/* ---- the one button, BOOT: short PLAY / pause / resume, long STOP when it is let go; held for 3 s it forgets every saved Wi-Fi network, and the
 * light flashes white when that is done. Without a network the deck makes its own, so it can be brought into another one without the old one ---- */
#define FORGET_MS 3000
static bool s_forgot;                                       /* this press did it: no STOP when it ends. Both on the button's timer */
static void flash_led(void);
static void btn_down(void *h, void *arg)  { (void)h; (void)arg; s_forgot = false; }
static void btn_held(void *h, void *arg)
{
    (void)h; (void)arg;
    s_forgot = true;
    net_forget_all();
    ESP_LOGW(TAG, "BOOT held: every saved Wi-Fi network is forgotten");
    flash_led();
}
static void btn_short(void *h, void *arg) { (void)h; (void)arg; td_key(TD_KEY_TOGGLE, false); }
static void btn_long(void *h, void *arg)  { (void)h; (void)arg; if (!s_forgot) td_key(TD_KEY_STOP, true); }

void board_buttons_init(void)
{
    const button_config_t cfg = { 0 };
    const button_gpio_config_t gpio = { .gpio_num = PIN_BOOT_KEY, .active_level = 0 };
    button_handle_t b = NULL;
    if (iot_button_new_gpio_device(&cfg, &gpio, &b) != ESP_OK) { ESP_LOGW(TAG, "BOOT button unavailable"); return; }
    iot_button_register_cb(b, BUTTON_SINGLE_CLICK, NULL, btn_short, NULL);
    iot_button_register_cb(b, BUTTON_PRESS_DOWN, NULL, btn_down, NULL);
    iot_button_register_cb(b, BUTTON_LONG_PRESS_UP, NULL, btn_long, NULL);
    button_event_args_t held = { .long_press.press_time = FORGET_MS };
    iot_button_register_cb(b, BUTTON_LONG_PRESS_START, &held, btn_held, NULL);
}

bool board_has_volume_keys(void) { return false; }

/* ---- the RGB LED: REC red ---- */
static led_strip_handle_t s_led;
static SemaphoreHandle_t s_led_lock;                        /* the screen's task and the flashes' timer */
static esp_timer_handle_t s_flash;
static int  s_flashes;                                      /* so many changes are left; until then the lamp waits */
static bool s_led_on;
static void lamp(void);
static void flash_step(void *arg)
{
    (void)arg;
    xSemaphoreTake(s_led_lock, portMAX_DELAY);
    if (s_flashes && --s_flashes) {
        if (s_flashes & 1) { led_strip_set_pixel(s_led, 0, 0x40, 0x40, 0x40); led_strip_refresh(s_led); } else led_strip_clear(s_led);
    } else { esp_timer_stop(s_flash); lamp(); }
    xSemaphoreGive(s_led_lock);
}
static void flash_led(void)                                 /* white, five times */
{
    if (!s_flash) return;
    xSemaphoreTake(s_led_lock, portMAX_DELAY);
    s_flashes = 11;
    xSemaphoreGive(s_led_lock);
    esp_timer_stop(s_flash);
    esp_timer_start_periodic(s_flash, 150 * 1000);
}

esp_err_t board_rec_led_init(void)
{
    const led_strip_config_t strip = { .strip_gpio_num = PIN_RGB_LED, .max_leds = 1, .led_model = LED_MODEL_WS2812,
                                       .color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB };
    const led_strip_rmt_config_t rmt = { .resolution_hz = 10 * 1000 * 1000 };
    const esp_err_t e = led_strip_new_rmt_device(&strip, &rmt, &s_led);
    if (e != ESP_OK) { s_led = NULL; return e; }
    s_led_lock = xSemaphoreCreateMutex();
    if (!s_led_lock) { s_led = NULL; return ESP_ERR_NO_MEM; }
    if (esp_timer_create(&(esp_timer_create_args_t){ .callback = flash_step, .name = "flash" }, &s_flash) != ESP_OK) s_flash = NULL;
    return led_strip_clear(s_led);
}

static bool s_led_blue;
void board_rec_led_blue(bool blue) { s_led_blue = blue; }
static void lamp(void)                                      /* lock held */
{
    const bool on = s_led_on;
    if (on && s_led_blue) { led_strip_set_pixel(s_led, 0, 0x04, 0x10, 0x40); led_strip_refresh(s_led); }      /* Bluetooth's blue, as dim as the red */
    else if (on) { led_strip_set_pixel(s_led, 0, 0x40, 0x00, 0x00); led_strip_refresh(s_led); }     /* red alone: with a little green and blue in it, it looked pink */
    else led_strip_clear(s_led);
}
void board_rec_led_set(bool on)
{
    if (!s_led) return;
    xSemaphoreTake(s_led_lock, portMAX_DELAY);
    s_led_on = on;
    if (!s_flashes) lamp();                                  /* else when the flashes are over */
    xSemaphoreGive(s_led_lock);
}

bool board_rtc_read(struct tm *out) { (void)out; return false; }             /* no clock chip */
bool board_rtc_write(const struct tm *t) { (void)t; return false; }
bool board_battery_read(board_battery_t *out) { (void)out; return false; }   /* no fuel gauge */
#endif
