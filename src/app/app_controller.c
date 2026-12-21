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
#include "rec/recorder.h"
#include "ui/ui.h"
#include "audio/deck_sounds.h"
#include "app/rec_lamp.h"
#include "bsp/esp-bsp.h"
#include "iot_button.h"
#include "esp_log.h"
#include "esp_app_desc.h"
#include "esp_idf_version.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <sys/statvfs.h>

static const char *TAG = "ctrl";

/* ---- physical buttons -----------------------------------------------------------
 *   PLAY (BSP "MODE")  short: PLAY / pause / resume   · long: STOP
 *   SET                short: REC                    · long: SPLIT track
 *   VOL+ / VOL−        short: speaker volume         · long: next / previous track
 *                                                      (the phone's while recording, ours while playing)
 */
typedef struct { td_key_t short_key, long_key; } btn_map_t;
static const btn_map_t k_map[BSP_BUTTON_NUM] = {
    [BSP_BUTTON_SET]  = { TD_KEY_REC,      TD_KEY_SPLIT },
    [BSP_BUTTON_MODE] = { TD_KEY_PLAY,     TD_KEY_STOP  },
    [BSP_BUTTON_VOLP] = { TD_KEY_VOL_UP,   TD_KEY_FF    },
    [BSP_BUTTON_VOLM] = { TD_KEY_VOL_DOWN, TD_KEY_REW   },
};

static void btn_short(void *h, void *arg) { (void)h; td_key(k_map[(int)(intptr_t)arg].short_key, false); }
static void btn_long(void *h, void *arg)  { (void)h; td_key(k_map[(int)(intptr_t)arg].long_key, true); }

static void buttons_init(void)
{
    button_handle_t btns[BSP_BUTTON_NUM] = { 0 };
    int n = 0;
    if (bsp_iot_button_create(btns, &n, BSP_BUTTON_NUM) != ESP_OK) {
        ESP_LOGW(TAG, "buttons unavailable");
        return;
    }
    for (int i = 0; i < n && i < BSP_BUTTON_NUM; i++) {
        iot_button_register_cb(btns[i], BUTTON_SINGLE_CLICK, NULL, btn_short, (void *)(intptr_t)i);
        iot_button_register_cb(btns[i], BUTTON_LONG_PRESS_START, NULL, btn_long, (void *)(intptr_t)i);
    }
}

/* ---- keys -> state ------------------------------------------------------------------ */
static void go(deck_state_t s)
{
    app_state_request(s);
    ui_set_state(app_state_get());
}

static bool is_play_state(deck_state_t s) { return s == DECK_SPEAKER_PICK || s == DECK_PLAYING || s == DECK_PAUSED; }
static uint32_t s_last_id = LIB_NONE;      /* last song played: PLAY resumes the list there */

static void enter_play(void)
{
    if (is_play_state(app_state_get())) return;
    if (app_state_get() != DECK_STOPPED) go(DECK_STOPPED);
    ui_speakers_clear(true);
    go(DECK_SPEAKER_PICK);
}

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
    if (!library_count()) { ui_flash("No songs yet: record some first"); ui_show_browse(); return; }
    if (id == LIB_NONE || library_pos_of(id) == LIB_NONE) {
        lib_track_t t;
        id = library_at(0, &t) ? t.id : 0;
    }
    if (!bt_source_connected()) ui_flash("Pick a speaker: the song starts when it connects");
    player_play_at(id, app_settings()->shuffle, start_ms);
}

static void change_volume(int delta)
{
    deck_settings_t *cfg = app_settings();
    int v = (int)cfg->volume + delta;
    cfg->volume = (uint8_t)(v < 0 ? 0 : v > 127 ? 127 : v);
    app_settings_save();
    bt_avrc_play_volume(cfg->volume);
    char m[32];
    snprintf(m, sizeof m, "VOLUME %u%%", (unsigned)(cfg->volume * 100 / 127));
    ui_flash(m);
}

/* ---- settings ---- */
static void settings_info(void)
{
    char st[160], ab[200];
    struct statvfs v;
    if (statvfs(TD_ROOT, &v) == 0) {
        uint64_t fr = (uint64_t)v.f_bavail * v.f_frsize, tot = (uint64_t)v.f_blocks * v.f_frsize;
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
    case TD_SET_REC_MODE:
    case TD_SET_OPUS_KBPS:
        if (writing) { ui_flash("Stop recording to change this"); return; }
        if (c->which == TD_SET_REC_MODE) cfg->rec_mode = (rec_mode_t)v;
        else cfg->opus_bitrate_kbps = (uint16_t)v;
        if (st == DECK_REC_STANDBY) bt_sink_enable("Tape Deck", cfg->rec_mode);   /* re-advertise codecs */
        break;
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
    }
    app_settings_save();
    ui_settings_changed();
}

static bool s_rebuilding;

static void rebuild_task(void *arg)
{
    (void)arg;
    int n = library_rescan();
    td_post(TD_EVT_LIBRARY_REBUILT, &n, sizeof n);
    vTaskDelete(NULL);
}

static void on_key(const td_key_event_t *k)
{
    ui_wake();
    deck_state_t st = app_state_get();
    bool play = is_play_state(st);
    switch (k->key) {
    case TD_KEY_REC:
        if (play) go(DECK_STOPPED);
        if (app_state_get() == DECK_STOPPED) go(DECK_REC_STANDBY);
        break;
    case TD_KEY_PLAY:
    case TD_KEY_PAUSE:
        if (st == DECK_RECORDING) go(DECK_REC_PAUSED);
        else if (st == DECK_REC_PAUSED) go(DECK_RECORDING);
        else if (st == DECK_REC_STANDBY && k->key == TD_KEY_PLAY) bt_sink_remote_play_pause();  /* start the phone */
        else if (st == DECK_PLAYING) player_pause(true);
        else if (st == DECK_PAUSED) player_pause(false);
        else if (k->key == TD_KEY_PLAY && (st == DECK_STOPPED || st == DECK_SPEAKER_PICK)) {
            if (st == DECK_STOPPED && !library_count()) { enter_play(); ui_show_browse(); }
            else if (st == DECK_STOPPED && !bt_source_connected()) { enter_play(); ui_show_browse(); }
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
        if (st == DECK_RECORDING) { recorder_split_now(); bt_sink_refresh_metadata(); ui_flash("CUT"); }
        break;
    case TD_KEY_MODE: {
        if (st != DECK_STOPPED && st != DECK_REC_STANDBY) { ui_flash("Stop recording to change TYPE"); break; }
        deck_settings_t *cfg = app_settings();
        cfg->rec_mode = cfg->rec_mode == REC_MODE_LOSSLESS ? REC_MODE_OPUS : REC_MODE_LOSSLESS;
        app_settings_save();
        ui_set_state(st);
        ui_flash(cfg->rec_mode == REC_MODE_LOSSLESS
                     ? "TYPE I · DIRECT: AAC kept bit-for-bit as .m4a (SBC phones record Opus)"
                     : "TYPE II · OPUS: any phone, re-encoded to Opus");
        break;
    }
    case TD_KEY_FF:
        if (st == DECK_RECORDING || st == DECK_REC_STANDBY) bt_sink_remote_next();
        else if (st == DECK_PLAYING || st == DECK_PAUSED) { if (k->long_press) player_seek_ms(10000); else player_next(); }
        break;
    case TD_KEY_REW:
        if (st == DECK_RECORDING || st == DECK_REC_STANDBY) bt_sink_remote_prev();
        else if (st == DECK_PLAYING || st == DECK_PAUSED) { if (k->long_press) player_seek_ms(-10000); else player_prev(); }
        break;
    case TD_KEY_VOL_UP:
        if (play) change_volume(8);
        break;
    case TD_KEY_VOL_DOWN:
        if (play) change_volume(-8);
        break;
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
        if (library_add(t->path) != LIB_NONE) ui_library_changed();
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
        case TD_REC_ERR_OVERRUN:  ui_flash("SD card too slow: audio dropped"); break;
        }
        break;

    /* ---- play side ---- */
    case TD_EVT_SPEAKER_FOUND:
        ui_speaker_found((const td_peer_t *)data);
        break;
    case TD_EVT_SPEAKER_SCAN_DONE:
        ui_speakers_done();
        break;
    case TD_EVT_SPEAKER_CONNECTED: {
        const td_peer_t *p = data;
        ui_set_speaker(p->name[0] ? p->name : "Speaker", true);
        snprintf(msg, sizeof msg, "Connected to %s", p->name[0] ? p->name : "the speaker");
        ui_flash(msg);
        bt_avrc_play_volume(app_settings()->volume);
        break;
    }
    case TD_EVT_SPEAKER_DISCONNECTED:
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
        ui_set_now_playing(np);
        break;
    }
    case TD_EVT_PLAYBACK_STATE: {
        td_play_state_t ps = *(const td_play_state_t *)data;
        if (ps == TD_PLAY_PAUSED) app_resume_flush();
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
    case TD_EVT_UI_PLAY_GENRE: {
        const td_genre_req_t *r = data;
        enter_play();
        if (!bt_source_connected()) ui_flash("Pick a speaker: the music starts when it connects");
        const char *g[TD_MAX_GENRES];
        for (int i = 0; i < r->n && i < TD_MAX_GENRES; i++) g[i] = r->genre[i];
        player_play_genres(g, r->n, r->shuffle);
        if (r->n == 1) snprintf(msg, sizeof msg, "%s%s", r->shuffle ? "SHUFFLE  " : "", r->genre[0][0] ? r->genre[0] : "No genre");
        else snprintf(msg, sizeof msg, "%s%u GENRES", r->shuffle ? "SHUFFLE  " : "", (unsigned)r->n);
        ui_flash(msg);
        ui_show_deck_anim();
        break;
    }
    case TD_EVT_UI_CONNECT_SPEAKER: {
        const td_peer_t *p = data;
        enter_play();
        ui_set_speaker(p->name[0] ? p->name : "Speaker", false);
        bt_source_connect(p->bda);
        break;
    }
    case TD_EVT_UI_SCAN:
        enter_play();
        ui_speakers_clear(true);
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
        if (s_rebuilding) break;
        if (st != DECK_STOPPED && st != DECK_SPEAKER_PICK && st != DECK_REC_STANDBY) {
            ui_settings_info("Stop the tape first, then rebuild.", NULL);
            break;
        }
        s_rebuilding = true;
        ui_settings_info("Rebuilding the library…", NULL);
        if (xTaskCreatePinnedToCore(rebuild_task, "librescan", 8192, NULL, 3, NULL, 0) != pdPASS) s_rebuilding = false;
        break;
    }
    case TD_EVT_LIBRARY_REBUILT:
        s_rebuilding = false;
        ui_library_changed();
        settings_info();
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
    buttons_init();
    rec_lamp_init();
    deck_sounds_init();
    ui_set_modes(app_settings()->shuffle, app_settings()->repeat);
    ui_library_changed();
    ui_set_state(app_state_get());
}
