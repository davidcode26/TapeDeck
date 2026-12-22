#pragma once
/*
 * Both boards have an ES8389 for the speaker and the two microphones. It is one chip on one
 * I2S port, and creating a driver for it resets it, so there is a single device for both
 * directions, opened by one user at a time (audio/deck_sounds or audio/mic).
 */
#include "driver/i2c_master.h"
#include "esp_codec_dev.h"

typedef struct {
    int bclk, ws, dout, din, amp;
    int i2s_port, i2c_port;
} es8389_pins_t;

esp_codec_dev_handle_t es8389_duplex_new(const es8389_pins_t *p, i2c_master_bus_handle_t bus);   /* NULL on failure */
