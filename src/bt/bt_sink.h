#pragma once
/*
 * RECORD side: A2DP sink "Tape Deck" + AVRCP controller (metadata, cover art).
 *
 * Encoded media frames (SBC / AAC-LATM / ...) arrive undecoded through the
 * external-codec data path and are pushed into the recorder's input queue.
 */
#include "app/app_state.h"
#include "esp_err.h"

esp_err_t bt_sink_enable(const char *device_name, rec_mode_t mode);
void      bt_sink_disable(void);

/* Ask the phone to (re)send metadata, e.g. after a manual "new track" split. */
void      bt_sink_refresh_metadata(void);

/* Remote transport control of the phone, mapped from deck buttons. */
void      bt_sink_remote_play_pause(void);
void      bt_sink_remote_next(void);
void      bt_sink_remote_prev(void);
