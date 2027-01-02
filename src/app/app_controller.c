/*
 * The controller: the only place that changes deck state. Every input (board
 * buttons, touch keys) and every subsystem event arrives here on the Tape Deck
 * event loop, so state changes are serialised without locks.
 */
#include "app/app_controller.h"
#include "app/psram.h"
#include "app/app_state.h"
#include "app/inputs.h"
#include "bt/bt_sink.h"
#include "bt/bt_source.h"
#include "bt/bt_avrc_play.h"
#include "play/play_queue.h"
#include "audiofiles/media_read.h"
#include "play/player.h"
#include "radio/directory.h"
#include "radio/radio.h"
#include "radio/art.h"
#include "radio/words.h"
#include "lib/labels.h"
#include "lib/cover.h"
#include "lib/library.h"
#include "lib/playlist.h"
#include "lib/plays.h"
#include "lib/thumbs.h"
#include "lib/extras.h"
#include "lib/history.h"
#include "lib/names.h"
#include "app/clock.h"
#include "rec/rec_files.h"
#include "rec/recorder.h"
#include "server/server.h"
#include "ui/ui.h"
#include "audio/mic.h"
#include "audio/usb_mic.h"
#include "audio/spk_out.h"
#include "audio/usb_spk.h"
#include "audio/monitor.h"
#include "app/power.h"
#include "app/awake.h"
#include "net/net_wifi.h"
#include "net/net_clock.h"
#include "net/group.h"
#include "net/near.h"
#include "app/volume.h"
#include "bt/bt_core.h"
#include "bt/bt_known.h"
#include "lib/lyrics.h"
#include "work/jobs.h"
#include "work/listener.h"
#include "bt/bt_mic.h"
#include "app/led.h"
#if defined(ESP_PLATFORM) && !defined(TD_APP)
#include "ui/ui_taping.h"
#include "ui/ui_speakers.h"
#endif
#include "board/board.h"
#include "board/amp_pick.h"
#ifdef TD_AMP_MA12070P
#include "nvs.h"
#endif
#include "esp_log.h"
#include "esp_app_desc.h"
#include "esp_system.h"
#include "app/update.h"
#ifdef TD_HEADLESS
#include "board/headless.h"
#endif
#include "esp_idf_version.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include <sys/stat.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "ctrl";

/* ---- keys -> state ------------------------------------------------------------------ */
static bool is_rec_state(deck_state_t s) { return s == DECK_REC_STANDBY || s == DECK_RECORDING || s == DECK_REC_PAUSED; }
static bool mic_source(void);
static const vol_of_t k_vol_here = { .kind = VOL_BOARD };
#ifdef TD_AMP_MA12070P                      /* external speakers on an amplifier of their own, and as loud as was set for them */
static const vol_of_t k_vol_ext = { .kind = VOL_BOARD, .id = { 1 } };
static const vol_of_t *vol_here(void) { return amp_external() && !amp_missing() ? &k_vol_ext : &k_vol_here; }
#else
static const vol_of_t *vol_here(void) { return &k_vol_here; }
#endif
static vol_of_t s_vol_usb = { .kind = VOL_USB }, s_vol_bt;       /* s_vol_bt.kind is VOL_NONE while no speaker is connected */
static esp_timer_handle_t s_vol_timer;
static monitor_t s_mon;                    /* as asked for; kept from one tape to the next when it's a phone */

/* what is asked for, where it can be. A microphone isn't heard on the deck's own speaker: it would howl. */
static void monitor_apply(void)
{
    if ((s_mon == MON_BOARD && mic_source()) || (s_mon == MON_USB && !usb_spk_ready())) s_mon = MON_OFF;
    const monitor_t to = is_rec_state(app_state_get()) ? s_mon : MON_OFF;
    if (to) {
        spk_out_volume(volume_get(vol_here()));
        usb_spk_volume(volume_get(&s_vol_usb));
        spk_out_sing(SING_OFF, app_settings()->sing_level, app_settings()->sing_echo);
    }
    monitor_set(to, mic_source());
    ui_set_monitor(monitor_on());
}

static void go(deck_state_t s)
{
    if (is_rec_state(app_state_get()) && !is_rec_state(s)) {
        monitor_set(MON_OFF, false);       /* playing may want the same speaker */
        if (mic_source()) s_mon = MON_OFF;
    }
    app_state_request(s);
    monitor_apply();
    ui_set_state(app_state_get());
}

static void next_monitor(void)
{
    if (!is_rec_state(app_state_get())) return;
    const bool mic = mic_source(), usb = usb_spk_ready(), here = !mic && spk_out_present();
    const monitor_t to = s_mon == MON_OFF ? (usb ? MON_USB : here ? MON_BOARD : MON_OFF) : s_mon == MON_USB && here ? MON_BOARD : MON_OFF;
    if (s_mon == MON_OFF && to == MON_OFF) { ui_flash(mic ? "To hear the mic, plug in USB headphones" : "Plug in a USB speaker to listen"); return; }
    s_mon = to;
    monitor_apply();
    ui_flash(monitor_on() == MON_OFF ? "Monitor off" : to == MON_BOARD ? "You hear it on this device" : mic ? "Over USB: use headphones if it howls" : "You hear it over USB");
}

static bool is_play_state(deck_state_t s) { return s == DECK_SPEAKER_PICK || s == DECK_PLAYING || s == DECK_PAUSED; }
static bool     s_kept;                    /* the song that plays has been looked at by keep_served */
static uint32_t s_last_id = LIB_NONE;      /* last song played: PLAY resumes the list there */
static uint32_t s_last_ms;                 /* and where in it, for a server's: those aren't in app_resume */

/* ---- the board's own speaker and a USB one, first in the list; addresses no Bluetooth device has ---- */
static const td_peer_t k_here = { .name = "This device", .rssi = -40 };
static td_peer_t s_usb = { .bda = { 0, 0, 0, 0, 0, 1 }, .rssi = -40 };          /* its name comes with it */
static bool is_peer(const td_peer_t *p, const td_peer_t *q) { return !memcmp(p->bda, q->bda, sizeof p->bda); }
static sing_t s_sing;

#ifdef TD_AMP_MA12070P
static const td_peer_t k_ext = { .bda = { 0, 0, 0, 0, 0, 2 }, .name = "External speakers", .rssi = -40 };
static bool is_here(const td_peer_t *p) { return is_peer(p, &k_here) || is_peer(p, &k_ext); }       /* both are OUT_BOARD */
static const char *here_name(void) { return amp_external() && !amp_missing() ? k_ext.name : k_here.name; }
static void external_load(void)
{
    nvs_handle_t h;
    bool on = false;
    size_t len = sizeof on;
    if (nvs_open("deck", NVS_READONLY, &h) != ESP_OK) return;
    if (nvs_get_blob(h, "external", &on, &len) == ESP_OK && len == sizeof on) amp_pick(on);
    nvs_close(h);
}
static void external_pick(bool on)
{
    nvs_handle_t h;
    const bool was = amp_external();
    spk_out_volume(volume_get(on ? &k_vol_ext : &k_vol_here));      /* first: what suits one is too loud on the other */
    amp_pick(on);                           /* picked once more: a silent amplifier is asked again */
    if (was == on || nvs_open("deck", NVS_READWRITE, &h) != ESP_OK) return;
    if (nvs_set_blob(h, "external", &on, sizeof on) == ESP_OK) nvs_commit(h);
    nvs_close(h);
}
#else
static bool is_here(const td_peer_t *p) { return is_peer(p, &k_here); }
static const char *here_name(void) { return k_here.name; }
#endif

static void speakers_clear(bool scanning)
{
    ui_speakers_clear(scanning);
    if (spk_out_present()) ui_speaker_found(&k_here);
#ifdef TD_AMP_MA12070P
    if (spk_out_present()) ui_speaker_found(&k_ext);
#endif
    if (usb_spk_ready()) ui_speaker_found(&s_usb);
}

/* the ones it can play to right away, for the list on the deck */
static void offer_speakers(void)
{
    static td_peer_t p[KNOWN_EACH + 3] IN_PSRAM;
    static known_t k[KNOWN_MAX] IN_PSRAM;
    int n = 0;
    if (spk_out_present()) p[n++] = k_here;
#ifdef TD_AMP_MA12070P
    if (spk_out_present()) p[n++] = k_ext;
#endif
    if (usb_spk_ready()) p[n++] = s_usb;
    const int all = known_list(k);
    for (int i = 0; i < all && n < KNOWN_EACH + 3; i++) {
        if (k[i].kind != KNOWN_SPEAKER) continue;
        p[n] = (td_peer_t){ 0 };
        memcpy(p[n].bda, k[i].bda, sizeof p[n].bda);
        snprintf(p[n++].name, sizeof p->name, "%s", k[i].name[0] ? k[i].name : "Speaker");
    }
    ui_pick_speaker(p, n);
}

static bool s_picked;                       /* the user picked the speaker being connected */
static bool s_called;                       /* … by asking for "a Bluetooth speaker": the one of last time. No answer: the dial to find one comes */

static void speaker_ready(const char *name)
{
    ui_set_speaker(name, true);
}

static void set_sing(sing_t mic)
{
    const deck_settings_t *c = app_settings();
    s_sing = mic;
    spk_out_sing(mic, c->sing_level, c->sing_echo);
    ui_set_sing(mic);
}

/* one of the three; the others are let go */
/* Bluetooth may have gone off since the music stopped (bt_rest): it comes back with the speaker of last time */
static void speaker_on(void)
{
    if (app_settings()->output == OUT_BT && !bt_source_connected() && bt_source_enable() != ESP_OK) ui_flash("Bluetooth can't start: too little memory is free");
}
static void play_on(void) { speaker_on(); player_pause(false); }

static void play_to(output_t out)
{
    deck_settings_t *c = app_settings();
    if (c->output != out) { c->output = (uint8_t)out; app_settings_save(); }
    if (out != OUT_BOARD) set_sing(SING_OFF);
    spk_out_volume(volume_get(vol_here()));
    usb_spk_volume(volume_get(&s_vol_usb));
    spk_out_select(out == OUT_BOARD);
    usb_spk_select(out == OUT_USB);
    if (out == OUT_BT) { bt_source_enable(); return; }
    bt_source_disconnect();
    if (out == OUT_BOARD || usb_spk_ready()) speaker_ready(out == OUT_USB ? s_usb.name : here_name());
    else ui_set_speaker(s_usb.name, false);
}

/* karaoke: off, the USB microphone if there is one, the deck's own, off */
static void next_sing(void)
{
    if (app_settings()->output != OUT_BOARD) { ui_flash("To sing, pick This device as the speaker"); return; }
    sing_t to = s_sing == SING_OFF ? (usb_mic_ready() ? SING_USB : SING_BOARD) : s_sing == SING_USB ? SING_BOARD : SING_OFF;
    set_sing(to);
    ui_flash(to == SING_OFF ? "Microphone off" : to == SING_USB ? "Sing into the USB microphone" : "Sing close to the deck. If it howls, turn it down");
}

static void last_speaker(void)
{
    char last[64] = "";
    bt_source_last_name(last, sizeof last);
    ui_last_speaker(last);
}

/* The one whose microphone can be recorded, for the list of sources. Without one that source is gone. */
static void last_headset(void)
{
    char name[64] = "";
    uint8_t bda[6];
    const bool have = bt_source_headset(bda, name, sizeof name);
    ui_last_headset(!have ? "" : name[0] ? name : "Bluetooth headset");
    if (have || app_settings()->rec_source != REC_SRC_BT || is_rec_state(app_state_get())) return;
    app_settings()->rec_source = REC_SRC_MIC;
    app_settings_save();
    ui_settings_changed();
}

/* no Bluetooth speaker ever connected, or it was forgotten: the deck plays by itself */
static void own_speaker(void)
{
    uint8_t bda[6];
    if (app_settings()->output != OUT_BT || !spk_out_present() || bt_source_last(bda)) return;
    if (is_play_state(app_state_get())) play_to(OUT_BOARD);
    else app_settings()->output = OUT_BOARD;
}

static void enter_play(void)
{
    if (is_play_state(app_state_get())) return;
    if (app_state_get() != DECK_STOPPED) go(DECK_STOPPED);
    uint8_t *out = &app_settings()->output;
    if ((*out == OUT_BOARD && !spk_out_present()) || (*out == OUT_USB && !usb_spk_ready())) *out = OUT_BT;    /* it isn't there today */
    own_speaker();
    speakers_clear(*out == OUT_BT);
    set_sing(SING_OFF);
    go(DECK_SPEAKER_PICK);
    if (*out != OUT_BT) play_to(*out);
}

/* ---- radio: played like a tape, and REC records what plays ---- */
static bool s_told;                        /* the directory: somebody listens to this one */

static void end_radio_tape(void)           /* the radio itself plays on */
{
    if (!recorder_radio()) return;
    recorder_stop();
    app_state_request(app_state_get());    /* what is kept awake for it */
    ui_set_taping(false, false);
}

static void card_full(void)
{
    ui_notice("The SD card is full: no room to record");
}

static void start_radio_tape(void)
{
#ifdef TD_STORE                             /* the apps for the App Store don't save what others send */
    ui_flash("This version doesn't record the radio");
#else
    if (recorder_radio()) { if (recorder_is_paused()) { recorder_pause(false); ui_set_taping(true, false); } return; }
    if (recorder_full()) { card_full(); return; }
    station_t s;
    radio_station(&s);
    recorder_radio_station(s.name, s.url);
    recorder_new_tape();
    if (recorder_start(REC_IN_RADIO, NULL, false) != ESP_OK) { ui_flash("Can't record: is there an SD card?"); return; }
    app_state_request(app_state_get());
    ui_set_taping(true, false);
    if (app_state_get() == DECK_PAUSED) play_on();        /* nothing comes from a paused radio */
#endif
}

static void say_if_waiting(void)
{
    speaker_on();
    if (!player_can_start()) ui_flash("Calling the speaker. For another, tap the top right");
}

static void tune(const station_t *s)
{
#ifdef TD_NO_RADIO                          /* the boards (src/CMakeLists.txt): most stations want https, which they don't have */
    (void)s;
    ui_flash("This deck has no internet radio");
    return;
#endif
    enter_play();
    end_radio_tape();
    s_told = false;
    say_if_waiting();
    app_station_set(s);
    player_radio(s);
}

/* only when something is skipped: on a stopped deck the keys do nothing, without light or sound */
static bool s_skipped;
static void skipped(int by) { s_skipped = true; ui_skipped(by); }

static void next_station(int by)
{
    const int n = saved_count();
    station_t s;
    radio_station(&s);
    const int at = saved_find(&s), to = n ? (at < 0 ? (by > 0 ? 0 : n - 1) : (at + by + n) % n) : -1;
    if (to < 0 || to == at || !saved_get(to, &s)) { ui_flash("Save more stations to switch here"); return; }
    skipped(by);
    tune(&s);
}

#ifdef TD_NET                               /* the apps: a phone has the internet without Wi-Fi, too */
#define RADIO_OFFLINE "No internet: the radio needs it"
#else
#define RADIO_OFFLINE "No Wi-Fi: the radio needs it"
#endif
static void radio_event(void)
{
    if (radio_is_song()) { ui_radio_changed(); return; }       /* the player sees to those */
    const radio_state_t rs = radio_state();
    const radio_trouble_t why = radio_trouble();
    station_t s;
    radio_station(&s);
    if (rs == RADIO_ON && !s_told) { s_told = true; dir_listening(&s); }
    if (rs == RADIO_OFF && why) {
        end_radio_tape();                  /* what was recorded is kept */
        static const char *const say[] = { [RADIO_NO_WIFI] = RADIO_OFFLINE, [RADIO_NO_ANSWER] = "The station doesn't answer", [RADIO_REFUSED] = "The station isn't there any more",
                                           [RADIO_CANT_PLAY] = "The deck can't play this station's sound", [RADIO_NO_MEMORY] = "Not enough memory for the radio" };
        ui_flash(say[why]);
    }
    ui_radio_changed();
}

static bool s_scanning;                    /* a library scan is running */

/* The tape that is in: the songs picked last, whether an album, a mix or three tapes, in their own order. NULL: the whole library.
 * The card has it too, for after a restart; without a server's songs, which are other ones by then. */
#define TAPE_FILE TD_ROOT "/.tape"
static pick_t *s_tape;                      /* said, not listed (lib/pick.h) */
static uint32_t s_ntape;
static uint32_t s_nbase;                   /* so many of the picks were put in; the one after them is what was added from the shelves while it played */
static _Atomic bool s_tape_mix;                    /* it is the mix from the library, and changes with it */
static bool s_tape_on;                     /* it is what the player has */
bool app_mix_in(void) { return s_tape_mix; }
/* What a request from the screen says, as picks: its songs or its tape, then what it has by a name. Takes what the request holds */
static pick_t *req_picks(const td_list_req_t *r, uint32_t *n)
{
    const bool tape = r->tape[0] != 0, list = tape || r->n;
    const uint32_t m = (list ? 1 : 0) + r->npicks;
    pick_t *p = m ? calloc(m, sizeof *p) : NULL;
    *n = 0;
    if (!p) { free(r->ids); pick_free(r->picks, r->npicks); return NULL; }
    if (tape) { pick_named(&p[0], PICK_TAPE, r->tape, NULL); free(r->ids); }
    else if (r->n) { p[0].by = PICK_SONGS; p[0].ids = r->ids; p[0].n = r->n; }
    else free(r->ids);
    if (r->npicks) memcpy(p + (list ? 1 : 0), r->picks, r->npicks * sizeof *p);      /* and what they hold */
    free(r->picks);
    p[0].often = r->often;
    *n = m;
    return p;
}
static void tape_is(pick_t *p, uint32_t n)        /* takes them */
{
    s_tape_mix = s_tape_on = false;
    pick_free(s_tape, s_ntape);
    s_tape = p;
    s_nbase = s_ntape = p ? n : 0;
    if (!pick_save(TAPE_FILE, s_tape, s_ntape)) ESP_LOGW(TAG, "can't write down which tape is in");
}
static bool on_tape(uint32_t id)
{
    return picks_take(s_tape, s_ntape, id);
}
static uint32_t tape_first(void)                  /* its first song that is there */
{
    uint32_t id = LIB_NONE, x;
    picked_t *v = s_ntape ? picked_open(s_tape, s_ntape) : NULL;
    while (v && id == LIB_NONE && picked_next(v, &x)) if (library_in(x)) id = x;
    picked_close(v);
    return id;
}
static bool play_tape(uint32_t id, uint32_t start_ms)
{
    if (!on_tape(id) || !library_in(id)) return false;      /* not from it, as after listening in the workbench */
    pick_t *mine = pick_copy(s_tape, s_ntape);               /* the player's to keep */
    if (!mine) return false;
    enter_play();
    end_radio_tape();
    say_if_waiting();
    player_play_picks_at(mine, s_ntape, id, app_settings()->shuffle, start_ms);
    s_tape_on = true;
    return true;
}

static void play_from_at(uint32_t id, uint32_t start_ms);
static void play_from(uint32_t id) { play_from_at(id, 0); }

static uint32_t s_near = LIB_NONE, s_near_begin;   /* the song that is on in the room, which the deck shows as its tape, though PLAY goes on with the one that is in; when it began, by esp_timer in ms */
static bool     s_near_placed;                      /* that is known */
/* The same song also while a tape is paused, for its words; the file whose place is known; the ones whose words were asked for; whether their window opened */
static uint32_t s_room = LIB_NONE, s_room_file = LIB_NONE, s_room_asked[2] = { LIB_NONE, LIB_NONE };
static bool     s_room_up, s_room_quiet;            /* quiet: nobody tapped, so nobody wants to know that there are none */
static uint32_t s_rest = LIB_NONE, s_rest_told = LIB_NONE;     /* the song on the tape that is in; the one the deck offers searches for while it is stopped */

/* PLAY with nothing chosen: the station, or the song and spot, from last time */
#ifdef TD_STORE
#define NO_SONGS "No songs yet: import some in SETTINGS"
#else
#define NO_SONGS "No songs yet: record some first"
#endif
static void play_resume(void)
{
#ifndef TD_NO_RADIO
    static station_t st IN_PSRAM;
    if (app_station_get(&st)) { tune(&st); return; }
#endif
    if (app_state_get() == DECK_STOPPED && !library_count()) { enter_play(); ui_flash(NO_SONGS); return; }
    deck_resume_t r;
    app_resume_get(&r);
    uint32_t id = s_last_id, ms = 0;
    if (id != LIB_NONE && library_served(id)) ms = s_last_ms;
    else if (r.id != LIB_NONE && library_in(r.id)) { id = r.id; ms = r.pos_ms; }
    if (s_ntape && (id == LIB_NONE || !library_in(id) || (s_tape_mix && !on_tape(id)))) {      /* a mix that was just made: from its first song */ const uint32_t x = tape_first(); if (x != LIB_NONE) id = x, ms = 0; }
    if (!play_tape(id, ms)) play_from_at(id, ms);
}

static void play_from_at(uint32_t id, uint32_t start_ms)
{
    enter_play();
    end_radio_tape();
    if (!library_count()) { ui_flash(s_scanning ? "Still reading the card…" : NO_SONGS); return; }
    if (id == LIB_NONE || !library_in(id)) {
        lib_track_t t;
        id = library_at(0, &t) ? t.id : 0;
    }
    say_if_waiting();
    player_play_at(id, app_settings()->shuffle, start_ms);
    s_tape_on = false;
}

/* what is being listened to; NULL: nothing */
static const vol_of_t *listening(void)
{
    const deck_state_t st = app_state_get();
    if (is_rec_state(st)) return monitor_on() == MON_USB ? &s_vol_usb : monitor_on() == MON_BOARD ? vol_here() : NULL;
    switch (app_settings()->output) {
    case OUT_BOARD: return vol_here();
    case OUT_USB:   return usb_spk_ready() ? &s_vol_usb : NULL;
    default:        return s_vol_bt.kind ? &s_vol_bt : NULL;
    }
}

static void save_soon(void *arg) { (void)arg; td_post(TD_EVT_VOLUME_SAVE, NULL, 0); }

static void keep_volume(const vol_of_t *of, uint8_t v)
{
    char m[32];
    volume_set(of, v);
    esp_timer_stop(s_vol_timer);                /* the flash is written once it has been left alone */
    esp_timer_start_once(s_vol_timer, 3000000);
#ifdef TD_NO_DECK                            /* a board without the deck screen: the slider in the list of outputs shows it */
    (void)m;
#else
    snprintf(m, sizeof m, "VOLUME %u%%", (unsigned)((v * 100 + 63) / 127));
    ui_flash(m);
#endif
}

static void change_volume(int delta, bool by_phone)
{
    const vol_of_t *of = listening();
    if (!of) { ui_flash("No speaker is connected"); return; }
    if (of->kind == VOL_BT && !bt_avrc_play_has_volume()) { ui_flash("Use the speaker's own volume buttons"); return; }
    int v = (int)volume_get(of) + delta;
    v = v < 0 ? 0 : v > 127 ? 127 : v;
    if (of->kind == VOL_BT) bt_avrc_play_volume((uint8_t)v);
    else if (of->kind == VOL_USB) usb_spk_volume((uint8_t)v);
    else spk_out_volume((uint8_t)v);
    keep_volume(of, (uint8_t)v);
    ui_set_volume((uint8_t)v);
    if (!by_phone && is_rec_state(app_state_get())) bt_sink_volume((uint8_t)v);
}
bool app_heard_here(void) { return is_rec_state(app_state_get()) && monitor_on() != MON_OFF; }
int app_volume(void) { const vol_of_t *of = listening(); return of ? (int)volume_get(of) : -1; }

/* ---- microphones ---- */
static bool mic_source(void) { return app_settings()->rec_source != REC_SRC_PHONE; }
static const char *mic_failed(void)
{
    if (app_settings()->rec_source == REC_SRC_BT) return bt_mic_known() ? "The headset didn't start" : "Connect a headset first, at the top right";
    return app_settings()->rec_source != REC_SRC_USB ? "The microphones didn't start" : usb_mic_ready() ? "The USB microphone didn't start" : "Plug in a USB microphone";
}

static void set_mic_level(bool automatic, int level)
{
    deck_settings_t *cfg = app_settings();
    cfg->mic_auto = automatic;
    cfg->mic_level = (uint8_t)(level < 0 ? 0 : level >= MIC_LEVELS ? MIC_LEVELS - 1 : level);
    mic_set_level(cfg->mic_auto, app_mic_level());
}

/* the source or type changed while the deck was ready to record */
static void rearm(void)
{
    if (app_state_get() != DECK_REC_STANDBY) return;
    monitor_set(MON_OFF, false);
    app_state_rearm();
    monitor_apply();
    if (app_state_get() == DECK_STOPPED) ui_flash(mic_failed());
}

/* ---- settings ---- */
static void settings_info(void)
{
    char st[160], ab[200];
    uint64_t tot, fr;
    if (board_sd_space(&tot, &fr)) {
        lib_status_t l;
        char takes[40] = "";
        library_status(&l);
        if (l.whole && l.bytes) snprintf(takes, sizeof takes, "The music takes %.1f GB\n", l.bytes / 1e9);
        snprintf(st, sizeof st, "%u songs in the library\n%s%.1f GB free of %.1f GB",
                 (unsigned)library_count(), takes, fr / 1e9, tot / 1e9);
    } else {
        snprintf(st, sizeof st, "No SD card");
    }
    const esp_app_desc_t *d = esp_app_get_description();
#ifdef TD_STORE
    snprintf(ab, sizeof ab, "Tape Deck %s\nbuilt %s %s", update_version(), d->date, d->time);
#else
    snprintf(ab, sizeof ab, "Tape Deck %s\nESP-IDF %s, built %s %s\nRecord off the radio.",
             update_version(), esp_get_idf_version(), d->date, d->time);
#endif
    ui_settings_info(st, ab);
}

/* New firmware: the deck restarts at the end, so nothing may be going on, and until then nothing begins: not what was tapped before and
 * took its time either (handle). The screen asks nothing of the library meanwhile (ui_settings_update) */
static void update_asked(bool install)
{
    const deck_state_t st = app_state_get();
    get_info_t g;
    sv_get_info(&g);
    if (!install) { ui_update_changed(NULL); update_check(); }
    else if ((st != DECK_STOPPED && !is_play_state(st)) || recorder_radio()) ui_update_changed("Finish the recording first, then try again");
    else if (s_scanning || g.busy || jobs_busy()) ui_update_changed("Songs are still being worked on. Try again later");
#ifdef TD_HEADLESS
    else if (headless_busy()) ui_update_changed("A browser is still sending or saving songs. Try again later");
#endif
    else {
        if (st != DECK_STOPPED && st != DECK_SPEAKER_PICK) go(DECK_STOPPED);        /* the boards have no key for it on the screen */
        update_install();
    }
}

/* The group rests while new firmware is put in, and on a board from the moment it waits for something to record until that is over: the card, which
 * may be slow, and the antenna are the tape's. The others hear that it goes, and ask it for nothing. And as long as its card is gone: it tried to
 * write down 36,000 songs it couldn't read, over and over. A card that comes back is a new start */
static bool s_updating, s_no_card;
static void group_too(void)
{
#ifdef TD_APP
    group_rest(s_updating);
#else
    group_rest(s_updating || s_no_card || is_rec_state(app_state_get()) || recorder_radio());
#endif
}

static void update_moved(void)
{
    up_info_t i;
    update_info(&i);
    ui_update_changed(NULL);
    s_updating = i.state == UP_INSTALLING || i.state == UP_READY;
    group_too();
    if (i.state != UP_READY) return;
    app_resume_flush();
    vTaskDelay(pdMS_TO_TICKS(1500));                /* to be read */
    esp_restart();
}

static void apply_setting(const td_setting_change_t *c)
{
    deck_settings_t *cfg = app_settings();
    deck_state_t st = app_state_get();
    bool writing = st == DECK_RECORDING || st == DECK_REC_PAUSED;
    int32_t v = c->value;
    switch (c->which) {
    case TD_SET_REC_SOURCE:
    case TD_SET_OPUS_KBPS:
        if (writing) { ui_flash("Stop recording to change this"); return; }
        if (c->which == TD_SET_REC_SOURCE) cfg->rec_source = (uint8_t)v;
        else cfg->opus_bitrate_kbps = (uint16_t)v;
        if (c->which != TD_SET_OPUS_KBPS) rearm();
        ui_set_state(app_state_get());
        break;
    case TD_SET_MIC_VOICE:
        if (writing) { ui_flash("Stop recording to change this"); return; }
        if (!mic_source()) return;
        cfg->voice[cfg->rec_source] = v;
        if (v && app_mic_raw()) { cfg->voice[cfg->rec_source] = false; ui_flash("Voice mode takes one or two inputs"); return; }
        mic_set_voice(v);
        rearm();                                /* to WAV, a USB microphone is recorded raw without it */
        ui_set_state(app_state_get());
        break;
    case TD_SET_MIC_WAV:
    case TD_SET_USB_KHZ:
        if (writing) { ui_flash("Stop recording to change this"); return; }
        if (c->which == TD_SET_MIC_WAV) cfg->mic_to = (uint8_t)v; else cfg->usb_khz = (uint8_t)v;
        rearm();
        ui_set_state(app_state_get());
        break;
    case TD_SET_PREREC:         cfg->prerec_s = (uint8_t)v; rearm(); break;
    case TD_SET_SING_LEVEL:     cfg->sing_level = (uint8_t)v; set_sing(s_sing); break;
    case TD_SET_SING_ECHO:      cfg->sing_echo = v; set_sing(s_sing); break;
    case TD_SET_MIC_AUTO:       set_mic_level(v, cfg->mic_level); break;
    case TD_SET_MIC_LEVEL:      set_mic_level(false, v); break;
    case TD_SET_AUTO_SPLIT:     cfg->auto_split_tracks = v; break;
    case TD_SET_KEEP_PARTIAL:   cfg->keep_partial_tracks = v; break;
    case TD_SET_SHUFFLE:        cfg->shuffle = v; player_set_shuffle(v); break;
    case TD_SET_REPEAT:         cfg->repeat = (uint8_t)v; break;
    case TD_SET_SOUNDS: case TD_SET_NEARBY: break;        /* not used any more */
    case TD_SET_LED_MIRROR:     cfg->led_mirror = v; break;
    case TD_SET_HISTORY:        cfg->history = v; history_enable(v); break;
#ifdef TD_STORE
    case TD_SET_KEEP_SERVED: case TD_SET_GROUP_ONLY: return;             /* always off, always on: app_state.c */
#else
    case TD_SET_KEEP_SERVED:    cfg->keep_served = v; break;
    case TD_SET_GROUP_ONLY:     cfg->others_play = !v; break;            /* net/group looks at each connection */
#endif
    case TD_SET_CLOCK: case TD_SET_ZONE: case TD_SET_DEVICES: case TD_SET_WIFI: case TD_SET_SERVER: case TD_SET_GROUP: return;       /* have a page of their own */
    }
    app_settings_save();
    ui_settings_changed();
}

/* before each file: recording has the card to itself, and the lists follow along every 2 s */
static void scan_tick(void)
{
    static TickType_t last;
    static uint32_t shown;
    while (app_state_get() == DECK_RECORDING || recorder_radio()) vTaskDelay(pdMS_TO_TICKS(1000));
    TickType_t now = xTaskGetTickCount();
    if (now - last < pdMS_TO_TICKS(2000)) return;
    last = now;
    lib_status_t s;
    library_status(&s);
    if (s.added != shown) td_post(TD_EVT_LIBRARY_PROGRESS, NULL, 0);
    shown = s.added;
}

static pthread_mutex_t s_count = PTHREAD_MUTEX_INITIALIZER;
static void count_plays_now(void)
{
    if (plays_all(library_unheard, library_played)) {
        library_heard_done();
        plays_info_t i;
        plays_last(&i);
        ESP_LOGI(TAG, "plays of %u songs, %u new lines in %u files%s%s", (unsigned)i.rows, (unsigned)i.lines, (unsigned)i.files, i.anew ? ", counted anew" : "", i.written ? ", kept" : "");
        return;
    }
    ESP_LOGW(TAG, "no table of plays: reading the whole history");
    library_unheard();
    history_played_all(library_heard, scan_tick);
    library_heard_done();
}
static void count_plays(void) { pthread_mutex_lock(&s_count); count_plays_now(); pthread_mutex_unlock(&s_count); }

/* what was played on the other devices of the group counts here, too */
static _Atomic bool s_recounts;
static void recount_task(void *arg)
{
    count_plays();
    s_recounts = false;
    ui_library_changed();
    awake_release(arg);
    vTaskDeleteWithCaps(NULL);       /* its stack is in PSRAM */
}
static void recount(void)
{
    if (s_recounts) return;
    s_recounts = true;
    awake_t *h = awake_acquire("counting plays");
    if (xTaskCreatePinnedToCoreWithCaps(recount_task, "plays", 8192, h, 2, NULL, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) { s_recounts = false; awake_release(h); }
}

static void scan_task(void *arg)
{
    count_plays();                                          /* for shuffle and the play counts: the songs known from the index */
    library_scan(scan_tick);
    lib_status_t s;
    library_status(&s);
    if (s.added) count_plays();                             /* and the ones just found */
    td_post(TD_EVT_LIBRARY_REBUILT, NULL, 0);
    awake_release(arg);
    vTaskDeleteWithCaps(NULL);       /* its stack is in PSRAM */
}

/* checks the card for new, changed and removed songs; everything works meanwhile */
static void start_scan(void)
{
    if (s_scanning) return;
    s_scanning = true;
    awake_t *h = awake_acquire("reading the card");
    if (xTaskCreatePinnedToCoreWithCaps(scan_task, "libscan", 12288, h, 2, NULL, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) { s_scanning = false; awake_release(h); }
}

static void scan_info(void)
{
    lib_status_t s;
    library_status(&s);
    char m[120];
    if (s.scanning) {
        snprintf(m, sizeof m, "Reading the card: %u songs so far (%u new)", (unsigned)library_count(), (unsigned)s.added);
        ui_settings_info(m, NULL);
        return;
    }
    settings_info();
    if (s.full) snprintf(m, sizeof m, "The library is full at %u songs", (unsigned)library_count());
    else if (s.added) snprintf(m, sizeof m, "Library: %u song%s added", (unsigned)s.added, s.added == 1 ? "" : "s");
    else return;
    ui_flash(m);
}

static void start_tape(void)
{
    if (app_settings()->rec_source == REC_SRC_BT && !bt_mic_ready()) ui_flash("Waiting for the headset");
    else go(DECK_RECORDING);
    if (app_state_get() == DECK_RECORDING) ui_notice(NULL);
}

/* ---- timed lyrics from the internet ---- */
/* The user's own .lrc file is never replaced, so with one there is nothing to look for */
static ui_find_t words_find_state(uint32_t id, bool timed)
{
#if defined(TD_STORE) || defined(TD_NO_LYRICS_FIND)     /* the apps for the App Store look for none, nor do the boards */
    (void)id;
    (void)timed;
    return FIND_CANT;
#else
    char song[LIB_PATH_MAX];
    library_path(id, song);
    if (timed || (!library_served(id) && lyrics_beside(song))) return FIND_CANT;
    return words_busy(song) ? FIND_BUSY : FIND_CAN;
#endif
}

/* the song a stopped deck shows, unless that is one from the room */
static uint32_t resting(void)
{
    const deck_state_t st = app_state_get();
    return (st == DECK_STOPPED || st == DECK_SPEAKER_PICK) && player_current_id() == LIB_NONE && s_near == LIB_NONE ? s_rest : LIB_NONE;
}

static bool s_timed;                                        /* the song that plays has timed ones */
static const char *offline(void) { return !net_on() ? "Wi-Fi is prohibited in Settings" : !net_known() ? "This needs Wi-Fi: see Settings" : NULL; }

static void find_words_of(const lib_track_t *t, bool wait)
{
    static lf_song_t s;
    s.ms = t->duration_ms;
    snprintf(s.title, sizeof s.title, "%s", t->title);
    snprintf(s.artist, sizeof s.artist, "%s", strcmp(t->artist, "Unknown Artist") ? t->artist : "");
    words_find(t->path, !t->served, &s, wait);
}

static void find_words(uint32_t id)
{
    static lib_track_t t IN_PSRAM;                                   /* this task's */
    const uint32_t now = player_current_id();
    if (id == LIB_NONE || !library_get(id, &t) || (t.served && !library_lent(id) && id != now) || words_find_state(id, false) != FIND_CAN) return;
    if (offline()) {
        ui_details_find(id, UI_WORDS, FIND_CAN, offline());
        ui_flash(net_on() ? "Lyrics need Wi-Fi: see Settings" : "Lyrics need Wi-Fi: it is prohibited in Settings");
        return;
    }
    s_room_quiet = false;
    find_words_of(&t, false);
    if (now != LIB_NONE) ui_set_find(words_find_state(now, s_timed));          /* a newer question takes the place of an older one */
    else if ((id == s_near && s_near_placed) || id == resting()) ui_set_find(FIND_BUSY);
    ui_details_find(id, UI_WORDS, FIND_BUSY, NULL);
}

static uint32_t near_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000) - s_near_begin; }

/* The words of a song that is on in the room: beside that very file, or else a copy that is as long. Another one may begin sooner or later */
static bool near_load(uint32_t id, lyrics_t *out)
{
    static lib_track_t t IN_PSRAM;                                   /* this task's */
    char song[LIB_PATH_MAX];
    lyrics_t words, w;
    if (!library_get(id, &t)) return false;
    bool have = lyrics_load(library_path(id, song), &words);
    const uint32_t ms = t.duration_ms;
    uint32_t *ids = NULL;
    const uint32_t n = have && words.timed ? 0 : library_files(id, &ids);
    for (uint32_t i = 0; i < n && !(have && words.timed); i++) {
        if (ids[i] == id || !library_get(ids[i], &t) || t.duration_ms > ms + 1000 || ms > t.duration_ms + 1000 || !lyrics_load(library_path(ids[i], song), &w)) continue;
        if (have && !w.timed) { lyrics_free(&w); continue; }
        if (have) lyrics_free(&words);
        words = w;
        have = true;
    }
    free(ids);
    if (have) *out = words;
    return have;
}
/* A window with them opens by itself, once for each song. A stopped deck also has them behind LYRICS */
static void room_shows(lyrics_t *w)                         /* NULL: none */
{
    static lib_track_t t IN_PSRAM;                                   /* this task's */
    if (s_near != LIB_NONE) {
        lyrics_t d;
        const bool have = near_load(s_room_file, &d), timed = have && d.timed;
        ui_set_heard_words(have ? &d : NULL, words_find_state(s_near, timed), near_ms());
    }
    if (!w) return;
    if (!w->timed || !library_get(s_room, &t)) { lyrics_free(w); return; }
    ui_pop_words(w, t.title, t.artist, near_ms(), !s_room_up);
    s_room_up = true;
}
static void room_words(void)
{
    lyrics_t w;
    if (s_room_file != LIB_NONE) room_shows(near_load(s_room_file, &w) ? &w : NULL);
}
/* Timed ones are looked for as soon as the song has a name, so that they are there when its place is known. If that is in another file of it,
 * whose times are others, then for that one. Without a network it waits for one as long as the song is on */
static void room_finds(uint32_t id)
{
    static lib_track_t t IN_PSRAM;                                   /* this task's */
    lyrics_t w;
    if (id == s_room_asked[0] || id == s_room_asked[1]) return;
    s_room_asked[s_room_asked[0] != LIB_NONE] = id;
    const bool have = near_load(id, &w), timed = have && w.timed;
    if (have) lyrics_free(&w);
    if (timed || !library_get(id, &t) || (t.served && !library_lent(id)) || words_find_state(id, false) != FIND_CAN) return;
    s_room_quiet = true;
    find_words_of(&t, true);
}
static void room_over(void)
{
    if (s_room_up) ui_pop_words_over();
    words_no_wait();
    s_room = s_room_file = s_room_asked[0] = s_room_asked[1] = LIB_NONE;
    s_room_up = false;
}

static void words_came(void)
{
    static char path[LIB_BESIDE] IN_PSRAM;                           /* this task's */
    char *text;
    words_state_t st = words_take(path, sizeof path, &text);
    if (st == WORDS_IDLE) return;
    const uint32_t now = player_current_id();
    const bool near = s_room_file != LIB_NONE && (library_is_at(s_room_file, path) || library_is_at(s_room, path));
    const bool plays = !near && now != LIB_NONE && library_is_at(now, path);
    const bool rests = resting() != LIB_NONE && library_is_at(resting(), path);
    const uint32_t id = plays ? now : near ? library_is_at(s_room_file, path) ? s_room_file : s_room : rests ? resting() : library_find(path);
    lyrics_t words;
    if (text && st == WORDS_FOUND && library_lent(id) && !extras_keep_words(id, text)) st = WORDS_NOT_SAVED;       /* it has no file here to be beside of */
    if (text && lyrics_parse(text, &words)) {
        if (st == WORDS_FOUND) extras_found(id, true);
        const char *bad = st == WORDS_NOT_SAVED ? "These lyrics couldn't be saved on the card" : NULL;
        if (plays) { s_timed = true; ui_set_lyrics(&words, FIND_CANT); ui_show_lyrics(); }
        else if (near && id == s_room_file) room_shows(&words);
        else if (near) { lyrics_free(&words); room_words(); }        /* beside another file: they fit if that is as long */
        else lyrics_free(&words);                           /* its file is there for when it plays */
        if (rests) { ui_show_lyrics(); ui_set_find(bad ? FIND_CAN : FIND_CANT); ui_flash("Timed lyrics found: they come with PLAY"); }
        ui_details_find(id, UI_WORDS, FIND_CANT, bad ? "Found, but not saved" : library_lent(id) ? "Timed" : "Timed, beside the song");
        if (bad) ui_flash(bad);
        return;
    }
    ui_details_find(id, UI_WORDS, st == WORDS_NONE ? FIND_CANT : FIND_CAN, st == WORDS_NONE ? "No timed ones found" : st == WORDS_NO_WIFI ? "The deck can't get online" : "No proper answer: try again");
    if (!plays && !near && !rests) return;
    if (!near || s_near != LIB_NONE) ui_set_find(FIND_CAN);
    if (s_room_quiet) return;
    ui_flash(st == WORDS_NONE ? "No timed lyrics found for this song" : st == WORDS_NO_WIFI ? "No lyrics: the deck can't get online" : "The lyrics service didn't answer properly");
}

/* ---- covers from the internet ---- */
/* What the note says of a song's cover, and whether one can be looked for. In a folder of several albums each song gets its own. */
/* A song from the radio has the station for its album, and shares its folder with others: the song itself is looked for, and gets a cover of its own */
static bool from_radio(uint32_t id) { static lib_track_t t IN_PSRAM; return library_get(id, &t) && t.from == FROM_RADIO; }
static ui_find_t art_find_state(uint32_t id, const char **text, bool *artists)
{
    static lib_track_t t IN_PSRAM;                                   /* this task's */
    uint8_t *img = NULL;
    size_t len;
    art_status_t a;
    *text = NULL;
    *artists = false;
    if (!library_get(id, &t) || (t.served && !library_lent(id))) return FIND_CANT;
    const cover_t c = t.has_art ? COVER_HERE : cover_find(&t, &img, &len);
    free(img);
    if (c == COVER_HERE) { *text = t.has_art ? "In the file" : t.served ? NULL : "Beside the song"; return FIND_CANT; }
#if defined(TD_STORE) || defined(TD_NO_COVER_FIND)      /* covers come with the songs there, or from the group: none is looked for. Nor on the boards */
    return FIND_CANT;
#endif
    if (t.from == FROM_RADIO && (!t.artist[0] || !strcmp(t.artist, t.album))) { *text = "None. The station didn't say which song it is"; return FIND_CANT; }
    if (t.from != FROM_RADIO && (!t.album[0] || !strcasecmp(t.album, "Unknown Album"))) { *text = "None. It can be looked for if the album has a name"; return FIND_CANT; }
    if (!t.served && t.from != FROM_RADIO && !library_own_folder(id, artists)) *artists = false;      /* only that artist's songs get it then */
    art_status(&a);
    return a.state == ART_BUSY && a.id == id ? FIND_BUSY : FIND_CAN;
}

/* in the note about the song, and on the deck if it plays, is heard in the room, or is on the stopped tape. flash: on the deck only */
static void art_says(uint32_t id, ui_find_t find, const char *text, const char *flash)
{
    ui_details_find(id, UI_ART, find, text);
    const uint32_t now = player_current_id();               /* the heard one's only while none plays: "over" comes a moment after PLAY */
    if (id == LIB_NONE || id != (now != LIB_NONE ? now : s_near != LIB_NONE ? s_near : resting())) return;
    ui_set_find_art(find);
    if (flash) ui_flash(flash);
}

/* The tape stays in when it is stopped, and what its song lacks can be looked for then, too. After every event: it may have come to rest */
static void rest_finds(void)
{
    const uint32_t id = resting();
    if (id == s_rest_told) return;
    s_rest_told = id;
    if (id == LIB_NONE) return;
    char song[LIB_PATH_MAX];
    const char *text;
    bool artists, timed = false;
    lyrics_t words;
    const bool here = library_has(id) && (!library_served(id) || library_lent(id));
    if (here && lyrics_load(library_path(id, song), &words)) { timed = words.timed; lyrics_free(&words); }
    ui_set_find(here ? words_find_state(id, timed) : FIND_CANT);
    ui_set_find_art(art_find_state(id, &text, &artists));
}

static void find_art(uint32_t id)
{
    const char *text;
    bool artists;
    if (art_find_state(id, &text, &artists) != FIND_CAN) return;
    if (offline()) { art_says(id, FIND_CAN, offline(), net_on() ? "Covers need Wi-Fi: see Settings" : "Covers need Wi-Fi: it is prohibited in Settings"); return; }
    const char *by = library_text(id, LIB_ARTIST);
    art_find(id, from_radio(id) ? library_title(id, LIB_ROOM) : library_text(id, LIB_ALBUM), artists || !strcmp(by, "Unknown Artist") ? "" : by);
    art_says(id, FIND_BUSY, NULL, NULL);
}

static void covers_came(void)
{
    thumbs_retry_missing();
    ui_covers_changed();
    player_cover_came();
    if (s_near != LIB_NONE) player_cover(s_near);           /* the cassette shows it, though it doesn't play */
    else if (resting() != LIB_NONE) player_cover(resting());
    td_post(TD_EVT_COVERS, NULL, 0);
}

/* beside the song: for all in its folder, or if others are there, for each of its album. false: not even for this one */
static bool save_art(int i, uint32_t id)
{
    static lib_track_t t IN_PSRAM;
    char path[LIB_PATH_MAX];
    if (!*library_path(id, path)) return false;
    if (from_radio(id)) return art_save(i, path, true);
    if (library_own_folder(id, NULL)) return art_save(i, path, false);
    if (!art_save(i, path, true)) return false;
    for (uint32_t k = library_album_next(id, 0); k != LIB_NONE; k = library_album_next(id, k + 1)) {
        uint8_t *img = NULL;
        size_t len;
        if (k == id || !library_get(k, &t)) continue;
        const bool has = t.has_art || cover_find(&t, &img, &len) == COVER_HERE;
        free(img);
        if (!has && art_save(i, t.path, true)) extras_found(k, false);
    }
    return true;
}

static void take_art(int i)
{
    art_status_t a;
    art_status(&a);
    if (a.state == ART_IDLE) return;
    char to[LIB_BESIDE];
    const bool ok = i >= 0 && library_has(a.id) && (library_lent(a.id) ? extras_place(a.id, false, to) && art_put(i, to) : save_art(i, a.id));
    art_stop();
    art_says(a.id, ok ? FIND_CANT : FIND_CAN, ok ? library_lent(a.id) ? "Found" : "Beside the song" : i < 0 ? "none" : "It couldn't be saved on the card", ok || i < 0 ? NULL : "The cover couldn't be saved on the card");
    if (!ok) return;
    covers_came();
    extras_found(a.id, false);
}

/* covers and lyrics have come from another device */
static void extras_came(void)
{
    covers_came();
    s_rest_told = LIB_NONE;
    const uint32_t now = player_current_id();
    if (s_room_file != LIB_NONE) { room_words(); return; }
    if (now == LIB_NONE) return;
    char song[LIB_PATH_MAX];
    lyrics_t words;
    if (s_timed || (library_served(now) && !library_lent(now)) || !lyrics_load(library_path(now, song), &words)) return;
    if (!words.timed) { lyrics_free(&words); return; }
    s_timed = true;
    ui_set_lyrics(&words, FIND_CANT);
}

static void art_came(void)
{
    art_status_t a;
    art_status(&a);
    if (a.state == ART_IDLE) return;                        /* one has been picked */
    if (a.state == ART_DONE && a.sure) { take_art(0); return; }
    if (a.n > 1 || (a.n && a.state != ART_BUSY)) { ui_art_show(); return; }
    if (a.state == ART_BUSY) return;
    art_stop();
    switch (a.state) {
    case ART_DONE:    art_says(a.id, FIND_CANT, "None found", "No cover found for this one"); break;
    case ART_NO_WIFI: art_says(a.id, FIND_CAN, "The deck can't get online", "No cover: the deck can't get online"); break;
    case ART_CROWDED: art_says(a.id, FIND_CAN, "MusicBrainz is too busy: try later", "MusicBrainz is too busy. Try later"); break;
    default:          art_says(a.id, FIND_CAN, "No proper answer: try again", "The cover service didn't answer properly"); break;
    }
}

static void show_search(void)
{
    enter_play();
    ui_show_find();
}

static void find_speaker(void)
{
    enter_play();
    ui_find_speaker();
}

static void on_key(const td_key_event_t *k)
{
    ui_wake();
    if (update_installing()) return;
    td_key_event_t as = *k;
    const bool toggle = as.key == TD_KEY_TOGGLE;
    if (toggle) as.key = TD_KEY_PLAY;
    k = &as;
    deck_state_t st = app_state_get();
    bool play = is_play_state(st);
    const bool radio = play && player_radio_on(), taping = recorder_radio();
    if (k->key != TD_KEY_VOL_UP && k->key != TD_KEY_VOL_DOWN) ui_notice(NULL);
    switch (k->key) {
    case TD_KEY_REC:
#ifdef TD_STORE                             /* nothing records there */
        break;
#endif
        if (radio && (taping || !ui_taping_visible())) { start_radio_tape(); break; }       /* the recording screen is up: a phone is meant, and the radio ends */
        if (recorder_full() && (play || st == DECK_STOPPED || st == DECK_REC_STANDBY)) { card_full(); break; }
        if (play) go(DECK_STOPPED);
        if (app_state_get() == DECK_STOPPED) {
            go(DECK_REC_STANDBY);
            if (app_state_get() == DECK_STOPPED) ui_flash(mic_failed());
            else if (!ui_deck_visible() && !ui_taping_visible()) ui_show_deck_anim();        /* a board's button, over the search: what is recorded is seen on the deck */
        }
        else if (st == DECK_REC_STANDBY && mic_source()) start_tape();
        break;
    case TD_KEY_PLAY:
        /* over a recording it is STOP, then PLAY. A phone that is waited for is started instead */
        if (taping) { end_radio_tape(); if (st == DECK_PAUSED) play_on(); break; }
        if (st == DECK_RECORDING || st == DECK_REC_PAUSED || (st == DECK_REC_STANDBY && mic_source())) { go(DECK_STOPPED); st = app_state_get(); }
        /* fall through */
    case TD_KEY_PAUSE:
        if (st == DECK_RECORDING) go(DECK_REC_PAUSED);
        else if (st == DECK_REC_PAUSED) go(DECK_RECORDING);
        else if (st == DECK_REC_STANDBY && mic_source()) start_tape();
        else if (st == DECK_REC_STANDBY && k->key == TD_KEY_PLAY) bt_sink_remote_play_pause();  /* start the phone */
        else if (taping) {                                  /* the tape waits, the radio doesn't */
            const bool p = !recorder_is_paused();
            recorder_pause(p);
            ui_set_taping(true, p);
        }
        else if (st == DECK_PLAYING) { if (k->key == TD_KEY_PAUSE || toggle) player_pause(true); }      /* PLAY while it plays: nothing */
        else if (st == DECK_PAUSED) play_on();
        else if (k->key == TD_KEY_PLAY && (st == DECK_STOPPED || st == DECK_SPEAKER_PICK)) play_resume();
        break;
    case TD_KEY_STOP:
        if (taping) { end_radio_tape(); break; }             /* once more for the radio */
        if (st == DECK_PLAYING || st == DECK_PAUSED) {
            if (player_current_id() != LIB_NONE) {
                s_last_ms = player_position_ms();
                if (!library_served(player_current_id())) app_resume_set(player_current_id(), s_last_ms);
                ui_set_play_pos(s_last_ms);
            }
            app_resume_flush();
            player_stop();
            go(DECK_SPEAKER_PICK);                    /* keep the speaker */
        }
        else if ((st == DECK_STOPPED || st == DECK_SPEAKER_PICK) && ui_deck_visible()) show_search();     /* nothing to stop: eject */
        else if (st != DECK_STOPPED) { go(DECK_STOPPED); ui_show_deck_anim(); }
        break;
    case TD_KEY_SPLIT:
        if (taping) { recorder_split_now(); ui_flash("CUT"); }
        else if (st == DECK_RECORDING) { recorder_split_now(); if (!mic_source()) bt_sink_refresh_metadata(); ui_flash("CUT"); }
        break;
    case TD_KEY_MODE: {
        if (st != DECK_STOPPED && st != DECK_REC_STANDBY) { ui_flash("Stop recording to change this"); break; }
        deck_settings_t *cfg = app_settings();
        if (cfg->rec_source == REC_SRC_MIC && usb_mic_ready()) cfg->rec_source = REC_SRC_USB;
        else if ((cfg->rec_source == REC_SRC_MIC || cfg->rec_source == REC_SRC_USB) && bt_mic_known()) cfg->rec_source = REC_SRC_BT;
        else cfg->rec_source = mic_source() ? REC_SRC_PHONE : REC_SRC_MIC;
        app_settings_save();
        ui_settings_changed();
        if (mic_source()) {
            char m[80];
            snprintf(m, sizeof m, "%s to %s", cfg->rec_source == REC_SRC_BT ? "BT MIC: records the headset" : cfg->rec_source == REC_SRC_USB
                     ? "USB MIC: records it" : "MIC: records the room", app_mic_file());
            ui_flash(m);
        } else {
            ui_flash("BLUETOOTH: records what a phone plays");
        }
        rearm();
        ui_set_state(app_state_get());
        break;
    }
    case TD_KEY_FF:
        if (radio) next_station(1);
        else if (st == DECK_RECORDING || st == DECK_REC_STANDBY) { if (!mic_source() && bt_sink_remote_next()) skipped(1); }
        else if (st == DECK_PLAYING || st == DECK_PAUSED) { skipped(1); player_next(); }
        break;
    case TD_KEY_REW:
        if (radio) next_station(-1);
        else if (st == DECK_RECORDING || st == DECK_REC_STANDBY) { if (!mic_source() && bt_sink_remote_prev()) skipped(-1); }
        else if (st == DECK_PLAYING || st == DECK_PAUSED) { skipped(-1); player_prev(); }
        break;
    case TD_KEY_VOL_UP:
    case TD_KEY_VOL_DOWN: {
        int d = k->key == TD_KEY_VOL_UP ? 1 : -1;
        if (play || monitor_on()) change_volume(8 * d, false);        /* of what is heard; else the microphone's level */
        else if (mic_source() && !app_settings()->mic_auto && st != DECK_STOPPED) {
            set_mic_level(false, (int)app_settings()->mic_level + d);
            app_settings_save();
            ui_settings_changed();
        }
        break;
    }
    default:
        break;
    }
}

/* ---- subsystem events ------------------------------------------------------------------ */
/* A song of a music server that is really listened to, not one skipped over, is copied to the card if so set */
#define KEEP_AFTER_MS 30000
static void keep_served(uint32_t pos_ms)
{
    if (s_kept || pos_ms < KEEP_AFTER_MS || !app_settings()->keep_served) return;
    s_kept = true;                         /* s_last_id: the one this position is from; the player may be at the next already */
    if (!library_served(s_last_id) || library_lent(s_last_id) || recorder_full()) return;
    if (!sv_keep(s_last_id)) ESP_LOGW(TAG, "can't copy the song that plays");
}

#if defined(ESP_PLATFORM) && !defined(TD_APP)
/* Bluetooth takes 76 KB inside the chip. Nobody needs it any more: first it hangs up, and some seconds later, when the links are
 * gone, it is switched off. Not at once: its controller hung when a link closed while something else began */
static void bt_rest_tick(void *arg) { (void)arg; if (bt_core_up()) td_post(TD_EVT_BT_REST, NULL, 0); }
#define SPEAKER_KEPT 30                     /* times 2 s: between two songs, or in a short pause, it needn't be called again */
static bool s_let_go;                       /* the speaker: because nothing played, so that is nothing to tell anybody */
static void bt_rest(deck_state_t st)
{
    static uint8_t idle;
    const bool to_speaker = app_settings()->output == OUT_BT;
    const uint8_t after = to_speaker ? SPEAKER_KEPT : 2;
    if (!bt_core_up() || is_rec_state(st) || (to_speaker && st == DECK_PLAYING) || bt_source_connecting() || ui_speakers_shown() ||
        ui_taping_waits() || (near_wanted() && bt_core_dozes())) { idle = 0; return; }      /* awake since a phone was recorded: near_keep() has it on again, dozing */
    idle++;
    if (idle == after) { s_let_go = bt_source_connected(); bt_source_disable(); }
    if (idle < after + 2 || bt_source_connected()) return;
    idle = 0;
    bt_core_doze(true);
    bt_core_down();
}
#endif

static void handle(int32_t id, void *data)
{
    deck_state_t st = app_state_get();
    char msg[160];

    if (update_installing()) switch (id) {
    case TD_EVT_UI_PLAY_LIST: case TD_EVT_UI_MIX: {
        const td_list_req_t *r = data;
        free(r->ids);
        pick_free(r->picks, r->npicks);
        return;
    }
    case TD_EVT_UI_PLAY_TRACK: case TD_EVT_UI_TUNE: case TD_EVT_UI_FX: case TD_EVT_UI_RADIO: case TD_EVT_UI_REBUILD_LIBRARY: case TD_EVT_SPEAKER_REMOTE: return;
    default: break;
    }
    switch ((td_event_id_t)id) {
    case TD_EVT_KEY: {
        const td_key_event_t *k = data;
        s_skipped = false;
        on_key(k);
        break;
    }

    case TD_EVT_SINK_CONNECTED:
        ui_set_source(((const td_peer_t *)data)->name);
        break;
    case TD_EVT_SINK_PAIRING:
        ui_set_pairing(*(const bool *)data);
        break;
    case TD_EVT_SINK_ASK:
        ui_wake();
        ui_ask_phone((const td_peer_t *)data);
        break;
    case TD_EVT_UI_PAIR:
        if (!is_rec_state(st) || mic_source()) break;
        if (*(const uint8_t *)data == PAIR_NEW) bt_sink_pair_new(); else bt_sink_pair(*(const uint8_t *)data == PAIR_OPEN);
        break;
    case TD_EVT_UI_PHONE: {
        const td_answer_t *a = data;
        bt_sink_answer(a->bda, a->yes);
        break;
    }
    case TD_EVT_UI_FORGET:
        known_forget(data);
        bt_sink_forget(data);
        bt_source_forget(data);
        bt_core_forget(data);
        ui_devices_changed();
        own_speaker();
        app_settings_save();
        last_speaker();
        last_headset();
        ui_settings_changed();
        break;
    case TD_EVT_SINK_DISCONNECTED:
        ui_ask_phone(NULL);
        ui_set_source(NULL);
        if (st == DECK_RECORDING || st == DECK_REC_PAUSED) go(DECK_REC_STANDBY);
        break;
    case TD_EVT_SINK_CODEC_CONFIGURED: {
        const td_codec_info_t *c = data;
        ui_set_codec(c);
        if (c->codec != TD_CODEC_AAC)
            ui_flash("Phone sends SBC: will record Opus");
        break;
    }
    case TD_EVT_SINK_STREAM_SUSPENDED: ui_phone_rests(true); break;       /* the tape waits, in case it goes on: bt_sink leaves out what isn't music */
    case TD_EVT_SINK_STREAM_STARTED:
        ui_phone_rests(false);
        if (st != DECK_REC_STANDBY) break;
        if (recorder_full()) card_full();
        else { go(DECK_RECORDING); if (app_state_get() == DECK_RECORDING) ui_notice(NULL); }
        break;

    case TD_EVT_TRACK_CHANGED:
        ui_set_track((const td_track_meta_t *)data);
        break;
    case TD_EVT_PLAY_POSITION: { const td_phone_at_t *a = data; ui_play_position(a->ms, (uint32_t)(esp_timer_get_time() / 1000) - a->when); break; }
    case TD_EVT_COVER_ART_READY: {
        const td_cover_art_t *a = data;
        ui_set_art(a->jpeg, a->len);       /* UI takes ownership */
        break;
    }

    case TD_EVT_REC_TRACK_SAVED: {
        const td_saved_track_t *t = data;
        uint32_t lib = library_add(t->path);
        if (lib != LIB_NONE) ui_library_changed();
        history_recorded(t->title, t->artist, lib != LIB_NONE ? library_text(lib, LIB_ALBUM) : "", t->path, t->duration_ms, t->heard_ms);
        snprintf(msg, sizeof msg, "SAVED %s%s", t->title, t->partial ? " (partial)" : "");
        if (lib != LIB_NONE && !library_named(lib)) ui_flash_saved(msg, lib); else ui_flash(msg);
        break;
    }
    case TD_EVT_REC_DISCARDED: {
        const td_saved_track_t *t = data;
        history_recorded(t->title, t->artist, "", "", t->duration_ms, t->heard_ms);          /* not kept, but perhaps heard */
        ui_flash("Skipped a short clip");
        break;
    }
    case TD_EVT_REC_ERROR:
        switch (*(const td_rec_error_t *)data) {
        case TD_REC_NOTE_SBC_AS_OPUS: ui_flash("Phone sends SBC: recording as Opus"); break;
        case TD_REC_ERR_RATE:     ui_flash("Unsupported sample rate"); break;
        case TD_REC_ERR_CODEC:    ui_flash("Codec error: not recording"); break;
        case TD_REC_ERR_SD_WRITE:              /* the keys come up: nothing is being recorded any more */
        case TD_REC_ERR_SD_FULL: {
            const bool full = *(const td_rec_error_t *)data == TD_REC_ERR_SD_FULL;
            if (recorder_radio()) end_radio_tape(); else if (is_rec_state(st)) go(DECK_STOPPED);
            ui_wake();
            if (full) { ui_notice("The SD card is full: the tape has ended"); }
            else ui_notice("SD card trouble: recording has ended");
            break;
        }
        case TD_REC_NOTE_SD_LOW:
            snprintf(msg, sizeof msg, "SD card full in under %d minutes", REC_LOW_MIN);
            ui_wake();
            ui_notice(msg);
            break;
        case TD_REC_ERR_MIC:      ui_flash("The microphones stopped"); break;
        case TD_REC_ERR_OVERRUN:  ui_flash("SD card too slow: audio dropped"); break;
        }
        break;

    case TD_EVT_USB_MIC: {
        const td_usb_mic_t *m = data;
        bool in_use = app_settings()->rec_source == REC_SRC_USB && (st == DECK_REC_STANDBY || st == DECK_RECORDING || st == DECK_REC_PAUSED);
        switch (m->state) {
        case TD_USB_MIC_READY:
            inputs_plugged();
            if (usb_mic_raw_only()) snprintf(msg, sizeof msg, "Plugged in: %s (%d channels, records to WAV)", m->name, __builtin_popcount(usb_mic_picked()));
            else snprintf(msg, sizeof msg, "Plugged in: %s", m->name);
            break;
        case TD_USB_MIC_GONE:
            if (in_use) go(DECK_STOPPED);           /* what was recorded is kept */
            if (s_sing == SING_USB) set_sing(SING_OFF);
            snprintf(msg, sizeof msg, "USB microphone unplugged");
            break;
        case TD_USB_NOT_A_MIC: snprintf(msg, sizeof msg, "Not a microphone: %s", m->name); break;
        default: snprintf(msg, sizeof msg, "Can't use %s", m->name); break;
        }
        ui_wake();
        ui_flash(msg);
        break;
    }

    case TD_EVT_BT_MIC: {
        if (app_settings()->rec_source != REC_SRC_BT || (st != DECK_REC_STANDBY && st != DECK_RECORDING && st != DECK_REC_PAUSED)) break;
        td_bt_mic_t m = *(const td_bt_mic_t *)data;
        if (m != TD_BT_MIC_READY) go(DECK_STOPPED);     /* what was recorded is kept */
        ui_wake();
        ui_flash(m == TD_BT_MIC_READY ? "Headset connected: PAUSE starts the tape"
                 : m == TD_BT_MIC_LOST ? "The headset disconnected" : "Couldn't reach the headset's microphone");
        break;
    }

    /* ---- play side ---- */
    case TD_EVT_USB_SPK: {
        const td_usb_spk_t *k = data;
        const bool ours = app_settings()->output == OUT_USB;
        if (k->state == TD_USB_SPK_READY) {
            snprintf(s_usb.name, sizeof s_usb.name, "%s", k->name);
            s_vol_usb = (vol_of_t){ VOL_USB, { (uint8_t)(k->vid >> 8), (uint8_t)k->vid, (uint8_t)(k->pid >> 8), (uint8_t)k->pid } };
            usb_spk_volume(volume_get(&s_vol_usb));
            if (is_play_state(st)) speakers_clear(false);
            /* Plugging one in says enough: that's where the music goes, unless it is playing somewhere
             * already. One that was there when the power came on is only used if it was last time. */
            const bool now = esp_timer_get_time() > 15 * 1000000ll && st != DECK_PLAYING && (is_play_state(st) || st == DECK_STOPPED);
            if (is_play_state(st) && (ours || now || !player_can_start())) play_to(OUT_USB);
            else if (now && !ours) { app_settings()->output = OUT_USB; app_settings_save(); }
            else if (!ours) break;
            ui_wake();
            snprintf(msg, sizeof msg, "%s plugged in", s_usb.name);
            ui_flash(msg);
        } else if (k->state == TD_USB_SPK_GONE) {
            if (s_mon == MON_USB) {
                monitor_apply();
                if (is_rec_state(st)) ui_flash("Monitor off: USB speaker unplugged");
            }
            if (!is_play_state(st)) break;
            speakers_clear(false);
            if (!ours) break;
            ui_set_speaker(s_usb.name, false);
            ui_wake();
            ui_flash("The USB speaker was unplugged");
        } else {
            ui_wake();
            ui_flash("This deck can't play to that USB device");
        }
        break;
    }
    case TD_EVT_PLAYBACK_CANT: {
        const td_cant_play_t *c = data;
        if (c->deck) {
            snprintf(msg, sizeof msg, "The deck this tape is borrowed from isn't here: %.60s", c->title);
            ui_flash(msg);
            break;
        }
        if (c->served) {
            static const char *const say[] = { [RADIO_NO_WIFI] = "No Wi-Fi: can't reach the music server", [RADIO_NO_ANSWER] = "The music server stopped answering", [RADIO_REFUSED] = "Gone from the server: %.60s",
                                               [RADIO_CANT_PLAY] = "Must be copied to play: %.60s", [RADIO_NO_MEMORY] = "Not enough memory to stream" };
            snprintf(msg, sizeof msg, c->trouble <= RADIO_NO_MEMORY && say[c->trouble] ? say[c->trouble] : say[RADIO_NO_ANSWER], c->title);
            ui_flash(msg);
            break;
        }
        if (c->locked) snprintf(msg, sizeof msg, "Copy protected, can't be played: %.60s", c->title);
        else snprintf(msg, sizeof msg, "Can't play %u-channel AAC: %.60s", c->channels, c->title);
        ui_flash(msg);
        break;
    }
    case TD_EVT_SPEAKER_FOUND:
        ui_speaker_found((const td_peer_t *)data);
        break;
    case TD_EVT_SPEAKER_SCAN_DONE:
        ui_speakers_done();
        break;
    case TD_EVT_SPEAKER_CONNECTED: {
        const td_peer_t *p = data;
        if (app_settings()->output != OUT_BT) { bt_source_disconnect(); break; }      /* it called us */
        s_called = false;
        speaker_ready(p->name[0] ? p->name : "Speaker");
        snprintf(msg, sizeof msg, "Connected to %s", p->name[0] ? p->name : "the speaker");
        ui_flash(msg);
        s_vol_bt.kind = VOL_BT;
        memcpy(s_vol_bt.id, p->bda, sizeof s_vol_bt.id);
        bt_avrc_play_volume(volume_get(&s_vol_bt));
        break;
    }
    case TD_EVT_SPEAKER_MIC:
        last_headset();
        break;
    case TD_EVT_SPEAKER_VOLUME: {              /* turned on the speaker itself */
        const uint8_t v = *(const uint8_t *)data;
        if (s_vol_bt.kind && is_play_state(st) && v != volume_get(&s_vol_bt)) keep_volume(&s_vol_bt, v);
        break;
    }
#ifdef TD_AMP_MA12070P
    case TD_EVT_AMP:                        /* the other speaker plays now, with the volume set for it */
        spk_out_volume(volume_get(vol_here()));
        if (amp_missing()) ui_flash("The external speakers don't answer: playing on the internal one");
        if (is_play_state(st) && app_settings()->output == OUT_BOARD) { speaker_ready(here_name()); ui_set_volume(volume_get(vol_here())); }
        break;
#endif
    case TD_EVT_VOLUME_SAVE:
        volume_save();
        break;
    case TD_EVT_SPEAKER_DISCONNECTED: {
#if defined(ESP_PLATFORM) && !defined(TD_APP)
        const bool let_go = s_let_go;
        s_let_go = false;
#else
        const bool let_go = false;
#endif
        s_vol_bt.kind = VOL_NONE;
        if (app_settings()->output != OUT_BT || *(const td_spk_gone_t *)data == TD_SPK_CHANGED) break;
        ui_set_speaker(NULL, false);
        if (*(const td_spk_gone_t *)data == TD_SPK_NO_ANSWER) { if (s_picked || st == DECK_PAUSED) ui_flash("The speaker didn't answer. Is it on?"); s_picked = false; }
        else if ((st == DECK_PLAYING || st == DECK_PAUSED) && !let_go) ui_flash("Speaker disconnected");
        last_speaker();                        /* one that never connected isn't it */
        own_speaker();
        if (s_called) {                        /* the one of last time was asked for and isn't there: which one, then? */
            s_called = false;
            if (*(const td_spk_gone_t *)data == TD_SPK_NO_ANSWER && !is_rec_state(st)) find_speaker();
        }
        break;
    }
    case TD_EVT_WIND: {                       /* a server, the radio and a phone can't: then holding does nothing */
        const int dir = *(const int8_t *)data;
        if (!dir || ((st == DECK_PLAYING || st == DECK_PAUSED) && player_can_wind())) player_wind(dir);
        break;
    }
    case TD_EVT_SPEAKER_REMOTE: {
        /* the speaker's own buttons: STOP there means pause here (don't eject the tape) */
        td_key_event_t k = *(const td_key_event_t *)data;
        if (!is_play_state(st)) break;
        if (k.key == TD_KEY_STOP) k.key = TD_KEY_PAUSE;
        if (k.key == TD_KEY_PLAY && st == DECK_PLAYING) break;
        if (k.key == TD_KEY_PAUSE && st != DECK_PLAYING) break;
        on_key(&k);
        break;
    }
    case TD_EVT_PLAYBACK_TRACK: {
        const td_now_playing_t *np = data;
        if (np->radio) {
            s_kept = true;                                      /* its positions are no song's */
            s_rest = LIB_NONE;
            static char last[2 * TD_META_STR];                  /* it is said again when the way it plays is known */
            char now[2 * TD_META_STR];
            snprintf(now, sizeof now, "%s\n%s", np->album, np->title);
            ui_set_now_playing(np);
            ui_set_lyrics(NULL, FIND_CANT);
            ui_set_find_art(FIND_CANT);
            if (!strcmp(now, last) && player_position_ms() > 3000) break;
            memcpy(last, now, sizeof last);
            history_play_start(np->title[0] ? np->title : np->album, np->title[0] ? np->artist : "", np->album, "", 0);
            break;
        }
        end_radio_tape();                                     /* a song in place of the station */
        app_station_set(NULL);
        s_last_id = s_rest = np->id;
        listener_want(np->id);                                /* what it sounds like is wanted now */
        s_last_ms = 0;
        s_kept = false;
        if (!library_served(np->id)) app_resume_set(np->id, 0);       /* those are other ones after a restart */
        char song[LIB_PATH_MAX];
        if (np->anew) history_play_end();
        history_play_start(np->title, np->artist, np->album, library_path(np->id, song), np->duration_ms);
        ui_set_now_playing(np);
        lyrics_t words;
        const bool have = lyrics_load(song, &words);
        s_timed = have && words.timed;
        ui_set_lyrics(have ? &words : NULL, words_find_state(np->id, s_timed));
        const char *text;
        bool artists;
        ui_set_find_art(art_find_state(np->id, &text, &artists));
        break;
    }
    case TD_EVT_PLAYBACK_STATE: {
        td_play_state_t ps = *(const td_play_state_t *)data;
        if (ps == TD_PLAY_PAUSED) app_resume_flush();
        if (ps == TD_PLAY_STOPPED) history_play_end();
        if (ps == TD_PLAY_STOPPED) end_radio_tape();
        if (!is_play_state(st)) break;
        if (ps == TD_PLAY_PLAYING) app_state_request(DECK_PLAYING);
        else if (ps == TD_PLAY_PAUSED || ps == TD_PLAY_WAITING) app_state_request(DECK_PAUSED);
        else app_state_request(DECK_SPEAKER_PICK);
        ui_set_play_state(ps);
        ui_set_state(app_state_get());
        break;
    }
    case TD_EVT_PLAYBACK_POS:
        ui_set_play_pos(*(const uint32_t *)data);
        if (player_winding()) history_play_moved(*(const uint32_t *)data);
        else history_play_pos(*(const uint32_t *)data);
        keep_served(*(const uint32_t *)data);
        s_last_ms = *(const uint32_t *)data;
        if (player_current_id() != LIB_NONE && !library_served(player_current_id())) app_resume_set(player_current_id(), *(const uint32_t *)data);
        break;
    case TD_EVT_PLAYBACK_ART: {
        const td_cover_art_t *a = data;
        ui_set_art(a->jpeg, a->len);       /* UI takes ownership (NULL clears) */
        break;
    }
    case TD_EVT_PLAYBACK_ENDED:
        app_resume_set(LIB_NONE, 0);          /* side B finished: start over next time */
        s_last_ms = 0;
        ui_set_play_pos(0);
        ui_flash("END OF TAPE");
        break;

    /* ---- touch requests ---- */
    case TD_EVT_UI_PLAY_TRACK:
        tape_is(NULL, 0);
        play_from(*(const uint32_t *)data);
        ui_show_deck_anim();
        break;
    case TD_EVT_UI_PLAY_LIST: {
        const td_list_req_t *r = data;
        if (r->mix && !r->shuffle && s_tape_mix && s_tape_on && (st == DECK_PLAYING || st == DECK_PAUSED)) {      /* it is in already, with every change */
            free(r->ids);
            pick_free(r->picks, r->npicks);
            if (st == DECK_PAUSED) play_on(); else ui_flash("Your mix is playing");
            break;
        }
        uint32_t np;
        pick_t *p = req_picks(r, &np);                               /* a tape by its name: what it has when a song is needed, not what it had */
        if (!p) break;
        tape_is(p, np);
        s_tape_mix = r->mix;
        enter_play();
        end_radio_tape();
        say_if_waiting();
        player_play_picks_at(pick_copy(p, np), np, r->first, r->shuffle, r->start_ms);
        s_tape_on = true;
        ui_set_modes(r->shuffle, app_settings()->repeat);            /* the library or the calendar stays open, for another one */
        break;
    }
    case TD_EVT_UI_MIX: {
        const td_list_req_t *r = data;
        const bool on = s_tape_on;
        const deck_state_t now = app_state_get();
        /* The mix is the tape that is in, whatever was in before, from its first song on; a song that plays is heard to its end first: the library has no PLAY of its own, the deck's key plays it */
        if (!r->n && !r->npicks) {                           /* nothing on it: back on the shelves, and what plays goes on, as a tape by itself */
            if (s_tape_mix) s_tape_mix = false;
            free(r->ids);
            pick_free(r->picks, r->npicks);
            break;
        }
        uint32_t np;
        pick_t *p = req_picks(r, &np);
        if (!p) break;
        const bool live = on || now == DECK_PLAYING || now == DECK_PAUSED;      /* something plays: the mix goes on after it */
        tape_is(p, np);
        s_tape_mix = true;
        s_tape_on = live;
        if (live) player_change_picks(pick_copy(p, np), np);
        break;
    }
    case TD_EVT_UI_SAVE_LIST: {
        const td_list_req_t *r = data;
        playlist_t made;
        if (playlist_save_mix(TD_TAPE_DIR, r->ids, r->n, &made) == 0)
            snprintf(msg, sizeof msg, "Saved as %s", made.name);
        else snprintf(msg, sizeof msg, "Couldn't save the mix: is the card full?");
        free(r->ids);
        ui_flash(msg);
        break;
    }
    case TD_EVT_UI_SCAPE: {
        const td_scape_t *s = data;
        char path[LIB_PATH_MAX], text[SCAPE_TEXT / 4];
        const size_t n = scape_write(&s->sc, text, sizeof text);
        FILE *f = n && rf_mkdirs(TD_LIB_DIR "/Soundscapes") == 0 && rf_unique_path(path, sizeof path, TD_LIB_DIR "/Soundscapes", s->sc.title, "scape") == 0 ? fopen(path, "wb") : NULL;
        const bool ok = f && fwrite(text, 1, n, f) == n;
        if (f && (fclose(f) || !ok)) { remove(path); f = NULL; }
        const uint32_t lib = f && ok ? library_add(path) : LIB_NONE;
        if (lib == LIB_NONE) { ui_flash("Couldn't save it: is the card full?"); break; }
        ui_library_changed();
        if (!s->play) { snprintf(msg, sizeof msg, "Saved: it's among the songs now"); ui_flash(msg); break; }
        tape_is(NULL, 0);
        play_from(lib);
        ui_show_deck_anim();
        break;
    }
    case TD_EVT_UI_LABEL: {
        const td_label_t *l = data;
        if (l->tape) {
            playlist_t made;
            if (playlist_rename(TD_TAPE_DIR, l->path, l->name, &made) == 0) { labels_used(LABEL_NAME, l->name); }
            else ui_flash("That name can't be used for this tape");
        } else if (jobs_label(l->path, l->name, l->place)) {
            if (l->new_name) labels_used(LABEL_NAME, l->name);
            labels_used(LABEL_PLACE, l->place);
        } else ui_flash("Couldn't save the name: try again");
        break;
    }
    case TD_EVT_UI_DETAILS: {
        const uint32_t id = *(const uint32_t *)data;
        char path[LIB_PATH_MAX];
        library_path(id, path);
        media_info_t *mi = malloc(sizeof *mi);
        lib_origin_t o;
        const bool origin = library_origin(id, &o);
        ui_details_read(id, mi && media_probe(path, mi) == 0 ? mi : NULL, origin ? &o : NULL);
        free(mi);
        if (library_served(id)) break;
        lyrics_t words;
        const bool have = lyrics_load(path, &words), timed = have && words.timed;
        if (have) lyrics_free(&words);
        ui_details_find(id, UI_WORDS, words_find_state(id, timed), timed ? "Timed" : have ? "Without times" : NULL);
        const char *text;
        bool artists;
        const ui_find_t find = art_find_state(id, &text, &artists);
        ui_details_find(id, UI_ART, find, text);
        break;
    }
    case TD_EVT_UI_DELETE: {
        const td_delete_t *d = data;
        const uint32_t now = player_current_id();
        if (d->tape && !d->songs) {
            snprintf(msg, sizeof msg, playlist_delete(TD_TAPE_DIR, d->path) == 0 ? "%.60s is deleted. Its songs are still here" : "%.60s couldn't be deleted", d->path);
            ui_library_changed();
        } else if (d->tape) {
            snprintf(msg, sizeof msg, jobs_delete_tape(d->path) ? "%.60s and its songs are deleted" : "%.60s couldn't be deleted", d->path);
        } else {
            const bool heard = now != LIB_NONE && library_is_at(now, d->path);
            snprintf(msg, sizeof msg, "%s", !jobs_delete(d->path) ? "Couldn't delete it: try again" : heard ? "It's deleted when it has finished playing" : "Deleted");
        }
        ui_flash(msg);
        break;
    }
    case TD_EVT_UI_SING:
        next_sing();
        break;
    case TD_EVT_UI_MONITOR:
        next_monitor();
        break;
    case TD_EVT_UI_MONITOR_HERE:               /* what a phone plays to the tape is heard here; a microphone never is (monitor_apply) */
        /* no data, or true: on. false: off (the speaker key of the recording screen) */
        if (data && !*(const bool *)data) s_mon = MON_OFF;
        else if (spk_out_present()) s_mon = MON_BOARD;
        monitor_apply();
        break;
    case TD_EVT_UI_LEVELS:
        if (!mic_source()) break;
        if (st == DECK_STOPPED) go(DECK_REC_STANDBY);           /* as REC does: the meter needs the microphone on */
        if (app_state_get() == DECK_STOPPED) ui_flash(mic_failed());
        else if (app_inputs()) ui_show_inputs();
        else ui_show_levels();
        break;
    case TD_EVT_UI_INPUT: {
        const td_input_change_t *c = data;
        /* a tape that runs keeps its channels */
        if (c->what == TD_INPUT_PICK && (st == DECK_RECORDING || st == DECK_REC_PAUSED)) break;
        if (inputs_change(c)) { rearm(); ui_set_state(app_state_get()); }
        ui_inputs_changed();
        break;
    }
    case TD_EVT_UI_WORKBENCH:
        ui_show_workbench();
        break;
    case TD_EVT_UI_FX: {                       /* the effects are set already; is their song playing? */
        const td_fx_req_t *r = data;
        if (st == DECK_RECORDING || st == DECK_REC_PAUSED || recorder_radio()) { ui_workbench_say("Stop recording to listen"); break; }
        enter_play();
        if (!player_can_start()) ui_workbench_say("No speaker yet: press PLAY on the deck and pick one");
        if (player_current_id() == r->id) { play_on(); break; }
        uint32_t *one = malloc(sizeof *one);
        if (!one) break;
        *one = r->id;
        player_play_list(one, 1, r->id, false);
        s_tape_on = false;
        break;
    }
    case TD_EVT_NEARBY: {
        static lib_track_t t IN_PSRAM;
        char b[200];
        const bool idle = st == DECK_STOPPED || st == DECK_SPEAKER_PICK, paused = st == DECK_PAUSED;       /* with a song paused only the library shows it */
        s_near = LIB_NONE;
        s_near_placed = false;
        room_over();
        if (*(const uint32_t *)data == LIB_NONE) { ui_heard(NULL); ui_set_nearby(NULL, "", LIB_NONE); break; }
        if ((!idle && !paused) || !library_get(*(const uint32_t *)data, &t)) break;
        s_room = t.id;
        if (paused) { ui_set_nearby(t.title, t.artist, t.id); room_finds(t.id); break; }
        snprintf(b, sizeof b, "Heard nearby: %.90s by %.70s", t.title, t.artist);
        ui_heard(b);
        s_near = t.id;
        ui_set_nearby(t.title, t.artist, t.id);
        const char *text;
        bool artists;
        ui_set_find_art(art_find_state(s_near, &text, &artists));
        room_finds(t.id);
        break;
    }
    case TD_EVT_NEARBY_PLACES: {
        td_nearby_places_t p = *(const td_nearby_places_t *)data;
        const uint32_t since = (uint32_t)(esp_timer_get_time() / 1000) - p.when;
        for (uint32_t i = 0; i < p.n; i++) p.ms[i] += since;
        if (st == DECK_STOPPED || st == DECK_SPEAKER_PICK || st == DECK_PAUSED) ui_set_nearby_places(p.ms, (int)p.n, p.heard_ms + since);
        break;
    }
    case TD_EVT_NEARBY_AT: {
        const td_nearby_at_t *a = data;
        if (st == DECK_STOPPED || st == DECK_SPEAKER_PICK || st == DECK_PAUSED) ui_set_nearby_at((uint32_t)(esp_timer_get_time() / 1000) - a->when + a->ms);
        if (s_room == LIB_NONE || (st != DECK_STOPPED && st != DECK_SPEAKER_PICK && st != DECK_PAUSED)) break;
        s_near_begin = a->when - a->ms;
        s_near_placed = s_near != LIB_NONE;
        s_room_file = a->id;
        room_finds(a->id);
        room_words();
        break;
    }
    case TD_EVT_JOBS: {
        const td_job_ev_t *e = data;
        if (e->library) ui_library_changed();
        ui_workbench_changed();
        if (e->state == JOB_DONE) ui_flash("The workbench has finished a job");
        if (e->state == JOB_FAILED) ui_flash(e->id ? "A job in the workbench failed" : "The workbench's list is full: try again later");
        break;
    }
    case TD_EVT_UI_HISTORY:
        ui_show_history();
        break;
    case TD_EVT_UI_CLEAR_HISTORY:
        ui_flash(history_clear() ? "History erased" : "Couldn't erase all of the history");
        plays_forget();
        library_unheard();
        library_heard_done();
        break;
    case TD_EVT_UI_SET_CLOCK:
        clock_set((time_t)*(const int64_t *)data);
        net_clock_now();
        history_clock_was_set();
        ui_settings_changed();
        break;
    case TD_EVT_UI_ZONE: {
        const bool was = clock_is_set();
        clock_pick(data);
        net_clock_now();
        if (!was && clock_is_set()) history_clock_was_set();
        ui_settings_changed();
        break;
    }
    case TD_EVT_CLOCK:
        if (clock_summer()) ui_settings_changed();
        break;
    case TD_EVT_UI_CONNECT_SPEAKER: {
        const td_peer_t *p = data;
        if (is_here(p) && app_settings()->output != OUT_BOARD && spk_out_present()) {      /* before it plays, or the Bluetooth speaker of last time would be called first */
            app_settings()->output = OUT_BOARD;
            app_settings_save();
        }
#ifdef TD_AMP_MA12070P
        if (is_here(p)) external_pick(is_peer(p, &k_ext));
#endif
        enter_play();
        if (is_here(p)) {
            play_to(OUT_BOARD);
#ifdef TD_AMP_MA12070P
            ui_set_volume(volume_get(vol_here()));
            if (is_peer(p, &k_ext)) { ui_flash("Playing on the external speakers"); break; }
#endif
#if defined(ESP_PLATFORM) && !defined(TD_APP)  /* a board; in the apps it is the Mac's or the phone's own */
            ui_flash("Playing on the internal speaker");
#else
            ui_flash("Playing on this device");
#endif
            break;
        }
        if (is_peer(p, &s_usb)) { play_to(OUT_USB); snprintf(msg, sizeof msg, "Playing on %s", s_usb.name); ui_flash(msg); break; }
        if (app_settings()->output != OUT_BT) play_to(OUT_BT);
        ui_set_speaker(p->name[0] ? p->name : "Speaker", false);
        s_picked = true;
        s_called = false;
        bt_source_connect(p->bda, true);
        break;
    }
    case TD_EVT_UI_SPEAKERS:
        if (!is_rec_state(st)) offer_speakers();
        break;
    case TD_EVT_UI_FIND_SPEAKER:
        if (is_rec_state(st)) break;
        find_speaker();
        break;
    case TD_EVT_UI_BT_SPEAKER: {
        if (is_rec_state(st)) break;
        uint8_t bda[6];
        char name[64] = "";
        if (bt_source_connected()) {            /* it is there already: only where the sound goes changes */
            enter_play();
            if (app_settings()->output != OUT_BT) play_to(OUT_BT);
            speaker_ready(bt_source_peer_name()[0] ? bt_source_peer_name() : "Speaker");
            break;
        }
        if (!bt_source_last(bda)) { find_speaker(); break; }      /* none was ever used: to the dial at once */
        enter_play();
        if (bt_source_enable() != ESP_OK) { find_speaker(); break; }       /* the dial says why it can't */
        bt_source_last_name(name, sizeof name);
        if (app_settings()->output != OUT_BT) play_to(OUT_BT);
        ui_set_speaker(name[0] ? name : "Speaker", false);
        snprintf(msg, sizeof msg, "Calling %s", name[0] ? name : "the speaker");
        ui_flash(msg);
        s_picked = s_called = true;
        if (bt_source_connect(bda, true) != ESP_OK) { s_picked = s_called = false; find_speaker(); }
        break;
    }
    case TD_EVT_UI_SCAN:
        if (!*(const bool *)data) { bt_source_scan_stop(); break; }
        /* not while one connects, nor through the music on its way to one: it asks again in a second */
        if (!is_play_state(st) || bt_source_connecting() || (st == DECK_PLAYING && app_settings()->output == OUT_BT)) break;
        /* Bluetooth is started when PLAY is entered, and isn't if too little memory was free just then: once more now, and said if not */
        if (bt_source_enable() != ESP_OK) { ui_speakers_cant("Bluetooth can't start: too little memory is free. Stop the song and look again."); break; }
        if (bt_source_scan(10) == ESP_OK) ui_speakers_scanning();
        break;
    case TD_EVT_UI_SEEK: player_seek(*(const uint32_t *)data); break;
    case TD_EVT_UI_VOLUME: { const vol_of_t *of = listening(); change_volume(of ? (int)*(const uint8_t *)data - (int)volume_get(of) : 0, false); break; }
    case TD_EVT_SINK_VOLUME: { const vol_of_t *of = listening(); if (of) change_volume((int)*(const uint8_t *)data - (int)volume_get(of), true); break; }
    case TD_EVT_UI_SHUFFLE: {
        bool on = *(const bool *)data;
        app_settings()->shuffle = on;
        app_settings_save();
        player_set_shuffle(on);
        ui_set_modes(on, app_settings()->repeat);
        break;
    }
    case TD_EVT_UI_REPEAT:
        app_settings()->repeat = *(const uint8_t *)data;
        app_settings_save();
        ui_set_modes(app_settings()->shuffle, app_settings()->repeat);
        break;
    case TD_EVT_UI_FIND:
        if (st == DECK_REC_STANDBY || st == DECK_RECORDING || st == DECK_REC_PAUSED) break;
        show_search();
        break;
    case TD_EVT_UI_SETTINGS:
        settings_info();
        ui_show_settings();
        break;
    case TD_EVT_UI_SETTING:
        apply_setting((const td_setting_change_t *)data);
        break;
    case TD_EVT_UI_REBUILD_LIBRARY: {
        ui_settings_info("Checking the card for songs…", NULL);
        thumbs_retry_missing();
        start_scan();
        break;
    }
    case TD_EVT_LIBRARY_REBUILT:
        s_scanning = false;
        s_rest_told = LIB_NONE;
        /* fall through */
    case TD_EVT_LIBRARY_PROGRESS:
        ui_library_changed();
        player_library_changed();
        scan_info();
        break;
    case TD_EVT_UI_DECK:
        ui_show_deck_anim();
        break;

    case TD_EVT_UI_WIFI: {
        const td_wifi_req_t *r = data;
        switch (r->what) {
        case TD_WIFI_PROHIBIT: net_switch(NET_PROHIBIT); break;
        case TD_WIFI_ALLOW:  net_switch(NET_ALLOW); net_clock_now(); break;
        case TD_WIFI_ALWAYS: net_switch(NET_ALWAYS); net_clock_now(); break;
        case TD_WIFI_JOIN:   net_join(r->ssid, r->pass, r->hidden); break;
        case TD_WIFI_FORGET: net_forget(r->ssid); break;
        }
        ui_settings_changed();
        break;
    }
    case TD_EVT_WIFI:
        ui_net_changed();
        break;
    case TD_EVT_GROUP_TIME: {
        const td_group_time_t *t = data;
        const bool was = clock_is_set();
        if (!clock_group(t->utc, t->zone)) break;
        if (!was) history_clock_was_set();
        ui_settings_changed();
        break;
    }
    case TD_EVT_UTC: {
        const bool was = clock_is_set();
        if (clock_utc(*(const int64_t *)data)) {
            if (!was) history_clock_was_set();
            ui_settings_changed();
        }
        ui_net_changed();
        break;
    }

    case TD_EVT_UI_FIND_WORDS:
        find_words(*(const uint32_t *)data);
        break;
    case TD_EVT_UI_FIND_ART:
        find_art(*(const uint32_t *)data);
        break;
    case TD_EVT_ART:
        art_came();
        break;
    case TD_EVT_UI_ART:
        take_art(*(const int32_t *)data);
        break;
    case TD_EVT_WORDS:
        words_came();
        break;
    case TD_EVT_RADIO:
        radio_event();
        break;
    case TD_EVT_STATIONS:
        ui_stations_changed();
        break;
    case TD_EVT_ADDED: {
        const td_added_t *a = data;
        lib_track_t *t = malloc(sizeof *t);
        if (t && library_get(a->id, t)) history_added(t->title, t->artist, t->album, t->path, t->duration_ms, a->of);
        free(t);
        break;
    }
    case TD_EVT_GROUP:
        if (*(const uint8_t *)data & 1) { names_came(); history_came(); recount(); }
        if (*(const uint8_t *)data & 2) extras_came();
        if (*(const uint8_t *)data & 4) ui_library_changed();
        ui_group_news();
        break;
    case TD_EVT_NEAR:
        near_keep();
        ui_group_news();
        break;
    case TD_EVT_UI_GROUP: {
        const char *code = data;
        if (!strcmp(code, "!")) { group_awake(600); near_ask(WAKE_USUAL, 10, false, NULL); group_now(); }
        else if (!strcmp(code, "-")) group_leave();
        else if (!group_join(code)) ui_flash("That isn't a group's code: 16 letters and digits");
        else if (!net_on()) ui_flash("The group needs Wi-Fi: it is prohibited in Settings");
        ui_group_news();
        break;
    }
    case TD_EVT_SERVER: {
        const td_server_ev_t *e = data;
        if (e->save) sv_save();
        if (e->off && library_served(player_current_id()) && !library_lent(player_current_id())) player_stop();
        if (e->cover) { thumbs_again(); player_cover_came(); }
        if (e->library) ui_library_changed();
        ui_server_changed();
        if (e->over && e->failed) ui_flash("Not all songs copied: see Settings");
        else if (e->over && e->got) { snprintf(msg, sizeof msg, "%u %s copied from the music server", e->got, e->got == 1 ? "song" : "songs"); ui_flash(msg); }
        break;
    }
    case TD_EVT_UI_RADIO:
        ui_show_radio();
        break;
    case TD_EVT_UI_TUNE:
        tune((const station_t *)data);
        ui_show_deck_anim();
        break;
    case TD_EVT_UI_SAVE_STATION: {
        const station_t *s = data;
        switch (saved_toggle(s)) {
        case SAVED_IN: case SAVED_OUT: break;
        case SAVED_FULL:  snprintf(msg, sizeof msg, "There is room for %d stations: remove one first", ST_SAVED); ui_flash(msg); break;
        case SAVED_ERROR: ui_flash("Couldn't save the station: is the SD card full or missing?"); break;
        }
        ui_stations_changed();
        break;
    }

    case TD_EVT_UI_UPDATE:
        update_asked(*(const bool *)data);
        break;
    case TD_EVT_UPDATE:
        update_moved();
        break;

    case TD_EVT_POWER_LET_GO:                 /* PLAY picks the song up again where it was */
        if (st != DECK_PLAYING && st != DECK_RECORDING && ui_is_dark()) go(DECK_STOPPED);
        break;
    case TD_EVT_POWER_RADIO_OFF:
        if (st == DECK_STOPPED && ui_is_dark()) bt_core_down();
        break;
#if defined(ESP_PLATFORM) && !defined(TD_APP)
    case TD_EVT_BT_REST: bt_rest(st); break;
#endif
    case TD_EVT_SD_REMOVED:
        s_no_card = true;
        if (st != DECK_STOPPED) go(DECK_STOPPED);
        ui_flash("Insert an SD card to record");
        break;
    default:
        break;
    }
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg; (void)base;
    const bool slept = power_enter();
    if (slept && id == TD_EVT_KEY) ui_wake();           /* the press that wakes it does nothing else */
    else handle(id, data);
    const deck_state_t st = app_state_get();
    if (st == DECK_REC_STANDBY || st == DECK_RECORDING || st == DECK_REC_PAUSED) s_rest = LIB_NONE;      /* a new tape */
    rest_finds();
#ifndef TD_APP
    group_too();
#endif
    power_leave();
}

/* the boards' Bluetooth for their group, and a while of Wi-Fi each time somebody looks at the screen */
static void near_tick(void *arg)
{
    (void)arg;
    if (near_due()) td_post(TD_EVT_NEAR, NULL, 0);
}


void app_controller_init(void)
{
#if defined(ESP_PLATFORM) && !defined(TD_APP)
    esp_timer_handle_t rest;
    const esp_timer_create_args_t ra = { .callback = bt_rest_tick, .name = "bt rest", .skip_unhandled_events = true };
    if (esp_timer_create(&ra, &rest) == ESP_OK) esp_timer_start_periodic(rest, 2000000);
#endif
    if (near_board()) {
        esp_timer_handle_t t;
        const esp_timer_create_args_t a = { .callback = near_tick, .name = "near", .skip_unhandled_events = true };
        ESP_ERROR_CHECK(esp_timer_create(&a, &t));
        ESP_ERROR_CHECK(esp_timer_start_periodic(t, 2000000));
    }
    const esp_timer_create_args_t save = { .callback = save_soon, .name = "volume" };
    ESP_ERROR_CHECK(esp_timer_create(&save, &s_vol_timer));
    td_subscribe(ESP_EVENT_ANY_ID, on_event, NULL);
    board_buttons_init();
    led_init();
#ifdef TD_AMP_MA12070P
    external_load();
#endif
    own_speaker();
    last_speaker();
    last_headset();
    ui_set_modes(app_settings()->shuffle, app_settings()->repeat);
    ui_library_changed();
    ui_set_state(app_state_get());
    mkdir(TD_ROOT "/Tables", 0777);
    pick_tapes(TD_TAPE_DIR);
    pick_server(sv_tape_named);
    remove(TD_ROOT "/Tables/now.tbl");          /* of a version that wrote the tape down */
    s_tape = pick_load(TAPE_FILE, &s_ntape);
    if (!s_tape) {                                      /* written by a version that listed the songs */
        uint32_t *ids;
        const uint32_t n = queue_load(TAPE_FILE, &ids);
        const td_list_req_t old = { .ids = ids, .n = n };
        if (n) s_tape = req_picks(&old, &s_ntape); else free(ids);
    }
    s_nbase = s_ntape;
    deck_resume_t r;                                    /* the tape from last time is still in */
    app_resume_get(&r);
    static station_t st IN_PSRAM;
    if (app_station_get(&st)) ui_set_last_station(st.name, st.fm);
    else if (r.id != LIB_NONE && library_in(r.id)) { s_rest = r.id; ui_set_last(r.id, r.pos_ms); player_cover(r.id); }
    start_scan();
}
