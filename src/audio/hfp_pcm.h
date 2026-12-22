#pragma once
/*
 * The microphone of a Bluetooth headset, from call packets to the recorder's 48 kHz stereo: mSBC
 * (wideband, 16 kHz) or plain 8 kHz samples. The Bluetooth task calls hp_put, one reader hp_read.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

typedef struct hp hp_t;

hp_t     *hp_create(void);
void      hp_destroy(hp_t *h);
void      hp_begin(hp_t *h, bool wideband);                 /* a call starts: before its first hp_put */
void      hp_put(hp_t *h, const uint8_t *data, size_t len, bool bad);
void      hp_set_level(hp_t *h, bool automatic, int level); /* as audio/usb_pcm.h */
/* 48 kHz stereo; fails after 100 ms without sound */
esp_err_t hp_read(hp_t *h, int16_t *out, size_t frames, bool *clipped);
