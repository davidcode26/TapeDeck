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
    DECK_REC_STANDBY,   /* sink discoverable, waiting for audio  */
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

typedef struct {
    rec_mode_t rec_mode;
    uint16_t   opus_bitrate_kbps;     /* 96..256, default 160 */
    bool       auto_split_tracks;     /* split on AVRCP track change */
    bool       keep_partial_tracks;   /* keep songs joined mid-way   */
    uint16_t   min_track_seconds;     /* discard shorter fragments   */
    uint16_t   split_delay_ms;        /* AVRCP track change arrives before the audio does */
    bool       shuffle;
    uint8_t    repeat;                /* 0 off, 1 all, 2 one */
    uint8_t    volume;                /* 0..127 AVRCP absolute volume */
    /* M4 */
    bool       resume;                /* PLAY picks up the last song where it stopped */
    bool       auto_reconnect;        /* reconnect the last speaker on PLAY */
    bool       counter_time;          /* counter shows m:ss instead of 000-999 */
    uint8_t    screen_off_min;        /* 0 = never */
    uint8_t    sounds;                /* deck sounds: 0 off, 1 low, 2 high */
    bool       led_mirror;            /* RGB LED mirrors the REC lamp */
} deck_settings_t;

/* where playback stopped, saved in NVS so it survives a reboot */
typedef struct { uint32_t id; uint32_t pos_ms; } deck_resume_t;
void           app_resume_get(deck_resume_t *r);
void           app_resume_set(uint32_t id, uint32_t pos_ms);   /* writes NVS only if it moved a lot */
void           app_resume_flush(void);                         /* writes NVS if anything changed */

void           app_state_init(void);
deck_state_t   app_state_get(void);
void           app_state_request(deck_state_t next);
deck_settings_t *app_settings(void);
void           app_settings_save(void);
const char    *app_state_name(deck_state_t s);
