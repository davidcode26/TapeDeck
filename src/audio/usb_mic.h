#pragma once
/*
 * A USB microphone on the board's USB host port (Waveshare J3, Korvo-1 USB-A): our own driver on
 * Espressif's USB host library, for USB Audio Class 1.0 and 2.0 at full and high speed. Plugging in
 * and out is reported as TD_EVT_USB_MIC. audio/mic.c is the only user of start/read/stop.
 *
 * Two ways to listen: usb_mic_start for 48 kHz stereo with the level set on the way (mono and stereo
 * microphones), or usb_mic_start_raw for the samples as the microphone sends them, any number of channels.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "rec/wav_file.h"

esp_err_t usb_mic_init(void);                       /* once at boot: watch the port */
bool      usb_mic_ready(void);                      /* plugged in and usable */
esp_err_t usb_mic_start(void);                      /* streaming when this returns ESP_OK */
bool      usb_mic_raw_only(void);                   /* more than two channels */
esp_err_t usb_mic_start_raw(uint32_t max_rate, wav_fmt_t *fmt);   /* fmt: what usb_mic_read_raw will bring */
esp_err_t usb_mic_read_raw(void *out);              /* 10 ms (rate / 100 frames). Fails after 100 ms without sound. */
void      usb_mic_stop(void);
/* 20 ms of 48 kHz stereo (960 frames). Fails after 100 ms without sound. */
esp_err_t usb_mic_read(int16_t *out, size_t frames, bool *clipped);
void      usb_mic_set_level(bool automatic, int level);   /* 0..MIC_LEVELS-1, see audio/usb_pcm.h */
