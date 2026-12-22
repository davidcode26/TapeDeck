#pragma once
/*
 * Top-level deck state machine. Mirrors the mechanical modes of a cassette deck:
 *
 *   STOPPED ──REC──▶ REC_STANDBY ──stream──▶ RECORDING ──pause──▶ REC_PAUSED
 *      │                                         │
 *      └──PLAY──▶ SPEAKER_PICK ──connect──▶ PLAYING ◀──▶ PAUSED
 *
 * Record and play are mutually exclusive (one A2DP role at a time).
 */
#include "app/app_events.h"

typedef enum {
    DECK_BOOT,
    DECK_STOPPED,
    DECK_REC_STANDBY,   /* sink discoverable, waiting for audio; or microphones live, waiting for PLAY */
    DECK_RECORDING,
    DECK_REC_PAUSED,
    DECK_SPEAKER_PICK,  /* inquiry scan for A2DP sinks           */
    DECK_PLAYING,
    DECK_PAUSED,
} deck_state_t;

typedef enum {
    REC_MODE_LOSSLESS,  /* AAC passthrough → .m4a, no re-encode  */
    REC_MODE_OPUS,      /* best codec negotiated → decode → Opus */
} rec_mode_t;

typedef enum { REC_SRC_PHONE, REC_SRC_MIC, REC_SRC_USB, REC_SRC_BT } rec_source_t;   /* microphones record Opus or WAV */

typedef enum { OUT_BT, OUT_BOARD, OUT_USB } output_t;       /* what we play to; 0 and 1 as they were saved before there was USB */

enum { MIC_TO_OPUS, MIC_TO_WAV, MIC_TO_FLAC };

typedef struct {
    rec_mode_t rec_mode;
    uint16_t   opus_bitrate_kbps;     /* 96..256, default 160 */
    bool       auto_split_tracks;     /* split on AVRCP track change */
    bool       keep_partial_tracks;   /* keep songs joined mid-way   */
    uint16_t   min_track_seconds;     /* discard shorter fragments   */
    uint16_t   split_delay_ms;        /* AVRCP track change arrives before the audio does */
    bool       shuffle;
    uint8_t    repeat;                /* 0 off, 1 all, 2 one */
    /* M4 */
    bool       resume;                /* PLAY picks up the last song where it stopped */
    bool       auto_reconnect;        /* reconnect the last speaker on PLAY */
    bool       counter_time;          /* counter shows m:ss instead of 000-999 */
    uint8_t    screen_off_min;        /* 0 = never */
    uint8_t    touch_wake_min;        /* asleep, a touch wakes it for this long; 0 = never, 255 = always */
    uint8_t    sounds;                /* deck sounds: 0 off, 1 low, 2 high */
    bool       led_mirror;            /* RGB LED mirrors the REC lamp */
    bool       history;               /* write down what is played and recorded */
    uint8_t    rec_source;            /* rec_source_t */
    bool       mic_auto;              /* the codec chip rides the microphone gain */
    bool       mic_voice;             /* noise reduction for speech: 16 kHz mono */
    uint8_t    mic_level;             /* otherwise: 0..MIC_LEVELS-1 */
    uint8_t    mic_to;                /* what microphones are recorded to: MIC_TO_ */
    uint8_t    prerec_s;              /* microphones: this many seconds from before PLAY go on the tape; 0 = none */
    uint8_t    usb_khz;               /* WAV from a USB microphone: the highest rate, 48 / 96 / 192 */
    uint8_t    output;                /* output_t */
    uint8_t    sing_level;            /* karaoke: 0..100, 50 = as it comes */
    bool       sing_echo;
} deck_settings_t;

/* where playback stopped, saved in NVS so it survives a reboot */
typedef struct { uint32_t id; uint32_t pos_ms; } deck_resume_t;
void           app_resume_get(deck_resume_t *r);
void           app_resume_set(uint32_t id, uint32_t pos_ms);   /* writes NVS only if it moved a lot */
void           app_resume_flush(void);                         /* writes NVS if anything changed */

void           app_state_init(void);
deck_state_t   app_state_get(void);
void           app_state_request(deck_state_t next);
void           app_state_rearm(void);      /* in REC_STANDBY: the type or source has changed */
bool           app_mic_raw(void);          /* the USB microphone is recorded exactly as it comes */
bool           app_inputs(void);           /* a USB microphone whose level is set on the inputs screen */
int            app_mic_level(void);        /* for mic_set_level, by hand */
bool           app_mic_wav(void);          /* the microphone in use records to WAV or FLAC */
const char    *app_mic_file(void);         /* "Opus", "WAV", "FLAC": what it really comes to */
deck_settings_t *app_settings(void);
void           app_settings_save(void);
const char    *app_state_name(deck_state_t s);
