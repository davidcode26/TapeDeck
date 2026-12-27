#pragma once
/*
 * Playback to a Bluetooth speaker, a USB one (audio/usb_spk) or the board's own (audio/spk_out).
 *
 *   .m4a whose AAC fits the speaker's AAC link (same rate/channels, AUs < MTU)
 *        ─▶ demux ─▶ A2DP                           bit-exact passthrough
 *   anything else
 *        ─▶ demux ─▶ decode ─▶ [44.1⇄48 kHz] ─▶ [effects] ─▶ SBC or AAC encode ─▶ A2DP
 *                                                          └▶ codec chip, or USB
 *   Whatever channels a file has become those of the output on the way (audiofiles/chan_mix): before the
 *   resampler if that leaves fewer to work on, otherwise after it. Effects work on stereo.
 *
 * Plays a queue of library ids (browse order or shuffled), gapless between
 * tracks, with repeat off/all/one. Position, track and state go out as events,
 * and to the speaker over AVRCP (bt_avrc_play.c) so it shows title, artist,
 * album, time and cover art the way it would for a phone.
 */
#include "soundkit/effects.h"
#include "musicweb/stations.h"
#include "lib/pick.h"
#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>

esp_err_t player_init(void);
/* Builds a queue of the whole library starting at library id `first` and plays it once the
 * speaker is streaming. shuffle: random order, `first` still first. */
esp_err_t player_play(uint32_t first_id, bool shuffle);
/* Same, starting `start_ms` into the first track ("the tape stays where you left it"). */
esp_err_t player_play_at(uint32_t first_id, bool shuffle, uint32_t start_ms);
/* The list that plays has changed: new songs come at its end, one that left and plays now does so to its end. Takes ids. */
void      player_change_list(uint32_t *ids, uint32_t n);
/* The same, with the tape said and not listed (lib/pick.h): its songs are read from the library's tables as they are needed. Takes the picks */
esp_err_t player_play_picks_at(pick_t *picks, uint32_t n, uint32_t first_id, bool shuffle, uint32_t start_ms);
void      player_change_picks(pick_t *picks, uint32_t n);
void      player_look(uint32_t at, uint32_t rows);           /* a screen shows this row of the tape and queue_id() has no song for it: it is read, and the queue's generation moves */
void      player_library_changed(void);       /* songs came or went: the tape that plays takes those that are its, in their places */
uint32_t  player_current_id(void);          /* library id of the open track, LIB_NONE if none */
/* Plays a list of songs in its order, starting at first_id (LIB_NONE = the top), or shuffled.
 * Takes ownership of ids (malloc). */
esp_err_t player_play_list(uint32_t *ids, uint32_t n, uint32_t first_id, bool shuffle);
esp_err_t player_play_list_at(uint32_t *ids, uint32_t n, uint32_t first_id, bool shuffle, uint32_t start_ms);
/* A radio station: plays until it is stopped, and what plays also goes to the recorder while that wants it
 * (recorder_radio). Pausing lets go of the station; going on means going on with what is on by then. */
esp_err_t player_radio(const station_t *s);
bool      player_radio_on(void);
void      player_pause(bool paused);
void      player_toggle(void);
void      player_stop(void);
void     player_cover(uint32_t id);           /* while nothing plays: posts this song's, for the tape that is in */
void     player_cover_came(void);            /* a music server's, or one that was found: the song may have waited for it */
void      player_next(void);
void      player_prev(void);                 /* restart the track if > 3 s in, like a CD player */
void      player_jump(uint32_t at, uint32_t id);   /* to the song seen at this place in the queue (play_queue.h) */
/* Winds the song with sound (play/wind.h), +1 or -1; 0: plays on from what was last heard, or
 * stays paused if it was. At the song's start it plays on, at its end the next song does. Only songs of the card. */
void      player_seek(uint32_t ms);            /* on to there in the song that plays, or is paused */
bool      player_can_wind(void);
void      player_wind(int dir);
int       player_winding(void);             /* what it does now */
void      player_set_shuffle(bool on);       /* reshuffles what's left, keeps the current track */
uint32_t  player_position_ms(void);
bool      player_can_start(void);            /* there is a speaker */
void      player_set_fx(const fx_params_t *p);   /* heard at once; NULL: none. From any task. */
/* The voice in the song that plays: 100 all of it, 0 none; heard at once, and it stays from song to song. It takes a file that has it
 * apart, a copy like that of the song (library_karaoke), or, in the apps, any song. From any task */
void      player_voice(int level);
bool      player_can_voice(void);
uint32_t  player_copy_id(void);              /* the copy of the song that plays, if that is the file which is open; or LIB_NONE */
/* How far playback is ahead of what is heard, 120 ms when all is well; INT32_MAX while nothing plays.
 * Whoever works in the background backs off when it shrinks. */
int32_t   player_lead_ms(void);
uint32_t  player_heard_ms(void);             /* the spot coming out of the speaker now, for lyrics */
bool      player_active(void);               /* a queue is loaded (playing or paused) */
