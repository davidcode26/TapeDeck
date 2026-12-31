#pragma once
/*
 * RECORD side: A2DP sink "Tape Deck" + AVRCP controller (metadata, cover art).
 *
 * Encoded media frames (SBC / AAC-LATM / ...) arrive undecoded through the
 * external-codec data path and are pushed into the recorder's input queue.
 */
#include "app/app_state.h"
#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>

esp_err_t bt_sink_enable(const char *device_name);
void      bt_sink_disable(void);

/* Phones the user has allowed can connect at any time. A new one can only pair while this window is open, for
 * BT_PAIR_S, and even then TD_EVT_SINK_ASK asks about it: nothing of it is recorded or shown before the answer.
 * The window opens by itself while no phone is known. TD_EVT_SINK_PAIRING when it opens or closes. */
#define BT_PAIR_S 120
void      bt_sink_pair(bool on);                    /* not while a phone is connected */
void      bt_sink_pair_new(void);                   /* also then: that one is hung up on first, and so is one the deck is calling, should it answer */
bool      bt_sink_pairing(void);
void      bt_sink_answer(const uint8_t bda[6], bool yes);
void      bt_sink_forget(const uint8_t bda[6]);     /* hangs up, if it's the one */

/* Ask the phone to (re)send metadata, e.g. after a manual "new track" split. */
void      bt_sink_refresh_metadata(void);

/* The deck's volume was changed here, 0..127: the phone's own slider follows. Not for what the phone asked for itself (TD_EVT_SINK_VOLUME) */
void      bt_sink_volume(uint8_t v);

/* Remote transport control of the phone, mapped from deck buttons. */
void      bt_sink_remote_play_pause(void);
bool      bt_sink_remote_next(void);                /* false: no phone to ask */
bool      bt_sink_remote_prev(void);
