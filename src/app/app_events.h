#pragma once
/*
 * Central event bus for Tape Deck. Every subsystem (Bluetooth, recorder,
 * player, library, UI) talks through these events so that the UI never calls
 * into the Bluetooth stack directly and vice-versa.
 */
#include "lib/pick.h"
#include "lib/library.h"
#include <stdint.h>
#include <stdbool.h>
#include "soundscapes/scape.h"
#include "esp_event.h"

ESP_EVENT_DECLARE_BASE(TAPEDECK_EVENT);

typedef enum {
    /* Record side (A2DP sink) */
    TD_EVT_SINK_PAIRING,           /* bool: a new phone can pair, for two minutes */
    TD_EVT_SINK_ASK,               /* td_peer_t: may this phone be recorded?     */
    TD_EVT_SINK_CONNECTED,         /* td_peer_t                                  */
    TD_EVT_SINK_DISCONNECTED,
    TD_EVT_SINK_CODEC_CONFIGURED,  /* td_codec_info_t                            */
    TD_EVT_SINK_STREAM_STARTED,    /* there is music, also again after:          */
    TD_EVT_SINK_STREAM_SUSPENDED,  /* the phone is paused, or sends nothing more */
    TD_EVT_SINK_VOLUME,            /* uint8_t 0..127: as the phone wants it      */
    TD_EVT_TRACK_CHANGED,          /* td_track_meta_t (AVRCP)                    */
    TD_EVT_COVER_ART_READY,        /* td_cover_art_t  (AVRCP BIP)                */
    TD_EVT_PLAY_POSITION,          /* td_phone_at_t                              */

    /* Recorder */
    TD_EVT_REC_STARTED,
    TD_EVT_REC_TRACK_SAVED,        /* path of finished file                      */
    TD_EVT_REC_STOPPED,
    TD_EVT_REC_ERROR,
    TD_EVT_REC_DISCARDED,          /* too short / partial; payload td_saved_track_t */

    /* Play side (A2DP source) */
    TD_EVT_SPEAKER_FOUND,          /* td_peer_t                                  */
    TD_EVT_SPEAKER_SCAN_DONE,
    TD_EVT_SPEAKER_CONNECTED,
    TD_EVT_SPEAKER_DISCONNECTED,   /* td_spk_gone_t                              */
    TD_EVT_SPEAKER_MIC,             /* the one connected has a microphone, and is remembered for it */
    TD_EVT_SPEAKER_CODEC,          /* td_codec_info_t: what the speaker accepted */
    TD_EVT_SPEAKER_STREAMING,      /* bool: A2DP media started / suspended       */
    TD_EVT_SPEAKER_VOLUME,         /* uint8_t 0..127: turned on the speaker      */
    TD_EVT_VOLUME_SAVE,            /* nobody has turned it for a while           */
    TD_EVT_SPEAKER_REMOTE,         /* td_key_t: a button pressed on the speaker  */
    TD_EVT_PLAYBACK_TRACK,         /* td_now_playing_t                           */
    TD_EVT_PLAYBACK_STATE,         /* td_play_state_t                            */
    TD_EVT_PLAYBACK_POS,           /* uint32_t ms, about once a second           */
    TD_EVT_PLAYBACK_ART,           /* td_cover_art_t of the now-playing track    */
    TD_EVT_PLAYBACK_ENDED,         /* reached the end of the queue               */
    TD_EVT_PLAYBACK_CANT,          /* td_cant_play_t: skipped, no decoder for it */

    /* Levels for the VU meters, ~30 Hz */
    TD_EVT_VU_LEVELS,              /* td_vu_t                                    */

    /* Input: physical buttons and touch keys */
    TD_EVT_KEY,                    /* td_key_event_t                             */
    TD_EVT_WIND,                   /* int8_t: REW (-1) or F.FWD (1) is held, 0: let go */

    /* Touch UI requests (handled by app_controller) */
    TD_EVT_UI_PLAY_TRACK,          /* uint32_t library id                        */
    TD_EVT_UI_CONNECT_SPEAKER,     /* td_peer_t                                  */
    TD_EVT_UI_SPEAKERS,            /* which ones are there? ui_pick_speaker()    */
    TD_EVT_UI_FIND_SPEAKER,        /* none of those: to the tuning dial          */
    TD_EVT_UI_BT_SPEAKER,          /* play to a Bluetooth speaker: the one of last time is called; the dial comes if there is none or it does not answer */
    TD_EVT_UI_SCAN,                /* bool: look for speakers, or stop           */
    TD_EVT_UI_SHUFFLE,             /* bool                                       */
    TD_EVT_UI_REPEAT,              /* uint8_t 0 off, 1 all, 2 one                */
    TD_EVT_UI_SEEK,                /* uint32_t ms into the song that plays       */
    TD_EVT_UI_VOLUME,              /* uint8_t 0..127: of what is heard           */
    TD_EVT_UI_FIND,                /* open the search screen                     */
    TD_EVT_UI_DECK,                /* back to the deck                           */
    TD_EVT_UI_SETTINGS,            /* open the settings screen                   */
    TD_EVT_UI_SETTING,             /* td_setting_change_t                        */
    TD_EVT_UI_REBUILD_LIBRARY,
    TD_EVT_LIBRARY_PROGRESS,       /* a scan has added songs                     */
    TD_EVT_LIBRARY_REBUILT,        /* a scan is done                             */
    TD_EVT_UI_PLAY_LIST,           /* td_list_req_t                              */
    TD_EVT_UI_MIX,                 /* td_list_req_t: the mix has changed. n = 0: put back */
    TD_EVT_UI_SAVE_LIST,           /* td_list_req_t: as a mix in Tapes/          */
    TD_EVT_UI_DELETE,              /* td_delete_t: a song, or a tape             */
    TD_EVT_UI_SCAPE,               /* td_scape_t: a new soundscape               */
    TD_EVT_UI_LABEL,               /* td_label_t: a name for a recording or a tape */
    TD_EVT_UI_DETAILS,             /* uint32_t, a library id: read what its file says, for ui_details_read() */
    TD_EVT_UI_HISTORY,             /* open the history calendar                  */
    TD_EVT_UI_CLEAR_HISTORY,
    TD_EVT_UI_SET_CLOCK,           /* int64_t, local time                        */

    TD_EVT_USB_MIC,                /* td_usb_mic_t: plugged in or out            */
    TD_EVT_USB_SPK,                /* td_usb_spk_t: likewise, a speaker          */
    TD_EVT_BT_MIC,                 /* td_bt_mic_t: the headset being recorded    */
    TD_EVT_JOBS,                   /* td_job_ev_t: a workbench job has moved on   */
    TD_EVT_NEARBY,                 /* uint32_t: this song of the library is on in the room; LIB_NONE: it is over */
    TD_EVT_NEARBY_PLACES,          /* td_nearby_places_t: until that is known, all the places where it may be, whenever there are others */
    TD_EVT_NEARBY_AT,              /* td_nearby_at_t: and now it is known where in it. After TD_EVT_NEARBY, and again if that was wrong */
    TD_EVT_UI_MONITOR,             /* hear the recording: the next choice        */
    TD_EVT_UI_MONITOR_HERE,        /* hear the recording on the deck's own speaker */
    TD_EVT_UI_LEVELS,              /* set the microphone's level, seeing the meter */
    TD_EVT_UI_INPUT,               /* td_input_change_t                          */
    TD_EVT_UI_WORKBENCH,           /* open the workbench screen                  */
    TD_EVT_UI_FX,                  /* td_fx_req_t: play a song to hear effects on */
    TD_EVT_UI_SING,                /* karaoke: the next microphone, or none      */

    TD_EVT_UI_WIFI,                /* td_wifi_req_t                              */
    TD_EVT_WIFI,                   /* the network's state or list has changed    */
    TD_EVT_UTC,                    /* int64_t: the time from the internet        */
    TD_EVT_CLOCK,                  /* clock.h: summer time may have begun or ended */
    TD_EVT_UI_ZONE,                /* char[]: the zone's id, "": none            */

    TD_EVT_RADIO,                  /* radio.h: the station has come, gone or can't be had */
    TD_EVT_STATIONS,               /* directory.h: an answer is there           */
    TD_EVT_UI_FIND_WORDS,          /* uint32_t, a library id: timed lyrics for it */
    TD_EVT_WORDS,                  /* words.h: there they are, or not           */
    TD_EVT_UI_FIND_ART,            /* uint32_t, a library id: a cover for its album */
    TD_EVT_ART,                    /* art.h: a picture more, or that was all    */
    TD_EVT_UI_ART,                 /* int32_t: that picture; -1: none of them   */
    TD_EVT_COVERS,                 /* songs have a cover that had none           */
    TD_EVT_UI_RADIO,               /* open the radio page                        */
    TD_EVT_UI_TUNE,                /* station_t                                  */
    TD_EVT_UI_SAVE_STATION,        /* station_t: into the saved ones, or out     */

    TD_EVT_ADDED,                  /* td_added_t: a song was copied from a music server */
    TD_EVT_GROUP_TIME,             /* td_group_time_t: another Tape Deck of the group says what time it is */
    TD_EVT_NEAR,                   /* a board: near_keep() has something to do, or its screen has come on */
    TD_EVT_GROUP,                  /* uint8_t: the group's state changed; 1: plays or songs have come from another Tape Deck, 2: covers or lyrics, 3: both */
    TD_EVT_SERVER,                 /* td_server_ev_t: a music server has answered, or something was copied from it */

    TD_EVT_UI_GROUP,               /* text: a group's code to join; "": a new group, "!": sync now, "-": leave it */
    TD_EVT_UI_PAIR,                /* uint8_t, td_pair_t: let a new phone in, or not after all */
    TD_EVT_UI_PHONE,               /* td_answer_t: to TD_EVT_SINK_ASK            */
    TD_EVT_UI_FORGET,              /* uint8_t[6]: a phone or speaker             */

    TD_EVT_UI_UPDATE,              /* bool: false: is there new firmware? true: install it */
    TD_EVT_UPDATE,                 /* update.h: it has moved on                  */

    TD_EVT_POWER_LET_GO,           /* left alone on battery: stop, so that it can sleep */
    TD_EVT_POWER_RADIO_OFF,        /* the same, and Bluetooth isn't needed       */
    TD_EVT_BT_REST,                /* a board, every 2 s while Bluetooth is up: is it still needed? */

    /* Storage */
    TD_EVT_SD_MOUNTED,
    TD_EVT_SD_REMOVED,
    TD_EVT_LIBRARY_UPDATED,
#ifdef TD_AMP_MA12070P
    TD_EVT_AMP,                    /* the external speakers don't answer, or do again: board/amp_pick.h. The last one: the others keep their numbers */
#endif
} td_event_id_t;

typedef enum {
    TD_CODEC_SBC, TD_CODEC_AAC, TD_CODEC_APTX, TD_CODEC_APTX_HD,
    TD_CODEC_LDAC, TD_CODEC_LC3, TD_CODEC_UNKNOWN,
    TD_CODEC_MP3,              /* from a radio station */
    TD_CODEC_MIC               /* not a codec: PCM from the on-board, a USB or a headset microphone */
} td_codec_t;

typedef struct {
    td_codec_t codec;
    uint32_t sample_rate;
    uint8_t  channels;
    uint8_t  bits_per_sample;
    uint32_t bitrate_kbps;     /* nominal / negotiated */
    bool     plus;             /* AAC+: sample_rate is half of what is heard */
} td_codec_info_t;

typedef struct {
    uint8_t bda[6];
    char    name[64];
    int8_t  rssi;
} td_peer_t;
typedef struct { int64_t utc; char zone[40]; } td_group_time_t;

typedef enum { PAIR_SHUT, PAIR_OPEN, PAIR_NEW } td_pair_t;     /* TD_EVT_UI_PAIR. NEW: a new phone and no other: the one that is connected or being called is hung up on */
typedef struct { uint8_t bda[6]; bool yes; } td_answer_t;     /* TD_EVT_UI_PHONE */

#define TD_META_STR 128
typedef struct {
    char     title[TD_META_STR];
    char     artist[TD_META_STR];
    char     album[TD_META_STR];
    char     genre[64];
    uint16_t track_no;
    uint16_t track_total;
    uint32_t duration_ms;
    bool     position_known_from_start; /* false if we joined mid-song */
} td_track_meta_t;

typedef struct {
    uint8_t *jpeg;      /* PSRAM, owned by receiver after the event */
    size_t   len;
    uint16_t width, height;
    bool     is_thumbnail;  /* 200x200 BIP thumbnail vs. larger native image */
} td_cover_art_t;

typedef struct { char title[TD_META_STR]; uint8_t channels, trouble; bool served, over, deck, locked; } td_cant_play_t;    /* locked: copy protected. deck: another Tape Deck's; served: from a music server, and why (radio_trouble_t); over: the player has stopped */
                                                 /* TD_EVT_PLAYBACK_CANT */

typedef struct { uint8_t left, right; } td_vu_t; /* 0..255, already ballistic-filtered */

typedef struct {
    char     path[LIB_PATH_MAX];      /* final library path */
    char     title[TD_META_STR];
    char     artist[TD_META_STR];
    uint32_t duration_ms;
    uint32_t heard_ms;        /* how much of it the deck also played aloud meanwhile */
    bool     partial;
} td_saved_track_t;           /* TD_EVT_REC_TRACK_SAVED */

typedef enum {
    TD_REC_NOTE_SBC_AS_OPUS,  /* not an error: the phone sends no AAC, so no .m4a but Opus */
    TD_REC_ERR_RATE,          /* sample rate we cannot record */
    TD_REC_ERR_CODEC,         /* decoder/encoder failed to open */
    TD_REC_ERR_SD_WRITE,      /* write/close failed: card broken or removed */
    TD_REC_ERR_SD_FULL,       /* the card is full: the tape has ended, and all of it is saved */
    TD_REC_NOTE_SD_LOW,       /* it will be in REC_LOW_MIN minutes or less */
    TD_REC_ERR_MIC,           /* the microphones stopped delivering */
    TD_REC_ERR_OVERRUN,       /* SD too slow, audio dropped */
} td_rec_error_t;             /* TD_EVT_REC_ERROR */

typedef struct {
    enum { TD_USB_MIC_READY, TD_USB_MIC_GONE, TD_USB_MIC_UNSUPPORTED, TD_USB_NOT_A_MIC } state;
    char    name[48];
    uint8_t channels;                  /* over 2: records to WAV whatever the settings say */
} td_usb_mic_t;               /* TD_EVT_USB_MIC */

typedef struct {
    enum { TD_USB_SPK_READY, TD_USB_SPK_GONE, TD_USB_SPK_UNSUPPORTED } state;
    char    name[48];
    uint8_t channels;
    uint16_t vid, pid;
} td_usb_spk_t;               /* TD_EVT_USB_SPK */

typedef enum { TD_BT_MIC_READY, TD_BT_MIC_FAILED, TD_BT_MIC_LOST } td_bt_mic_t;   /* TD_EVT_BT_MIC */

/* settings the touch UI can change (applied by app_controller) */
typedef enum {
    TD_SET_OPUS_KBPS, TD_SET_AUTO_SPLIT, TD_SET_KEEP_PARTIAL,
    TD_SET_SHUFFLE, TD_SET_REPEAT,
    TD_SET_SOUNDS /* not used any more: the others keep their numbers */, TD_SET_LED_MIRROR, TD_SET_HISTORY,
    TD_SET_REC_SOURCE, TD_SET_MIC_AUTO, TD_SET_MIC_VOICE, TD_SET_MIC_LEVEL, TD_SET_MIC_WAV, TD_SET_USB_KHZ, TD_SET_PREREC,
    TD_SET_SING_LEVEL, TD_SET_SING_ECHO, TD_SET_KEEP_SERVED, TD_SET_NEARBY /* not used any more: TD_SET_HISTORY says it */, TD_SET_GROUP_ONLY,
    TD_SET_CLOCK,                  /* only a row on the settings screen: see TD_EVT_UI_SET_CLOCK */
    TD_SET_GROUP,                  /* has a page of its own: TD_EVT_UI_GROUP */
    TD_SET_ZONE,                   /* likewise: TD_EVT_UI_ZONE */
    TD_SET_DEVICES,                /* likewise: TD_EVT_UI_FORGET */
    TD_SET_WIFI,                   /* likewise: TD_EVT_UI_WIFI */
    TD_SET_SERVER,                 /* likewise: server/server.h */
} td_setting_t;
typedef struct { td_setting_t which; int32_t value; } td_setting_change_t;
/* value: dB; on or off; the inputs to record, a bit each. done: false while a fader is still moving */
typedef struct { enum { TD_INPUT_GAIN, TD_INPUT_LINK, TD_INPUT_PICK } what; uint8_t ch; bool done; int32_t value; } td_input_change_t;
/* pass "": open, or as saved */
typedef enum { TD_SPK_LOST, TD_SPK_NO_ANSWER, TD_SPK_CHANGED } td_spk_gone_t;     /* CHANGED: another one is on its way */
typedef struct { enum { TD_WIFI_PROHIBIT, TD_WIFI_ALLOW, TD_WIFI_ALWAYS, TD_WIFI_JOIN, TD_WIFI_FORGET } what; bool hidden; char ssid[33], pass[65]; } td_wifi_req_t;
typedef struct { uint32_t id; uint8_t state; bool library; } td_job_ev_t;   /* job_state_t; library: songs came or went */
#define TD_PLACES 8
typedef struct { uint32_t when, heard_ms, n, ms[TD_PLACES]; } td_nearby_places_t;       /* it was at one of these ms then, after that much of it had been heard */
typedef struct { uint32_t id, ms, when; } td_nearby_at_t;    /* that file was at ms when the deck had been on for `when` ms (esp_timer) */
typedef struct { uint32_t ms, when; } td_phone_at_t;         /* the phone was there in its song when the deck had been on for `when` ms (esp_timer): what hears of it may be late */
typedef struct { uint32_t id; char of[96]; } td_added_t;      /* of: the album or playlist, "" for one song alone */
/* save: call sv_save; library: songs have come or gone; cover: a picture has come; off: disconnected; over: all of it is copied, or can't be. trouble: get_trouble_t */
typedef struct { bool save, library, cover, off, over; uint8_t trouble; uint16_t got, failed; } td_server_ev_t;
#define TD_LABEL_NAME  128
#define TD_LABEL_PLACE 40
typedef struct {
    bool tape;                          /* path is the tape's file name without .m3u8; there is no place */
    bool new_name;                      /* false: only the place changed */
    char path[LIB_PATH_MAX], name[TD_LABEL_NAME], place[64];
} td_label_t;                 /* TD_EVT_UI_LABEL */
typedef struct { scape_t sc; bool play; } td_scape_t;

typedef struct { bool tape, songs; char path[LIB_PATH_MAX]; } td_delete_t;   /* tape: path is its file name without .m3u8; songs: they go too */
typedef struct { uint32_t id; } td_fx_req_t;       /* library id */
/* ids: malloc'd, the receiver frees them. first: the song to start at (0xFFFFFFFF = the top). */
/* often: shuffled, the songs played most tend to come first. mix: it is the one on the shelves. tape: the songs are those of this tape in Tapes/, which is played by its name then; "": none */
/* picks: with the mix: what is on it by a name, such as all of an artist (lib/pick.h); the receiver's, as ids */
typedef struct { uint32_t *ids, n, first; bool shuffle, mix, often; char tape[64]; pick_t *picks; uint32_t npicks; uint32_t start_ms; } td_list_req_t;      /* start_ms: into the first song */

typedef enum { TD_PLAY_STOPPED, TD_PLAY_PLAYING, TD_PLAY_PAUSED, TD_PLAY_WAITING } td_play_state_t;

typedef struct {
    uint32_t id;              /* library id */
    uint32_t queue_pos, queue_len;
    char     title[TD_META_STR];
    char     artist[TD_META_STR];
    char     album[TD_META_STR];
    char     genre[64];
    uint16_t track_no, track_total;
    uint32_t duration_ms;
    bool     anew;            /* it was asked for: heard once more, if it is the one that played */
    bool     radio;           /* a station: album is its name; title "" if it doesn't say what is on */
    char     route[48];       /* e.g. "AAC passthrough", "Opus → SBC": for the log, not shown */
} td_now_playing_t;           /* TD_EVT_PLAYBACK_TRACK */

typedef enum {
    TD_KEY_REC, TD_KEY_PLAY, TD_KEY_STOP, TD_KEY_PAUSE, TD_KEY_SPLIT,
    TD_KEY_REW, TD_KEY_FF, TD_KEY_VOL_UP, TD_KEY_VOL_DOWN,
    TD_KEY_MODE,                   /* the next source: phone > microphones     */
    TD_KEY_TOGGLE,                 /* a board's one button for both: PLAY, and PAUSE while it plays */
} td_key_t;
typedef struct { td_key_t key; bool long_press; } td_key_event_t;

/* Tape Deck runs its own event loop (task "td_evt", 12 KB stack) so handlers may
 * touch LVGL and the recorder without starving the system default loop. */
esp_err_t td_events_init(void);
esp_err_t td_post(td_event_id_t id, const void *data, size_t len);
esp_err_t td_subscribe(int32_t id, esp_event_handler_t handler, void *arg); /* ESP_EVENT_ANY_ID ok */
void      td_key(td_key_t key, bool long_press);
void      td_wind(int dir);        /* TD_EVT_WIND */
