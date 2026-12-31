#pragma once
/*
 * Recorder (task "rec", core 1).
 *
 * Everything the Bluetooth side produces goes through ONE ordered ring buffer:
 * audio access units, metadata, cover art and track-boundary markers. That
 * ordering is what guarantees the next song's title never lands on the
 * previous file.
 *
 *  PHONE, AAC:           raw AAC AUs (IDF already strips LATM) ─▶ m4a_writer ─▶ SD
 *  PHONE, SBC:            decode ─▶ Opus ─▶ Ogg ─▶ SD
 *  MIC:                   48 kHz PCM ─▶ Opus ─▶ Ogg ─▶ SD, each clip named after its start time,
 *                         or PCM in any format ─▶ WAV ─▶ SD
 *
 *  RADIO:                 frames as the station sends them ─▶ .mp3 or .m4a
 *
 * A card that fills up ends the tape while there is still room to finish its files properly.
 *
 * Files are written to /sdcard/TapeDeck/.rec/ and moved into
 * Library/Recorded/<Artist>/<Album>/<NN Title>.m4a when the track closes. Interrupted
 * files are repaired on the next boot by recorder_init().
 */
#include "app/app_state.h"
#include "esp_err.h"
#include "audiofiles/wav_file.h"

#ifndef TD_ROOT                          /* the host tests use a folder */
#define TD_ROOT      "/sdcard/TapeDeck"
#endif
#define TD_REC_DIR   TD_ROOT "/.rec"
#define TD_LIB_DIR   TD_ROOT "/Library"
#define TD_TAPE_DIR  TD_ROOT "/Tapes"
#ifndef TD_SAVE_DIR                      /* where in the library recordings go, and copies of a music server's songs: the iPhone app has a folder for each */
#define TD_SAVE_DIR  TD_LIB_DIR "/Recorded"
#define TD_COPY_DIR  TD_LIB_DIR
#endif

esp_err_t recorder_init(void);          /* after SD mount: dirs, buffers, crash recovery */
void      recorder_new_tape(void);      /* REC pressed: next "Tape NN" playlist */
/* MIC: 48 kHz stereo, VOICE: 16 kHz mono; recorder_push_pcm brings the audio. */
typedef enum { REC_IN_PHONE, REC_IN_MIC, REC_IN_VOICE, REC_IN_RADIO } rec_input_t;
/* A microphone is on and the deck waits for PLAY: from now on the last `ms` of its sound are kept, less if
 * that doesn't fit (2 MB), and recorder_start with the same input and format puts them at the start of the tape. */
void      recorder_ready(rec_input_t input, const wav_fmt_t *wav, unsigned ms);
void      recorder_unready(void);       /* and forget them */
uint32_t  recorder_ready_ms(void);      /* kept so far */
/* wav: the microphone's sound goes into a WAV file in this format, NULL: Opus. With anything other than
 * the two formats above it comes by recorder_push_raw. */
esp_err_t recorder_start(rec_input_t input, const wav_fmt_t *wav, bool flac);   /* flac: rather than WAV, if it can hold that */
void      recorder_pause(bool paused);
bool      recorder_is_running(void);
bool      recorder_is_paused(void);
void      recorder_stop(void);          /* closes the current track (blocking) */

/* The name of the phone or microphone, for the tags. When it is known, any time. */
void      recorder_set_source(const char *name);

/* Producers (called from the Bluetooth task, or the mic task). */
void      recorder_set_input_codec(const td_codec_info_t *codec);
esp_err_t recorder_push_encoded(const uint8_t *data, size_t len, uint16_t frames, uint32_t ts);
esp_err_t recorder_push_pcm(const int16_t *pcm, size_t frames, uint8_t ch);   /* in the format of rec_input_t */
esp_err_t recorder_push_raw(const void *samples, size_t len);  /* whole frames in the wav format, under 64 KB */
void      recorder_push_meta(const td_track_meta_t *meta);
void      recorder_push_art(uint8_t *jpeg, size_t len);   /* takes ownership (heap_caps_malloc) */
void      recorder_mark_track_boundary(void);             /* AVRCP TRACK_CHANGE */
void      recorder_note_position(uint32_t ms);            /* AVRCP PLAY_POS_CHANGED */

/* Radio: from the player's task, which gives on what it plays. recorder_radio: 0, or a number that is new with every
 * tape: then it says what kind of sound comes, and which song is on. */
void      recorder_radio_station(const char *name, const char *url);          /* before recorder_start */
uint32_t  recorder_radio(void);
void      recorder_radio_codec(const td_codec_info_t *c);
void      recorder_radio_song(const char *artist, const char *title, bool first);        /* "": the station doesn't say */
esp_err_t recorder_radio_frame(const uint8_t *data, size_t len);

#define   REC_LOW_MIN 10
bool      recorder_full(void);          /* no room for a tape */

/* User actions. */
void      recorder_split_now(void);     /* SPLIT key: cut here, keep the same tags */

/* For the UI (cheap, lock-free reads). */
uint32_t  recorder_elapsed_ms(void);    /* audio recorded this session: drives the tape counter */
uint32_t  recorder_track_ms(void);
uint16_t  recorder_tape_no(void);
uint16_t  recorder_saved_count(void);
