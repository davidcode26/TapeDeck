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
#include "musicweb/stations.h"
#include "app/app_events.h"

typedef enum {
    DECK_BOOT,
    DECK_STOPPED,
    DECK_REC_STANDBY,   /* sink discoverable, waiting for audio; or microphones live, waiting for PAUSE */
    DECK_RECORDING,
    DECK_REC_PAUSED,
    DECK_SPEAKER_PICK,  /* inquiry scan for A2DP sinks           */
    DECK_PLAYING,
    DECK_PAUSED,
} deck_state_t;

typedef enum { REC_SRC_PHONE, REC_SRC_MIC, REC_SRC_USB, REC_SRC_BT } rec_source_t;   /* microphones record Opus or WAV */

typedef enum { OUT_BT, OUT_BOARD, OUT_USB } output_t;       /* what we play to; 0 and 1 as they were saved before there was USB */

enum { MIC_TO_OPUS, MIC_TO_WAV, MIC_TO_FLAC };

typedef struct {
    uint16_t   opus_bitrate_kbps;     /* 96..256, default 160 */
    bool       auto_split_tracks;     /* split on AVRCP track change */
    bool       keep_partial_tracks;   /* keep songs joined mid-way   */
    uint16_t   split_delay_ms;        /* AVRCP track change arrives before the audio does */
    bool       shuffle;
    uint8_t    repeat;                /* 0 off, 1 all, 2 one */
    /* M4 */
    uint8_t    was_sounds;            /* not used any more: the saved settings keep their shape */
    bool       led_mirror;            /* RGB LED mirrors the REC lamp */
    bool       history;               /* write down what is played and recorded */
    uint8_t    rec_source;            /* rec_source_t */
    bool       mic_auto;              /* the codec chip rides the microphone gain */
    bool       voice[REC_SRC_BT + 1]; /* voice mode, for each source: noise reduction for speech, 16 kHz mono */
    uint8_t    mic_level;             /* otherwise: 0..MIC_LEVELS-1 */
    uint8_t    mic_to;                /* what microphones are recorded to: MIC_TO_ */
    uint8_t    prerec_s;              /* microphones: this many seconds from before it was started go on the tape; 0 = none */
    uint8_t    usb_khz;               /* WAV from a USB microphone: the highest rate, 48 / 96 / 192 */
    uint8_t    output;                /* output_t */
    uint8_t    sing_level;            /* karaoke: 0..100, 50 = as it comes */
    bool       sing_echo;
    bool       keep_served;           /* copy what is played from a music server to the card */
    bool       nearby;                /* not used any more: `history` says it. The saved settings keep their shape */
    bool       others_play;           /* server/own: music players that aren't in the group may play the songs here, too */
    /* new ones go here, at the end, with 0 as what they are at first: settings saved before there were some are read, too */
} deck_settings_t;

/* where playback stopped, saved in NVS so it survives a reboot */
typedef struct { uint32_t id; uint32_t pos_ms; } deck_resume_t;
void           app_resume_get(deck_resume_t *r);
void           app_resume_set(uint32_t id, uint32_t pos_ms);   /* writes NVS only if it moved a lot */
void           app_resume_flush(void);                         /* writes NVS if anything changed */
/* What was listened to last, a song or the radio: PLAY goes on with that, also after a restart. */
bool           app_station_get(station_t *s);                  /* false: it was a song, the one above */
void           app_station_set(const station_t *s);            /* NULL: a song plays */

void           app_state_init(void);
deck_state_t   app_state_get(void);
void           app_state_request(deck_state_t next);
void           app_state_rearm(void);      /* in REC_STANDBY: the type or source has changed */
bool           app_heard_here(void);                           /* while recording: a speaker plays along. In app_controller.c */
int            app_volume(void);                               /* 0..127 of what is heard now; -1: no speaker. In app_controller.c */
bool           app_mic_voice(void);                            /* the chosen microphone in voice mode */
bool           app_mic_raw(void);          /* the USB microphone is recorded exactly as it comes */
bool           app_inputs(void);           /* a USB microphone whose level is set on the inputs screen */
int            app_mic_level(void);        /* for mic_set_level, by hand */
bool           app_mic_wav(void);          /* the microphone in use records to WAV or FLAC */
const char    *app_mic_file(void);         /* "Opus", "WAV", "FLAC": what it really comes to */
deck_settings_t *app_settings(void);
void           app_settings_save(void);
const char    *app_state_name(deck_state_t s);
