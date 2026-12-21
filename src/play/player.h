#pragma once
/*
 * Playback to a Bluetooth speaker.
 *
 *   .m4a whose AAC fits the speaker's AAC link (same rate/channels, AUs < MTU)
 *        ─▶ demux ─▶ A2DP                           bit-exact passthrough
 *   anything else
 *        ─▶ demux ─▶ AAC/Opus decode ─▶ [44.1⇄48 kHz] ─▶ SBC or AAC encode ─▶ A2DP
 *
 * Plays a queue of library ids (browse order or shuffled), gapless between
 * tracks, with repeat off/all/one. Position, track and state go out as events,
 * and to the speaker over AVRCP (bt_avrc_play.c) so it shows title, artist,
 * album, time and cover art the way it would for a phone.
 */
#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>

esp_err_t player_init(void);
/* Builds a queue of the whole library starting at library id `first` and plays it once the
 * speaker is streaming. shuffle: random order, `first` still first. */
esp_err_t player_play(uint32_t first_id, bool shuffle);
/* Same, starting `start_ms` into the first track ("the tape stays where you left it"). */
esp_err_t player_play_at(uint32_t first_id, bool shuffle, uint32_t start_ms);
uint32_t  player_current_id(void);
/* Play every song in any of the given genres ("" = songs with no genre), in browse order
 * or shuffled. Up to PLAYER_MAX_GENRES. */
#define PLAYER_MAX_GENRES 16
esp_err_t player_play_genres(const char *const *genres, uint32_t n, bool shuffle);           /* library id of the open track, LIB_NONE if none */
void      player_pause(bool paused);
void      player_toggle(void);
void      player_stop(void);
void      player_next(void);
void      player_prev(void);                 /* restart the track if > 3 s in, like a CD player */
void      player_seek_ms(int32_t delta_ms);  /* relative cue */
void      player_set_shuffle(bool on);       /* reshuffles what's left, keeps the current track */
uint32_t  player_position_ms(void);
bool      player_active(void);               /* a queue is loaded (playing or paused) */
