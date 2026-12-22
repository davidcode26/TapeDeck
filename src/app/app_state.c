#include "app/app_state.h"
#include "audio/mic.h"
#include "bt/bt_sink.h"
#include "bt/bt_source.h"
#include "rec/recorder.h"
#include "play/player.h"
#include "nvs.h"
#include "esp_log.h"
#include <string.h>

static const char *TAG = "deck";
static deck_state_t s_state = DECK_BOOT;
static deck_settings_t s_settings = {
    .rec_mode = REC_MODE_LOSSLESS,
    .opus_bitrate_kbps = 160,
    .auto_split_tracks = true,
    .keep_partial_tracks = true,
    .min_track_seconds = 20,
    .split_delay_ms = 150,
    .volume = 90,
    .resume = true,
    .auto_reconnect = true,
    .screen_off_min = 5,
    .sounds = 1,
    .led_mirror = true,
    .history = true,
    .mic_auto = true,
    .mic_level = 5,
};
static deck_resume_t s_resume = { 0xFFFFFFFFu, 0 }, s_resume_saved = { 0xFFFFFFFFu, 0 };

void app_resume_get(deck_resume_t *r) { *r = s_resume; }

void app_resume_set(uint32_t id, uint32_t pos_ms)
{
    s_resume.id = id;
    s_resume.pos_ms = pos_ms;
    /* NVS is wear-levelled but not free: write when the song changes or the spot moved > 15 s */
    uint32_t d = pos_ms > s_resume_saved.pos_ms ? pos_ms - s_resume_saved.pos_ms : s_resume_saved.pos_ms - pos_ms;
    if (id == s_resume_saved.id && d < 15000 && pos_ms) return;
    app_resume_flush();
}

void app_resume_flush(void)
{
    if (!memcmp(&s_resume, &s_resume_saved, sizeof s_resume)) return;
    nvs_handle_t h;
    if (nvs_open("deck", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_blob(h, "resume", &s_resume, sizeof s_resume);
        nvs_commit(h);
        nvs_close(h);
        s_resume_saved = s_resume;
    }
}

static const char *k_names[] = {
    "BOOT", "STOPPED", "REC_STANDBY", "RECORDING", "REC_PAUSED",
    "SPEAKER_PICK", "PLAYING", "PAUSED",
};

const char *app_state_name(deck_state_t s) { return k_names[s]; }
deck_state_t app_state_get(void) { return s_state; }
deck_settings_t *app_settings(void) { return &s_settings; }

void app_settings_save(void)
{
    nvs_handle_t h;
    if (nvs_open("deck", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_blob(h, "settings", &s_settings, sizeof(s_settings));
        nvs_commit(h);
        nvs_close(h);
    }
}

static void settings_load(void)
{
    nvs_handle_t h;
    size_t len = sizeof(s_settings);
    if (nvs_open("deck", NVS_READONLY, &h) == ESP_OK) {
        deck_settings_t tmp;
        if (nvs_get_blob(h, "settings", &tmp, &len) == ESP_OK && len == sizeof(tmp)) {
            s_settings = tmp;
        }
        len = sizeof s_resume;
        if (nvs_get_blob(h, "resume", &s_resume, &len) != ESP_OK || len != sizeof s_resume) {
            s_resume.id = 0xFFFFFFFFu;
            s_resume.pos_ms = 0;
        }
        s_resume_saved = s_resume;
        nvs_close(h);
    }
}

void app_state_init(void)
{
    settings_load();
    s_state = DECK_STOPPED;
}

static bool is_rec(deck_state_t s) { return s == DECK_REC_STANDBY || s == DECK_RECORDING || s == DECK_REC_PAUSED; }
static bool is_play(deck_state_t s) { return s == DECK_SPEAKER_PICK || s == DECK_PLAYING || s == DECK_PAUSED; }

/* REC_STANDBY and up have one source armed: the Bluetooth sink or the microphones */
static enum { ARM_NONE, ARM_PHONE, ARM_MIC } s_armed;

static void disarm(void)
{
    if (s_armed == ARM_MIC) mic_stop();
    if (s_armed == ARM_PHONE) bt_sink_disable();
    s_armed = ARM_NONE;
}

static bool arm(void)
{
    if (s_settings.rec_source == REC_SRC_MIC) {
        mic_set_level(s_settings.mic_auto, s_settings.mic_level);
        if (mic_start() != ESP_OK) return false;
        s_armed = ARM_MIC;
    } else {
        bt_sink_enable("Tape Deck", s_settings.rec_mode);
        s_armed = ARM_PHONE;
    }
    return true;
}

void app_state_rearm(void)
{
    if (s_state != DECK_REC_STANDBY) return;
    bool mic = s_settings.rec_source == REC_SRC_MIC;
    if (mic != (s_armed == ARM_MIC)) disarm();
    if (!arm()) { disarm(); s_state = DECK_STOPPED; }
}

/* Called only from the Tape Deck event loop (app_controller), so no locking. */
void app_state_request(deck_state_t next)
{
    deck_state_t prev = s_state;
    if (next == prev) return;
    ESP_LOGI(TAG, "%s -> %s", k_names[prev], k_names[next]);

    /* Leaving a role entirely */
    if (is_rec(prev) && !is_rec(next)) { recorder_stop(); disarm(); }
    if (is_play(prev) && !is_play(next)) { player_stop(); bt_source_disable(); }

    switch (next) {
    case DECK_REC_STANDBY:
        if (prev == DECK_RECORDING || prev == DECK_REC_PAUSED) recorder_stop();  /* phone left */
        if (!is_rec(prev)) {
            if (!arm()) { s_state = DECK_STOPPED; return; }
            recorder_new_tape();                              /* every REC press = a new Tape */
        }
        break;
    case DECK_RECORDING:
        if (prev == DECK_REC_PAUSED) recorder_pause(false);
        else if (recorder_start(s_settings.rec_mode, s_armed == ARM_MIC) != ESP_OK) { ESP_LOGW(TAG, "cannot record (no SD card?)"); return; }
        break;
    case DECK_REC_PAUSED:
        recorder_pause(true);
        break;
    case DECK_SPEAKER_PICK:
        if (!is_play(prev)) {                 /* entering PLAY: reconnects the last speaker too */
            bt_source_enable();
            bt_source_scan(10);
        }
        break;
    default:
        break;
    }
    s_state = next;
}
