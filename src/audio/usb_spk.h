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
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

esp_err_t usb_spk_init(void);                       /* once at boot, before uc_run() */
bool      usb_spk_ready(void);                      /* plugged in and usable */

void     usb_spk_select(bool on);                   /* false also stops it */
bool     usb_spk_selected(void);                    /* stays while it is unplugged */
bool     usb_spk_start(void);
void     usb_spk_stop(void);
bool     usb_spk_running(void);
/* While running, for the task that started it: */
uint32_t usb_spk_rate(void);                        /* 16000 to 192000 */
void     usb_spk_map(cm_map_t *m);                  /* its channels, and which speaker each one is */
bool     usb_spk_write(const int16_t *pcm, size_t frames);   /* in that shape; waits for room, 100 ms fit. false: not running */
uint32_t usb_spk_queued_us(void);                   /* until what is written now is heard */

void     usb_spk_volume(uint8_t v);                 /* 0..127 as for Bluetooth: set on the device as far as it can, the rest in the samples */
