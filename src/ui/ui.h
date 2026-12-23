#pragma once
/*
 * LVGL UI (800x480): the deck (record and play) and the browse screen (library
 * + speakers). All functions lock the display themselves and may be called
 * from any task.
 */
#include "play/media_read.h"
#include "app/app_state.h"
#include "audio/spk_out.h"
#include "audio/monitor.h"
#include "lib/lyrics.h"
#include "esp_err.h"

esp_err_t ui_init(void);                 /* display + touch, boot screen */
void      ui_show_deck(void);
bool      ui_deck_visible(void);
void      ui_set_state(deck_state_t s);
void      ui_set_track(const td_track_meta_t *m);
void      ui_set_art(uint8_t *jpeg, size_t len);    /* takes ownership */
void      ui_set_source(const char *phone_name);    /* NULL = disconnected */
void      ui_set_pairing(bool on);                    /* a new phone can pair */
void      ui_ask_phone(const td_peer_t *p);         /* may it be recorded? NULL: it has gone */
void      ui_devices_changed(void);
void      ui_set_codec(const td_codec_info_t *c);
void      ui_flash_saved(const char *msg, uint32_t id);   /* with a button to name that recording */
void      ui_tape_named(const char *old, const char *name);
void      ui_notice(const char *msg);               /* stays until a key is pressed; short, two lines. NULL: gone */
void      ui_flash(const char *msg);                /* message line, ~5 s */

/* play side */
void      ui_show_browse(void);
void      ui_show_deck_anim(void);
bool      ui_browse_visible(void);
void      ui_library_changed(void);
void      ui_skipped(int by);                       /* the light in REW (-1) or F.FWD (1) blinks */
void      ui_note(const char *msg);                 /* like ui_flash, and on the library screen too */
void      ui_set_now_playing(const td_now_playing_t *np);
void      ui_set_last(uint32_t id, uint32_t pos_ms);    /* at the start: the tape that is in, and where PLAY goes on */
void ui_set_last_station(const char *name, uint16_t fm);       /* the same, if it was the radio */
/* radio */
void      ui_show_radio(void);                      /* the page with the stations */
void      ui_radio_changed(void);                   /* radio_state() */
void      ui_stations_changed(void);                /* the directory has answered, or a station was saved */
void      ui_set_taping(bool on, bool paused);      /* what the radio plays is recorded */

void      ui_set_play_state(td_play_state_t st);
void      ui_set_play_pos(uint32_t ms);
void      ui_set_volume(uint8_t v);                 /* 0..127, after a change: shown while the case is open */
void      ui_set_speaker(const char *name, bool connected);   /* NULL: none */
void      ui_pick_speaker(const td_peer_t *p, int n);         /* a list on the deck, after TD_EVT_UI_SPEAKERS */
void      ui_last_speaker(const char *name);                  /* at the start: the one from last time, "" for none */
void      ui_last_headset(const char *name);                  /* whose microphone can be recorded, "" for none */
const char *ui_headset(void);
bool      ui_radio_plays(void);
const char *ui_radio_rate(char *out, size_t cap);        /* " · 128 kbps", or nothing if the station doesn't say */
void      ui_find_speaker(void);                              /* the library's tuning dial */
void      ui_speakers_clear(bool scanning);
void      ui_speakers_scanning(void);        /* it asks for that itself: TD_EVT_UI_SCAN */
bool      ui_speakers_open(void);
void      ui_speaker_found(const td_peer_t *p);
void      ui_speakers_done(void);
void      ui_set_modes(bool shuffle, uint8_t repeat);

typedef enum { FIND_CANT, FIND_CAN, FIND_BUSY } ui_find_t;                    /* timed lyrics on the internet, for the song that plays */
void      ui_set_lyrics(lyrics_t *l, ui_find_t find);    /* takes what's in it; NULL: none */
void      ui_details_read(uint32_t id, const media_info_t *mi);     /* ui_details.c: what TD_EVT_UI_DETAILS asked for. mi NULL: the file can't be read */
void      ui_set_find(ui_find_t find);
void      ui_show_lyrics(void);                          /* as if LYRICS had been tapped */
void      ui_set_sing(sing_t mic);                       /* the microphone being sung into */

void      ui_set_monitor(monitor_t m);                   /* where the recording is heard */

/* the inputs of a USB interface */
void      ui_show_inputs(void);
bool      ui_phone_to_opus(void);               /* the phone sends no AAC. This and the next: under the display lock */
void      ui_tape_left(char *b, size_t n);      /* the bitrate, if one is set, and the hours that leaves */
void      ui_show_levels(void);                 /* the microphone's level, under the button in the top bar */
void      ui_inputs_changed(void);

/* workbench */
void      ui_show_workbench(void);
void      ui_workbench_changed(void);
void      ui_workbench_say(const char *msg);

/* settings, screen */
void      ui_show_settings(void);
void      ui_show_history(void);
void      ui_net_changed(void);                          /* Wi-Fi */
void      ui_server_changed(void);                       /* the music server */
void      ui_settings_changed(void);                     /* after a setting changed */
void      ui_update_changed(const char *why_not);        /* update.h; why_not: it can't be done now, else NULL */
void      ui_settings_info(const char *storage, const char *about);
void      ui_wake(void);                                 /* a hardware key un-blanks the screen */
void ui_wake_by_touch(void);       /* likewise; the finger that is still there presses nothing */
bool ui_is_dark(void);
