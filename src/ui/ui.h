#pragma once
#include "lib/library.h"
#include "lib/pick.h"
/*
 * LVGL UI (800x480): the deck (record and play) and the browse screen (library
 * + speakers). All functions lock the display themselves and may be called
 * from any task.
 */
#include "audiofiles/media_read.h"
#include "app/app_state.h"
#include "audio/spk_out.h"
#include "audio/monitor.h"
#include "lib/lyrics.h"
#include "esp_err.h"

esp_err_t ui_init(void);                 /* display + touch, boot screen */
void      ui_show_deck(void);
bool      ui_deck_visible(void);
void      ui_play_position(uint32_t ms, uint32_t ago);  /* where in its song the phone is that is recorded from */
bool      ui_taping_visible(void);       /* over the library: what is recorded from a phone (ui_taping) */
void      ui_set_state(deck_state_t s);
void      ui_set_track(const td_track_meta_t *m);
void      ui_set_art(uint8_t *jpeg, size_t len);    /* takes ownership */
void      ui_set_source(const char *phone_name);    /* NULL = disconnected */
void      ui_phone_rests(bool rests);                 /* paused there: the red light blinks until the music goes on */
void      ui_set_pairing(bool on);                    /* a new phone can pair */
void      ui_ask_phone(const td_peer_t *p);         /* may it be recorded? NULL: it has gone */
void      ui_devices_changed(void);
void      ui_set_codec(const td_codec_info_t *c);
void      ui_flash_saved(const char *msg, uint32_t id);   /* with a button to name that recording */
void      ui_heard(const char *msg);                /* the song that is on in the room, while the deck stands idle. NULL: over */
void      ui_notice(const char *msg);               /* stays until a key is pressed; short, two lines. NULL: gone */
void      ui_progress(const char *line, const char *brief, void (*stop)(void));    /* of what goes on for long, such as an import: stays until NULL, with an X that calls stop. line: on the search page; brief: under the deck's name */
void      ui_flash(const char *msg);                /* message line, ~5 s */

/* play side */
void      ui_show_deck_anim(void);
void      ui_library_changed(void);
void      ui_mix_add(pick_by_t by, const char *name, uint32_t song);      /* any task: one more on the mix, all of an artist, a genre, a tape as that, or a song (then name NULL) */
void      ui_skipped(int by);                       /* the light in REW (-1) or F.FWD (1) blinks */
void      ui_set_now_playing(const td_now_playing_t *np);
void      ui_set_last(uint32_t id, uint32_t pos_ms);    /* at the start: the tape that is in, and where PLAY goes on */
void ui_set_last_station(const char *name, uint16_t fm);       /* the same, if it was the radio */
/* radio */
void      ui_show_radio(void);                      /* the page with the stations */
void      ui_radio_changed(void);                   /* radio_state() */
void      ui_stations_changed(void);                /* the directory has answered, or a station was saved */
void      ui_set_taping(bool on, bool paused);      /* what the radio plays is recorded */

void      ui_show_find(void);                       /* the search screen */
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
void      ui_speakers_cant(const char *why);                   /* on the dial: why no speaker can be looked for. why stays valid */
void      ui_find_speaker(void);                              /* the deck's tuning dial */
void      ui_speakers_clear(bool scanning);
void      ui_speakers_scanning(void);        /* it asks for that itself: TD_EVT_UI_SCAN */
bool      ui_speakers_open(void);
void      ui_speaker_found(const td_peer_t *p);
void      ui_speakers_done(void);
void      ui_set_modes(bool shuffle, uint8_t repeat);

typedef enum { FIND_CANT, FIND_CAN, FIND_BUSY } ui_find_t;                    /* on the internet: a song's timed lyrics, its album's cover */
void      ui_set_lyrics(lyrics_t *l, ui_find_t find);    /* takes what's in it; NULL: none */
void      ui_details_read(uint32_t id, const media_info_t *mi, const lib_origin_t *origin);     /* ui_details.c: what TD_EVT_UI_DETAILS asked for. mi NULL: the file can't be read */
void      ui_set_find(ui_find_t find);
void      ui_set_find_art(ui_find_t find);               /* the same for a cover for the song that plays */
/* ui_details.c, if that song's note is open: what it has, in a few words, and whether the rest can be looked for. text NULL: as it was */
typedef enum { UI_WORDS, UI_ART } ui_what_t;
void      ui_details_find(uint32_t id, ui_what_t what, ui_find_t find, const char *text);
void      ui_art_show(void);                             /* ui_art.c: the covers that were found, to pick one; again when there are more */
void      ui_covers_changed(void);                       /* an album has a cover now */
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
void      ui_set_nearby_places(const uint32_t *ms, int n, uint32_t heard_ms);      /* it is at one of these places in it now, and so much of it was heard */
void      ui_set_nearby_at(uint32_t ms);         /* and it is there in it now */
void      ui_set_nearby(const char *title, const char *artist, uint32_t id);    /* this song plays in the room; title NULL: it is over. A deck that is stopped shows it as its tape until then */
/* Its words in a window over whatever is shown (ui_lyrics_window) */
void      ui_pop_words(lyrics_t *l, const char *title, const char *artist, uint32_t ms, bool open);
void      ui_pop_words_over(void);
void      ui_set_heard_words(lyrics_t *l, ui_find_t find, uint32_t ms);          /* and that is where in it the room is now; l as in ui_set_lyrics */
void      ui_net_changed(void);                          /* Wi-Fi */
void      ui_group_news(void);                           /* the Tape Deck group */
void      ui_server_changed(void);                       /* the music server */
void      ui_settings_changed(void);                     /* after a setting changed */
void      ui_update_changed(const char *why_not);        /* update.h; why_not: it can't be done now, else NULL */
void      ui_settings_info(const char *storage, const char *about);
void      ui_wake(void);                                 /* a hardware key un-blanks the screen */
void ui_away(bool away);          /* dark at once, whatever happens, until it is back: the iPhone app in the background */
void ui_wake_by_touch(void);       /* likewise; the finger that is still there presses nothing */
bool ui_is_dark(void);
void ui_keep_lit(bool on);         /* the screen doesn't go dark by itself meanwhile */
