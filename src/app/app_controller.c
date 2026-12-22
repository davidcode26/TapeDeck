/*
 * The controller: the only place that changes deck state. Every input (board
 * buttons, touch keys) and every subsystem event arrives here on the Tape Deck
 * event loop, so state changes are serialised without locks.
 */
#include "app/app_controller.h"
#include "app/app_state.h"
#include "bt/bt_sink.h"
#include "bt/bt_source.h"
#include "bt/bt_avrc_play.h"
#include "play/player.h"
#include "lib/library.h"
#include "lib/playlist.h"
#include "lib/thumbs.h"
#include "lib/history.h"
#include "app/clock.h"
#include "rec/recorder.h"
#include "ui/ui.h"
#include "audio/deck_sounds.h"
#include "audio/mic.h"
#include "audio/usb_mic.h"
#include "audio/spk_out.h"
#include "lib/lyrics.h"
#include "work/jobs.h"
#include "bt/bt_mic.h"
#include "app/rec_lamp.h"
#include "board/board.h"
#include "esp_log.h"
#include "esp_app_desc.h"
#include "esp_idf_version.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "ctrl";

/* ---- keys -> state ------------------------------------------------------------------ */
static void go(deck_state_t s)
{
    app_state_request(s);
    ui_set_state(app_state_get());
}

static bool is_play_state(deck_state_t s) { return s == DECK_SPEAKER_PICK || s == DECK_PLAYING || s == DECK_PAUSED; }
static uint32_t s_last_id = LIB_NONE;      /* last song played: PLAY resumes the list there */

/* ---- the board's own speaker, first in the list; its address is all zeros ---- */
static const td_peer_t k_here = { .name = "This device", .rssi = -40 };
static bool is_here(const td_peer_t *p) { return !memcmp(p->bda, k_here.bda, sizeof p->bda); }
static sing_t s_sing;

static void speakers_clear(bool scanning)
{
    ui_speakers_clear(scanning);
    if (spk_out_present()) ui_speaker_found(&k_here);
}

static void set_sing(sing_t mic)
{
    const deck_settings_t *c = app_settings();
    s_sing = mic;
    spk_out_sing(mic, c->sing_level, c->sing_echo);
    ui_set_sing(mic);
}

static void play_here(bool on)
{
    deck_settings_t *c = app_settings();
    if (c->this_speaker != on) { c->this_speaker = on; app_settings_save(); }
    if (!on) set_sing(SING_OFF);
    spk_out_volume(c->volume);
    spk_out_select(on);
    if (!on) return;
    bt_source_disconnect();
    ui_set_speaker(k_here.name, true);
}

/* karaoke: off, the USB microphone if there is one, the deck's own, off */
static void next_sing(void)
{
    if (!app_settings()->this_speaker) { ui_flash("To sing, pick This device as the speaker: Bluetooth is too late"); return; }
    sing_t to = s_sing == SING_OFF ? (usb_mic_ready() ? SING_USB : SING_BOARD) : s_sing == SING_USB ? SING_BOARD : SING_OFF;
    set_sing(to);
    ui_flash(to == SING_OFF ? "Microphone off" : to == SING_USB ? "Sing into the USB microphone" : "Sing close to the deck. If it howls, turn it down");
}

static void enter_play(void)
{
    if (is_play_state(app_state_get())) return;
    if (app_state_get() != DECK_STOPPED) go(DECK_STOPPED);
    bool here = app_settings()->this_speaker && spk_out_present();
    if (app_settings()->this_speaker != here) app_settings()->this_speaker = here;
    speakers_clear(!here);
    set_sing(SING_OFF);
    go(DECK_SPEAKER_PICK);
    if (here) play_here(true);
}

static bool s_scanning;                    /* a library scan is running */
static void play_from_at(uint32_t id, uint32_t start_ms);
static void play_from(uint32_t id) { play_from_at(id, 0); }

/* PLAY with nothing chosen: the song and spot from last time, if "resume" is on */
static void play_resume(void)
{
    deck_resume_t r;
    app_resume_get(&r);
    if (app_settings()->resume && r.id != LIB_NONE && library_pos_of(r.id) != LIB_NONE) play_from_at(r.id, r.pos_ms);
    else play_from(s_last_id);
}

static void play_from_at(uint32_t id, uint32_t start_ms)
{
    enter_play();
    if (!library_count()) { ui_flash(s_scanning ? "Still reading the card…" : "No songs yet: record some first"); ui_show_browse(); return; }
    if (id == LIB_NONE || library_pos_of(id) == LIB_NONE) {
        lib_track_t t;
        id = library_at(0, &t) ? t.id : 0;
    }
    if (!player_can_start()) ui_flash("Pick a speaker: the song starts when it connects");
    player_play_at(id, app_settings()->shuffle, start_ms);
}

static void change_volume(int delta)
{
    deck_settings_t *cfg = app_settings();
    int v = (int)cfg->volume + delta;
    cfg->volume = (uint8_t)(v < 0 ? 0 : v > 127 ? 127 : v);
    app_settings_save();
    bt_avrc_play_volume(cfg->volume);
    spk_out_volume(cfg->volume);
    char m[32];
    snprintf(m, sizeof m, "VOLUME %u%%", (unsigned)(cfg->volume * 100 / 127));
    ui_flash(m);
}

/* ---- microphones ---- */
static bool mic_source(void) { return app_settings()->rec_source != REC_SRC_PHONE; }
static const char *mic_failed(void)
{
    if (app_settings()->rec_source == REC_SRC_BT) return bt_mic_known() ? "The headset didn't start" : "Connect the headset as a speaker first: press PLAY";
    return app_settings()->rec_source != REC_SRC_USB ? "The microphones didn't start" : usb_mic_ready() ? "The USB microphone didn't start" : "Plug in a USB microphone";
}

static void set_mic_level(bool automatic, int level)
{
    deck_settings_t *cfg = app_settings();
    cfg->mic_auto = automatic;
    cfg->mic_level = (uint8_t)(level < 0 ? 0 : level >= MIC_LEVELS ? MIC_LEVELS - 1 : level);
    mic_set_level(cfg->mic_auto, cfg->mic_level);
}

/* the source or type changed while the deck was ready to record */
static void rearm(void)
{
    if (app_state_get() != DECK_REC_STANDBY) return;
    app_state_rearm();
    if (app_state_get() == DECK_STOPPED) ui_flash(mic_failed());
}

/* ---- settings ---- */
static void settings_info(void)
{
    char st[160], ab[200];
    uint64_t tot, fr;
    if (board_sd_space(&tot, &fr)) {
        snprintf(st, sizeof st, "%u songs in the library\n%.1f GB free of %.1f GB  (about %lu h of Opus 160)",
                 (unsigned)library_count(), fr / 1e9, tot / 1e9, (unsigned long)(fr * 8 / 160000 / 3600));
    } else {
        snprintf(st, sizeof st, "No SD card");
    }
    const esp_app_desc_t *d = esp_app_get_description();
    snprintf(ab, sizeof ab, "Tape Deck %s  ·  ESP-IDF %s\nBuilt %s %s\nOpen-source codecs: Espressif esp_audio_codec, LVGL. Record off the radio.",
             d->version, esp_get_idf_version(), d->date, d->time);
    ui_settings_info(st, ab);
}

static void apply_setting(const td_setting_change_t *c)
{
    deck_settings_t *cfg = app_settings();
    deck_state_t st = app_state_get();
    bool writing = st == DECK_RECORDING || st == DECK_REC_PAUSED;
    int32_t v = c->value;
    switch (c->which) {
    case TD_SET_REC_SOURCE:
    case TD_SET_REC_MODE:
    case TD_SET_OPUS_KBPS:
        if (writing) { ui_flash("Stop recording to change this"); return; }
        if (c->which == TD_SET_REC_SOURCE) cfg->rec_source = (uint8_t)v;
        else if (c->which == TD_SET_REC_MODE) cfg->rec_mode = (rec_mode_t)v;
        else cfg->opus_bitrate_kbps = (uint16_t)v;
        if (c->which != TD_SET_OPUS_KBPS && !(mic_source() && c->which == TD_SET_REC_MODE)) rearm();
        ui_set_state(app_state_get());
        break;
    case TD_SET_MIC_VOICE:
        if (writing) { ui_flash("Stop recording to change this"); return; }
        cfg->mic_voice = v;
        mic_set_voice(v);
        rearm();                                /* to WAV, a USB microphone is recorded raw without it */
        ui_set_state(app_state_get());
        break;
    case TD_SET_MIC_WAV:
    case TD_SET_USB_KHZ:
        if (writing) { ui_flash("Stop recording to change this"); return; }
        if (c->which == TD_SET_MIC_WAV) cfg->mic_wav = v; else cfg->usb_khz = (uint8_t)v;
        rearm();
        ui_set_state(app_state_get());
        break;
    case TD_SET_SING_LEVEL:     cfg->sing_level = (uint8_t)v; set_sing(s_sing); break;
    case TD_SET_SING_ECHO:      cfg->sing_echo = v; set_sing(s_sing); break;
    case TD_SET_MIC_AUTO:       set_mic_level(v, cfg->mic_level); break;
    case TD_SET_MIC_LEVEL:      set_mic_level(false, v); break;
    case TD_SET_AUTO_SPLIT:     cfg->auto_split_tracks = v; break;
    case TD_SET_MIN_TRACK_S:    cfg->min_track_seconds = (uint16_t)v; break;
    case TD_SET_KEEP_PARTIAL:   cfg->keep_partial_tracks = v; break;
    case TD_SET_SHUFFLE:        cfg->shuffle = v; player_set_shuffle(v); break;
    case TD_SET_REPEAT:         cfg->repeat = (uint8_t)v; break;
    case TD_SET_RESUME:         cfg->resume = v; break;
    case TD_SET_AUTO_RECONNECT: cfg->auto_reconnect = v; break;
    case TD_SET_COUNTER_TIME:   cfg->counter_time = v; break;
    case TD_SET_SCREEN_OFF_MIN: cfg->screen_off_min = (uint8_t)v; break;
    case TD_SET_SOUNDS:         cfg->sounds = (uint8_t)v; break;
    case TD_SET_LED_MIRROR:     cfg->led_mirror = v; break;
    case TD_SET_HISTORY:        cfg->history = v; history_enable(v); break;
    case TD_SET_CLOCK:          return;
    }
    app_settings_save();
    ui_settings_changed();
}

/* before each file: recording has the card to itself, and the lists follow along every 2 s */
static void scan_tick(void)
{
    static TickType_t last;
    static uint32_t shown;
    while (app_state_get() == DECK_RECORDING) vTaskDelay(pdMS_TO_TICKS(1000));
    TickType_t now = xTaskGetTickCount();
    if (now - last < pdMS_TO_TICKS(2000)) return;
    last = now;
    lib_status_t s;
    library_status(&s);
    if (s.added != shown) td_post(TD_EVT_LIBRARY_PROGRESS, NULL, 0);
    shown = s.added;
}

static void scan_task(void *arg)
{
    (void)arg;
    history_played_all(library_heard, scan_tick);           /* for shuffle: the songs known from the index */
    library_scan(scan_tick);
    lib_status_t s;
    library_status(&s);
    if (s.added) history_played_all(library_heard, scan_tick);          /* and the ones just found */
    td_post(TD_EVT_LIBRARY_REBUILT, NULL, 0);
    vTaskDelete(NULL);
}

/* checks the card for new, changed and removed songs; everything works meanwhile */
static void start_scan(void)
{
    if (s_scanning) return;
    s_scanning = true;
    if (xTaskCreatePinnedToCore(scan_task, "libscan", 8192, NULL, 2, NULL, 0) != pdPASS) s_scanning = false;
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
}

static void on_key(const td_key_event_t *k)
{
    ui_wake();
    deck_state_t st = app_state_get();
    bool play = is_play_state(st);
    switch (k->key) {
    case TD_KEY_REC:
        if (play) go(DECK_STOPPED);
        if (app_state_get() == DECK_STOPPED) {
            go(DECK_REC_STANDBY);
            if (app_state_get() == DECK_STOPPED) ui_flash(mic_failed());
        }
        else if (st == DECK_REC_STANDBY && mic_source()) start_tape();
        break;
    case TD_KEY_PLAY:
    case TD_KEY_PAUSE:
        if (st == DECK_RECORDING) go(DECK_REC_PAUSED);
        else if (st == DECK_REC_PAUSED) go(DECK_RECORDING);
        else if (st == DECK_REC_STANDBY && mic_source()) start_tape();
        else if (st == DECK_REC_STANDBY && k->key == TD_KEY_PLAY) bt_sink_remote_play_pause();  /* start the phone */
        else if (st == DECK_PLAYING) player_pause(true);
        else if (st == DECK_PAUSED) player_pause(false);
        else if (k->key == TD_KEY_PLAY && (st == DECK_STOPPED || st == DECK_SPEAKER_PICK)) {
            if (st == DECK_STOPPED && !library_count()) { enter_play(); ui_show_browse(); }
            else if (st == DECK_STOPPED && !player_can_start()) { enter_play(); ui_show_browse(); }
            else play_resume();
        }
        break;
    case TD_KEY_STOP:
        if (st == DECK_PLAYING || st == DECK_PAUSED) {
            if (player_current_id() != LIB_NONE) app_resume_set(player_current_id(), player_position_ms());
            app_resume_flush();
            player_stop();
            go(DECK_SPEAKER_PICK);                    /* keep the speaker */
        }
        else if (st != DECK_STOPPED) { go(DECK_STOPPED); ui_show_deck_anim(); }
        break;
    case TD_KEY_SPLIT:
        if (st == DECK_RECORDING) { recorder_split_now(); if (!mic_source()) bt_sink_refresh_metadata(); ui_flash("CUT"); }
        break;
    case TD_KEY_MODE: {
        if (st != DECK_STOPPED && st != DECK_REC_STANDBY) { ui_flash("Stop recording to change TYPE"); break; }
        deck_settings_t *cfg = app_settings();
        if (cfg->rec_source == REC_SRC_MIC && usb_mic_ready()) cfg->rec_source = REC_SRC_USB;
        else if ((cfg->rec_source == REC_SRC_MIC || cfg->rec_source == REC_SRC_USB) && bt_mic_known()) cfg->rec_source = REC_SRC_BT;
        else if (mic_source()) { cfg->rec_source = REC_SRC_PHONE; cfg->rec_mode = REC_MODE_LOSSLESS; }
        else if (cfg->rec_mode == REC_MODE_LOSSLESS) cfg->rec_mode = REC_MODE_OPUS;
        else cfg->rec_source = REC_SRC_MIC;
        app_settings_save();
        ui_settings_changed();
        if (mic_source()) {
            char m[80];
            snprintf(m, sizeof m, "%s to %s", cfg->rec_source == REC_SRC_BT ? "BT MIC: records the headset" : cfg->rec_source == REC_SRC_USB
                     ? "USB MIC: records it" : "MIC: records the room", app_mic_wav() ? "WAV" : "Opus");
            ui_flash(m);
        } else {
            ui_flash(cfg->rec_mode == REC_MODE_LOSSLESS ? "TYPE I · DIRECT: AAC kept bit-for-bit as .m4a (SBC phones record Opus)"
                                                        : "TYPE II · OPUS: any phone, re-encoded to Opus");
        }
        rearm();
        ui_set_state(app_state_get());
        break;
    }
    case TD_KEY_FF:
        if (st == DECK_RECORDING || st == DECK_REC_STANDBY) { if (!mic_source()) bt_sink_remote_next(); }
        else if (st == DECK_PLAYING || st == DECK_PAUSED) { if (k->long_press) player_seek_ms(10000); else player_next(); }
        break;
    case TD_KEY_REW:
        if (st == DECK_RECORDING || st == DECK_REC_STANDBY) { if (!mic_source()) bt_sink_remote_prev(); }
        else if (st == DECK_PLAYING || st == DECK_PAUSED) { if (k->long_press) player_seek_ms(-10000); else player_prev(); }
        break;
    case TD_KEY_VOL_UP:
    case TD_KEY_VOL_DOWN: {
        int d = k->key == TD_KEY_VOL_UP ? 1 : -1;
        if (play) change_volume(8 * d);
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
static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg; (void)base;
    deck_state_t st = app_state_get();
    char msg[160];

    switch ((td_event_id_t)id) {
    case TD_EVT_KEY: {
        const td_key_event_t *k = data;
        switch (k->key) {          /* the deck's own keys clunk; the speaker's buttons don't */
        case TD_KEY_REC: case TD_KEY_PLAY: case TD_KEY_STOP: case TD_KEY_PAUSE: deck_sound(SND_CLUNK); break;
        case TD_KEY_FF: case TD_KEY_REW: deck_sound(SND_WHIRR); break;
        case TD_KEY_SPLIT: case TD_KEY_MODE: deck_sound(SND_CLICK); break;
        default: break;
        }
        on_key(k);
        break;
    }

    case TD_EVT_SINK_CONNECTED:
        ui_set_source(((const td_peer_t *)data)->name);
        break;
    case TD_EVT_SINK_DISCONNECTED:
        ui_set_source(NULL);
        if (st == DECK_RECORDING || st == DECK_REC_PAUSED) go(DECK_REC_STANDBY);
        break;
    case TD_EVT_SINK_CODEC_CONFIGURED: {
        const td_codec_info_t *c = data;
        ui_set_codec(c);
        if (c->codec != TD_CODEC_AAC && app_settings()->rec_mode == REC_MODE_LOSSLESS)
            ui_flash("Phone sends SBC: DIRECT needs AAC, will record Opus");
        break;
    }
    case TD_EVT_SINK_STREAM_STARTED:
        if (st == DECK_REC_STANDBY) go(DECK_RECORDING);
        break;

    case TD_EVT_TRACK_CHANGED:
        ui_set_track((const td_track_meta_t *)data);
        break;
    case TD_EVT_COVER_ART_READY: {
        const td_cover_art_t *a = data;
        ui_set_art(a->jpeg, a->len);       /* UI takes ownership */
        break;
    }

    case TD_EVT_REC_TRACK_SAVED: {
        const td_saved_track_t *t = data;
        uint32_t lib = library_add(t->path);
        if (lib != LIB_NONE) ui_library_changed();
        history_recorded(t->title, t->artist, lib != LIB_NONE ? library_text(lib, LIB_ALBUM) : "", t->path, t->duration_ms);
        snprintf(msg, sizeof msg, "SAVED %s%s", t->title, t->partial ? " (partial)" : "");
        ui_flash(msg);
        break;
    }
    case TD_EVT_REC_DISCARDED:
        ui_flash("Skipped a short clip");
        break;
    case TD_EVT_REC_ERROR:
        switch (*(const td_rec_error_t *)data) {
        case TD_REC_NOTE_SBC_AS_OPUS: ui_flash("Phone sends SBC: recording as Opus"); break;
        case TD_REC_ERR_RATE:     ui_flash("Unsupported sample rate"); break;
        case TD_REC_ERR_CODEC:    ui_flash("Codec error: not recording"); break;
        case TD_REC_ERR_SD_WRITE: ui_flash("SD card error: is it full?"); break;
        case TD_REC_ERR_MIC:      ui_flash("The microphones stopped"); break;
        case TD_REC_ERR_OVERRUN:  ui_flash("SD card too slow: audio dropped"); break;
        }
        break;

    case TD_EVT_USB_MIC: {
        const td_usb_mic_t *m = data;
        bool in_use = app_settings()->rec_source == REC_SRC_USB && (st == DECK_REC_STANDBY || st == DECK_RECORDING || st == DECK_REC_PAUSED);
        switch (m->state) {
        case TD_USB_MIC_READY:
            if (m->channels > 2) snprintf(msg, sizeof msg, "Plugged in: %s (%u channels, records to WAV)", m->name, m->channels);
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
        ui_flash(m == TD_BT_MIC_READY ? "Headset connected: PLAY starts the tape"
                 : m == TD_BT_MIC_LOST ? "The headset disconnected" : "Couldn't reach the headset's microphone");
        break;
    }

    /* ---- play side ---- */
    case TD_EVT_SPEAKER_FOUND:
        ui_speaker_found((const td_peer_t *)data);
        break;
    case TD_EVT_SPEAKER_SCAN_DONE:
        ui_speakers_done();
        break;
    case TD_EVT_SPEAKER_CONNECTED: {
        const td_peer_t *p = data;
        if (app_settings()->this_speaker) { bt_source_disconnect(); break; }      /* it called us */
        ui_set_speaker(p->name[0] ? p->name : "Speaker", true);
        snprintf(msg, sizeof msg, "Connected to %s", p->name[0] ? p->name : "the speaker");
        ui_flash(msg);
        bt_avrc_play_volume(app_settings()->volume);
        break;
    }
    case TD_EVT_SPEAKER_DISCONNECTED:
        if (app_settings()->this_speaker) break;
        ui_set_speaker(NULL, false);
        if (st == DECK_PLAYING || st == DECK_PAUSED) ui_flash("Speaker disconnected");
        break;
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
        s_last_id = np->id;
        app_resume_set(np->id, 0);
        history_play_start(np->title, np->artist, np->album, library_text(np->id, LIB_PATH), np->duration_ms);
        ui_set_now_playing(np);
        lyrics_t words;
        ui_set_lyrics(lyrics_load(library_text(np->id, LIB_PATH), &words) ? &words : NULL);
        break;
    }
    case TD_EVT_PLAYBACK_STATE: {
        td_play_state_t ps = *(const td_play_state_t *)data;
        if (ps == TD_PLAY_PAUSED) app_resume_flush();
        if (ps == TD_PLAY_STOPPED) history_play_end();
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
        history_play_pos(*(const uint32_t *)data);
        if (player_current_id() != LIB_NONE) app_resume_set(player_current_id(), *(const uint32_t *)data);
        break;
    case TD_EVT_PLAYBACK_ART: {
        const td_cover_art_t *a = data;
        ui_set_art(a->jpeg, a->len);       /* UI takes ownership (NULL clears) */
        break;
    }
    case TD_EVT_PLAYBACK_ENDED:
        deck_sound(SND_AUTOSTOP);
        app_resume_set(LIB_NONE, 0);          /* side B finished: start over next time */
        ui_flash("END OF TAPE");
        break;

    /* ---- touch requests ---- */
    case TD_EVT_UI_PLAY_TRACK:
        play_from(*(const uint32_t *)data);
        ui_show_deck_anim();
        break;
    case TD_EVT_UI_PLAY_LIST: {
        const td_list_req_t *r = data;
        enter_play();
        if (!player_can_start()) ui_flash("Pick a speaker: the music starts when it connects");
        player_play_list(r->ids, r->n, r->first, r->shuffle);        /* takes the list */
        ui_set_modes(r->shuffle, app_settings()->repeat);
        ui_show_deck_anim();
        break;
    }
    case TD_EVT_UI_SAVE_LIST: {
        const td_list_req_t *r = data;
        playlist_t made;
        if (playlist_save_mix(TD_TAPE_DIR, r->ids, r->n, &made) == 0)
            snprintf(msg, sizeof msg, "Saved as %s: it's under TAPES", made.name);
        else snprintf(msg, sizeof msg, "Couldn't save the mix: is the card full?");
        free(r->ids);
        ui_note(msg);
        break;
    }
    case TD_EVT_UI_SING:
        next_sing();
        break;
    case TD_EVT_UI_WORKBENCH:
        ui_show_workbench();
        break;
    case TD_EVT_UI_FX: {                       /* the effects are set already; is their song playing? */
        const td_fx_req_t *r = data;
        if (st == DECK_RECORDING || st == DECK_REC_PAUSED) { ui_workbench_say("Stop recording to listen"); break; }
        enter_play();
        if (!player_can_start()) ui_workbench_say("No speaker yet: press PLAY on the deck and pick one");
        if (player_current_id() == r->id) { player_pause(false); break; }
        uint32_t *one = malloc(sizeof *one);
        if (!one) break;
        *one = r->id;
        player_play_list(one, 1, r->id, false);
        break;
    }
    case TD_EVT_JOBS: {
        const td_job_ev_t *e = data;
        if (e->library) ui_library_changed();
        ui_workbench_changed();
        if (e->state == JOB_DONE) ui_flash("The workbench has finished a job");
        if (e->state == JOB_FAILED) ui_flash("A workbench job failed: see the workbench");
        break;
    }
    case TD_EVT_UI_HISTORY:
        ui_show_history();
        break;
    case TD_EVT_UI_CLEAR_HISTORY:
        ui_flash(history_clear() ? "History erased" : "Couldn't erase all of the history");
        library_unheard();
        break;
    case TD_EVT_UI_SET_CLOCK:
        clock_set((time_t)*(const int64_t *)data);
        history_clock_was_set();
        ui_settings_changed();
        break;
    case TD_EVT_UI_CONNECT_SPEAKER: {
        const td_peer_t *p = data;
        enter_play();
        if (is_here(p)) { play_here(true); ui_flash("Playing on this device"); break; }
        if (app_settings()->this_speaker) play_here(false);
        ui_set_speaker(p->name[0] ? p->name : "Speaker", false);
        bt_source_connect(p->bda);
        break;
    }
    case TD_EVT_UI_SCAN:
        enter_play();
        speakers_clear(true);
        bt_source_scan(10);
        break;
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
    case TD_EVT_UI_BROWSE:
        if (st == DECK_REC_STANDBY || st == DECK_RECORDING || st == DECK_REC_PAUSED) break;
        enter_play();
        ui_show_browse();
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
        /* fall through */
    case TD_EVT_LIBRARY_PROGRESS:
        ui_library_changed();
        scan_info();
        break;
    case TD_EVT_UI_COUNTER_RESET:
        ui_counter_reset();
        break;
    case TD_EVT_UI_DECK:
        ui_show_deck_anim();
        break;

    case TD_EVT_SD_REMOVED:
        if (st != DECK_STOPPED) go(DECK_STOPPED);
        ui_flash("Insert an SD card to record");
        break;
    default:
        break;
    }
}

void app_controller_init(void)
{
    td_subscribe(ESP_EVENT_ANY_ID, on_event, NULL);
    board_buttons_init();
    rec_lamp_init();
    deck_sounds_init();
    ui_set_modes(app_settings()->shuffle, app_settings()->repeat);
    ui_library_changed();
    ui_set_state(app_state_get());
    start_scan();
}
