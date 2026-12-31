#pragma once
/*
 * A USB speaker, headset, sound card or audio interface on the board's USB host port as a place to play
 * to. USB Audio Class 1.0 and 2.0 at full and high speed, as many channels as it has. The player uses it
 * like the board's own speaker (spk_out.h): selected, started, written to.
 *
 * It plays by its own clock: the player keeps the queue here at the right length instead of watching the
 * time. Plugging in and out is reported as TD_EVT_USB_SPK.
 */
#include "audiofiles/chan_mix.h"
#include "esp_err.h"
/* TD_NO_USB_SOUND (the boards, src/CMakeLists.txt): none of it is there; nothing is ever plugged in, as far as the deck knows */
#include <string.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifndef TD_NO_USB_SOUND
esp_err_t usb_spk_init(void);                       /* once at boot, before uc_run() */
#else
static inline esp_err_t usb_spk_init(void) { return ESP_OK; }
#endif
#ifndef TD_NO_USB_SOUND
bool      usb_spk_ready(void);                      /* plugged in and usable */
#else
static inline bool usb_spk_ready(void) { return false; }
#endif

#ifndef TD_NO_USB_SOUND
void     usb_spk_select(bool on);                   /* false also stops it */
#else
static inline void usb_spk_select(bool on) { (void)on; }
#endif
#ifndef TD_NO_USB_SOUND
bool     usb_spk_selected(void);                    /* stays while it is unplugged */
#else
static inline bool usb_spk_selected(void) { return false; }
#endif
#ifndef TD_NO_USB_SOUND
bool     usb_spk_start(void);
#else
static inline bool usb_spk_start(void) { return false; }
#endif
#ifndef TD_NO_USB_SOUND
void     usb_spk_stop(void);
#else
static inline void usb_spk_stop(void) { }
#endif
#ifndef TD_NO_USB_SOUND
bool     usb_spk_running(void);
#else
static inline bool usb_spk_running(void) { return false; }
#endif
/* While running, for the task that started it: */
#ifndef TD_NO_USB_SOUND
uint32_t usb_spk_rate(void);                        /* 16000 to 192000 */
#else
static inline uint32_t usb_spk_rate(void) { return 0; }
#endif
#ifndef TD_NO_USB_SOUND
void     usb_spk_map(cm_map_t *m);                  /* its channels, and which speaker each one is */
#else
static inline void usb_spk_map(cm_map_t *m) { (void)m; memset(m, 0, sizeof *m); }
#endif
#ifndef TD_NO_USB_SOUND
bool     usb_spk_write(const int16_t *pcm, size_t frames);   /* in that shape; waits for room, 100 ms fit. false: not running */
#else
static inline bool usb_spk_write(const int16_t *pcm, size_t frames) { (void)pcm; (void)frames; return false; }
#endif
#ifndef TD_NO_USB_SOUND
uint32_t usb_spk_queued_us(void);                   /* until what is written now is heard */
#else
static inline uint32_t usb_spk_queued_us(void) { return 0; }
#endif

#ifndef TD_NO_USB_SOUND
void     usb_spk_volume(uint8_t v);                 /* 0..127 as for Bluetooth: set on the device as far as it can, the rest in the samples */
#else
static inline void usb_spk_volume(uint8_t v) { (void)v; }
#endif
