#pragma once
/*
 * A USB microphone on the board's USB host port (Waveshare J3, Korvo-1 USB-A): our own driver on
 * Espressif's USB host library, for USB Audio Class 1.0 and 2.0 at full and high speed. Plugging in
 * and out is reported as TD_EVT_USB_MIC. audio/mic.c is the only user of start/read/stop.
 *
 * Two ways to listen: usb_mic_start for 48 kHz stereo with the level set on the way (mono and stereo
 * microphones), or usb_mic_start_raw for the samples as the microphone sends them, any number of channels.
 */
/* TD_NO_USB_SOUND (the boards, src/CMakeLists.txt): none of it is there; nothing is ever plugged in, as far as the deck knows */
#include <string.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "audiofiles/wav_file.h"

#ifndef TD_NO_USB_SOUND
esp_err_t usb_mic_init(void);                       /* once at boot: watch the port */
#else
static inline esp_err_t usb_mic_init(void) { return ESP_OK; }
#endif
#ifndef TD_NO_USB_SOUND
bool      usb_mic_ready(void);                      /* plugged in and usable */
#else
static inline bool usb_mic_ready(void) { return false; }
#endif
#ifndef TD_NO_USB_SOUND
esp_err_t usb_mic_start(void);                      /* streaming when this returns ESP_OK */
#else
static inline esp_err_t usb_mic_start(void) { return ESP_FAIL; }
#endif
#ifndef TD_NO_USB_SOUND
bool      usb_mic_raw_only(void);                   /* more than two channels are to be recorded */
#else
static inline bool usb_mic_raw_only(void) { return false; }
#endif
#ifndef TD_NO_USB_SOUND
esp_err_t usb_mic_start_raw(uint32_t max_rate, wav_fmt_t *fmt);   /* fmt: what usb_mic_read_raw will bring */
#else
static inline esp_err_t usb_mic_start_raw(uint32_t max_rate, wav_fmt_t *fmt) { (void)max_rate; (void)fmt; return ESP_FAIL; }
#endif
#ifndef TD_NO_USB_SOUND
esp_err_t usb_mic_read_raw(void *out);              /* 10 ms (rate / 100 frames). Fails after 100 ms without sound. */
#else
static inline esp_err_t usb_mic_read_raw(void *out) { (void)out; return ESP_FAIL; }
#endif
#ifndef TD_NO_USB_SOUND
void      usb_mic_stop(void);
#else
static inline void usb_mic_stop(void) { }
#endif
/* 20 ms of 48 kHz stereo (960 frames). Fails after 100 ms without sound. */
#ifndef TD_NO_USB_SOUND
esp_err_t usb_mic_read(int16_t *out, size_t frames, bool *clipped);
#else
static inline esp_err_t usb_mic_read(int16_t *out, size_t frames, bool *clipped) { (void)out; (void)frames; (void)clipped; return ESP_FAIL; }
#endif
/* The inputs of a microphone or interface. Each has a gain: the device's own control as far as that goes,
 * the rest in the deck. Those picked are recorded; how many decides usb_mic_raw_only, and so what a start brings. */
#define USB_INPUTS   32
#define USB_GAIN_MIN (-20)                          /* dB */
#define USB_GAIN_MAX 50
typedef struct {
    char     name[48];
    uint16_t vid, pid;
    uint8_t  channels;                              /* 0: nothing plugged in */
    uint32_t picked, own;                           /* own: the device has a control for it */
    int8_t   gain[USB_INPUTS];                      /* until set: as the device came */
    bool     linked;                                /* one gain for all: ambisonic microphones need that. To begin with: if it has four */
} usb_inputs_t;
#ifndef TD_NO_USB_SOUND
void      usb_mic_inputs(usb_inputs_t *in);
#else
static inline void usb_mic_inputs(usb_inputs_t *in) { (void)in; memset(in, 0, sizeof *in); }
#endif
#ifndef TD_NO_USB_SOUND
void      usb_mic_input_gain(int ch, int db);       /* takes hold at once; linked, on all */
#else
static inline void usb_mic_input_gain(int ch, int db) { (void)ch; (void)db; }
#endif
#ifndef TD_NO_USB_SOUND
void      usb_mic_link(bool on);                    /* on: all take the first one's gain */
#else
static inline void usb_mic_link(bool on) { (void)on; }
#endif
#ifndef TD_NO_USB_SOUND
void      usb_mic_pick(uint32_t mask);              /* counts from the next start */
#else
static inline void usb_mic_pick(uint32_t mask) { (void)mask; }
#endif
#ifndef TD_NO_USB_SOUND
uint32_t  usb_mic_picked(void);
#else
static inline uint32_t usb_mic_picked(void) { return 0; }
#endif
#ifndef TD_NO_USB_SOUND
uint16_t  usb_mic_peak(int ch, bool *clipped);      /* the highest since last asked, 0..32767, after the gain */
#else
static inline uint16_t usb_mic_peak(int ch, bool *clipped) { (void)ch; (void)clipped; if (clipped) *clipped = false; return 0; }
#endif
#ifndef TD_NO_USB_SOUND
void      usb_mic_set_level(bool automatic, int level);   /* 0..MIC_LEVELS-1, see audio/usb_pcm.h */
#else
static inline void usb_mic_set_level(bool automatic, int level) { (void)automatic; (void)level; }
#endif
