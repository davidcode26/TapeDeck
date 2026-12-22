#include "board/es8389_duplex.h"
#include "driver/i2s_std.h"
#include "esp_codec_dev_defaults.h"

esp_codec_dev_handle_t es8389_duplex_new(const es8389_pins_t *p, i2c_master_bus_handle_t bus)
{
    i2s_chan_handle_t tx = NULL, rx = NULL;
    i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(p->i2s_port, I2S_ROLE_MASTER);
    chan.auto_clear = true;
    chan.dma_desc_num = 8;                                  /* 80 ms at 48 kHz: rides out a busy core */
    chan.dma_frame_num = 480;
    if (i2s_new_channel(&chan, &tx, &rx) != ESP_OK) return NULL;
    const i2s_std_config_t std = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(16000),       /* esp_codec_dev_open sets the real rate */
        .slot_cfg = I2S_STD_PHILIP_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = GPIO_NUM_NC,                            /* neither board has it: the chip runs from BCLK */
            .bclk = p->bclk,
            .ws = p->ws,
            .dout = p->dout,
            .din = p->din,
        },
    };
    if (i2s_channel_init_std_mode(tx, &std) != ESP_OK || i2s_channel_init_std_mode(rx, &std) != ESP_OK ||
        i2s_channel_enable(tx) != ESP_OK || i2s_channel_enable(rx) != ESP_OK) goto fail;

    audio_codec_i2s_cfg_t i2s_cfg = { .port = p->i2s_port, .tx_handle = tx, .rx_handle = rx };
    audio_codec_i2c_cfg_t i2c_cfg = { .port = p->i2c_port, .addr = ES8389_CODEC_DEFAULT_ADDR, .bus_handle = bus };
    const audio_codec_data_if_t *data_if = audio_codec_new_i2s_data(&i2s_cfg);
    const audio_codec_ctrl_if_t *ctrl_if = audio_codec_new_i2c_ctrl(&i2c_cfg);
    const audio_codec_gpio_if_t *gpio_if = audio_codec_new_gpio();
    if (!data_if || !ctrl_if || !gpio_if) return NULL;
    es8389_codec_cfg_t codec = {
        .ctrl_if = ctrl_if,
        .gpio_if = gpio_if,
        .codec_mode = ESP_CODEC_DEV_WORK_MODE_BOTH,
        .pa_pin = p->amp,
        .hw_gain = { .pa_voltage = 5.0f, .codec_dac_voltage = 3.3f },
        /* Without this the right channel is the speaker signal instead of the second microphone,
         * and the driver sets its clocks for a BCLK twice the 32 x fs we send. */
        .no_dac_ref = true,
    };
    const audio_codec_if_t *codec_if = es8389_codec_new(&codec);
    if (!codec_if) return NULL;
    esp_codec_dev_cfg_t dev = {
        .dev_type = ESP_CODEC_DEV_TYPE_IN_OUT,
        .codec_if = codec_if,
        .data_if = data_if,
    };
    return esp_codec_dev_new(&dev);
fail:
    i2s_del_channel(tx);
    i2s_del_channel(rx);
    return NULL;
}
