#pragma once
/*
 * AVRCP while Tape Deck plays to a speaker.
 *
 *  Target (the speaker asks us, as it would a phone):
 *    - title / artist / album / genre / track n of N / length, play status and
 *      position (needs the patched Bluedroid from tools/bt_patch)
 *    - cover art over BIP: the album cover, and a 200x200 thumbnail when the
 *      album folder has thumb.jpg (recordings save the phone's)
 *    - change notifications: track, play status, position
 *    - the speaker's play/pause/next/previous buttons → TD_EVT_SPEAKER_REMOTE
 *  Controller (we tell the speaker): absolute volume, both ways: its own buttons → TD_EVT_SPEAKER_VOLUME.
 */
#include "app/app_events.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void bt_avrc_play_enable(void);      /* before esp_a2d_source_init() */
void bt_avrc_play_disable(void);

void bt_avrc_play_set_track(const td_now_playing_t *np);
void bt_avrc_play_set_status(td_play_state_t st, uint32_t pos_ms);
/* jpeg may be NULL (no art). Copies; thumb.jpg next to path is used as the thumbnail. */
void bt_avrc_play_set_art(const uint8_t *jpeg, size_t len, uint32_t track_id);
void bt_avrc_play_set_art_path(const char *track_path);   /* where to look for thumb.jpg */
void bt_avrc_play_volume(uint8_t vol127);                  /* to the speaker, or as soon as it says it takes it */
bool bt_avrc_play_has_volume(void);                        /* false: only its own buttons set it */
