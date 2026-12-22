#pragma once
/*
 * The microphone of a Bluetooth headset. Bluetooth Classic headsets have one only in a phone call, so
 * the deck plays the phone (HFP audio gateway) and opens a call that carries silence to the headset.
 * Uses the speaker remembered by bt_source. Call quality: 16 kHz mono, or 8 kHz with old headsets.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

bool      bt_mic_known(void);               /* a speaker or headset is remembered */
esp_err_t bt_mic_start(void);               /* returns at once; TD_EVT_BT_MIC says how it went */
void      bt_mic_stop(void);
bool      bt_mic_ready(void);               /* sound is coming in */
/* 48 kHz stereo. ESP_ERR_NOT_FINISHED (after a short wait) while still connecting. */
esp_err_t bt_mic_read(int16_t *out, size_t frames, bool *clipped);
void      bt_mic_set_level(bool automatic, int level);      /* as audio/usb_pcm.h */
