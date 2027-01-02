/*
 * The wires to an MA12070P. It has an I2S port and an I2C port of its own: at 48 kHz it runs only from a bit clock of 64 x fs (datasheet
 * V1.1, table 8-11), and the codec's has 32 x fs. Both I2S ports divide the same crystal by the same numbers, so neither gets ahead.
 */
#include "board/ma12070p.h"
#ifdef TD_AMP_MA12070P
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define I2C_HZ      100000                  /* no faster with 5k pull-ups */
#define I2C_MS      20
#define WRITE_MS    200
#define CHECK_EVERY 200                     /* writes of 10 ms */

static ma12070p_pins_t s_pins;
static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_dev;
static i2s_chan_handle_t s_tx;
static uint32_t s_writes;

static bool put(uint8_t reg, uint8_t v) { return i2c_master_transmit(s_dev, (uint8_t[]){ reg, v }, 2, I2C_MS) == ESP_OK; }
static bool get(uint8_t reg, uint8_t *v) { return i2c_master_transmit_receive(s_dev, &reg, 1, v, 1, I2C_MS) == ESP_OK; }
static void enable(bool on) { gpio_set_level(s_pins.enable, !on); }
static void unmute(bool on) { gpio_set_level(s_pins.mute, on); }
static void pause_ms(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms)); }

static bool ports(void)
{
    if (!s_bus) {
        const i2c_master_bus_config_t bus = {
            .i2c_port = s_pins.i2c_port, .sda_io_num = s_pins.sda, .scl_io_num = s_pins.scl, .clk_source = I2C_CLK_SRC_DEFAULT,
            .glitch_ignore_cnt = 7, .flags.enable_internal_pullup = true,
        };
        if (i2c_new_master_bus(&bus, &s_bus) != ESP_OK) { s_bus = NULL; return false; }
    }
    if (!s_dev) {
        const i2c_device_config_t dev = { .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = MA12070P_ADDR, .scl_speed_hz = I2C_HZ };
        if (i2c_master_bus_add_device(s_bus, &dev, &s_dev) != ESP_OK) { s_dev = NULL; return false; }
    }
    if (!s_tx) {
        i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(s_pins.i2s_port, I2S_ROLE_MASTER);
        chan.auto_clear = true;
        chan.dma_desc_num = 4;              /* as the codec's: 40 ms at 48 kHz */
        chan.dma_frame_num = 480;
        if (i2s_new_channel(&chan, &s_tx, NULL) != ESP_OK) { s_tx = NULL; return false; }
        i2s_std_config_t std = {
            .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(48000),
            .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
            .gpio_cfg = { .mclk = GPIO_NUM_NC, .bclk = s_pins.bclk, .ws = s_pins.ws, .dout = s_pins.dout, .din = GPIO_NUM_NC },
        };
        std.slot_cfg.slot_bit_width = I2S_SLOT_BIT_WIDTH_32BIT;         /* the 64 x fs; zeros after the 16 bits */
        std.slot_cfg.ws_width = 32;
        if (i2s_channel_init_std_mode(s_tx, &std) != ESP_OK) { i2s_del_channel(s_tx); s_tx = NULL; return false; }
    }
    return true;
}

static bool run_clock(uint32_t rate)
{
    if (!rate) return i2s_channel_disable(s_tx) == ESP_OK;
    if (!ports()) { ESP_LOGE("MA12070P", "no I2C or I2S for it"); return false; }
    const i2s_std_clk_config_t clk = I2S_STD_CLK_DEFAULT_CONFIG(rate);
    return i2s_channel_reconfig_std_clock(s_tx, &clk) == ESP_OK && i2s_channel_enable(s_tx) == ESP_OK;
}

void ma12070p_wire(const ma12070p_pins_t *p)
{
    static const ma12070p_io_t io = { .put = put, .get = get, .clock = run_clock, .enable = enable, .unmute = unmute, .wait = pause_ms };
    s_pins = *p;
    ma12070p_init(&io);                     /* the levels first: no moment in which it is on */
    gpio_set_direction(p->enable, GPIO_MODE_OUTPUT);
    gpio_set_direction(p->mute, GPIO_MODE_OUTPUT);
}

bool ma12070p_write(const void *pcm, size_t bytes)
{
    if (!ma12070p_on()) return false;
    size_t done = 0;
    if (i2s_channel_write(s_tx, pcm, bytes, &done, WRITE_MS) == ESP_OK && done == bytes && (++s_writes % CHECK_EVERY || ma12070p_check())) return true;
    ESP_LOGW("MA12070P", "answers nothing any more");
    ma12070p_stop();
    return false;
}
#endif
