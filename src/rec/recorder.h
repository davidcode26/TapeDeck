#pragma once
/*
 * Recorder (task "rec", core 1).
 *
 * Everything the Bluetooth side produces goes through ONE ordered ring buffer:
 * audio access units, metadata, cover art and track-boundary markers. That
 * ordering is what guarantees the next song's title never lands on the
 * previous file.
 *
 *  TYPE I · DIRECT (M1):  raw AAC AUs (IDF already strips LATM) ─▶ m4a_writer ─▶ SD
 *  TYPE II · OPUS  (M2):  decode ─▶ Opus ─▶ Ogg ─▶ SD
 *  MIC:                   48 kHz PCM ─▶ Opus ─▶ Ogg ─▶ SD, each clip named after its start time
 *
 * Files are written to /sdcard/TapeDeck/.rec/ and moved into
 * Library/<Artist>/<Album>/<NN Title>.m4a when the track closes. Interrupted
 * files are repaired on the next boot by recorder_init().
 */
#include "app/app_state.h"
#include "esp_err.h"

#ifndef TD_ROOT                          /* the host tests use a folder */
#define TD_ROOT      "/sdcard/TapeDeck"
#endif
#define TD_REC_DIR   TD_ROOT "/.rec"
#define TD_LIB_DIR   TD_ROOT "/Library"
#define TD_TAPE_DIR  TD_ROOT "/Tapes"

esp_err_t recorder_init(void);          /* after SD mount: dirs, buffers, crash recovery */
void      recorder_new_tape(void);      /* REC pressed: next "Tape NN" playlist */
esp_err_t recorder_start(rec_mode_t mode, bool mic);  /* mic: recorder_push_pcm brings the audio, always Opus */
void      recorder_pause(bool paused);
bool      recorder_is_running(void);
bool      recorder_is_paused(void);
void      recorder_stop(void);          /* closes the current track (blocking) */

/* Producers (called from the Bluetooth task, or the mic task). */
void      recorder_set_input_codec(const td_codec_info_t *codec);
esp_err_t recorder_push_encoded(const uint8_t *data, size_t len, uint16_t frames, uint32_t ts);
esp_err_t recorder_push_pcm(const int16_t *pcm, size_t frames);   /* microphones: 48 kHz stereo */
void      recorder_push_meta(const td_track_meta_t *meta);
void      recorder_push_art(uint8_t *jpeg, size_t len);   /* takes ownership (heap_caps_malloc) */
void      recorder_mark_track_boundary(void);             /* AVRCP TRACK_CHANGE */
void      recorder_note_position(uint32_t ms);            /* AVRCP PLAY_POS_CHANGED */

/* User actions. */
void      recorder_split_now(void);     /* SPLIT key: cut here, keep the same tags */

/* For the UI (cheap, lock-free reads). */
uint32_t  recorder_elapsed_ms(void);    /* audio recorded this session: drives the tape counter */
uint32_t  recorder_track_ms(void);
uint16_t  recorder_tape_no(void);
uint16_t  recorder_saved_count(void);
