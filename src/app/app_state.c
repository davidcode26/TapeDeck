#include "audiofiles/flac_file.h"
#include "app/psram.h"
#include "app/app_state.h"
#include "app/called.h"
#include "app/awake.h"
#include "audio/mic.h"
#include "audio/spk_out.h"
#include "audio/usb_spk.h"
#include "audio/usb_mic.h"
#include "audio/usb_pcm.h"
#include "bt/bt_sink.h"
#include "bt/bt_source.h"
#include "rec/recorder.h"
#include "play/player.h"
#include "nvs.h"
#include "esp_log.h"
#include <stddef.h>
#include <string.h>

static const char *TAG = "deck";
static _Atomic deck_state_t s_state = DECK_BOOT;
static deck_settings_t s_settings = {
    .voice = { [REC_SRC_BT] = true },        /* a headset is for talking */
    .opus_bitrate_kbps = 160,
    .auto_split_tracks = true,
    .keep_partial_tracks = true,
    .split_delay_ms = 150,
    .led_mirror = true,
    .history = true,
    .mic_auto = true,
    .mic_level = 5,
    .prerec_s = 5,
    .usb_khz = 48,
    .sing_level = 50,
    .sing_echo = true,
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

static station_t s_station IN_PSRAM;                 /* url "": it was a song */
bool app_station_get(station_t *s) { *s = s_station; return s_station.url[0]; }

void app_station_set(const station_t *s)
{
    if (s ? !memcmp(s, &s_station, sizeof s_station) : !s_station.url[0]) return;
    if (s) s_station = *s; else memset(&s_station, 0, sizeof s_station);
    nvs_handle_t h;
    if (nvs_open("deck", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_blob(h, "station", &s_station, sizeof s_station);
        nvs_commit(h);
        nvs_close(h);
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
        deck_settings_t tmp = { 0 };                 /* saved by an older version: shorter */
        if (nvs_get_blob(h, "settings", &tmp, &len) == ESP_OK && len >= offsetof(deck_settings_t, others_play) && len <= sizeof(tmp)) {
            s_settings = tmp;
        }
        len = sizeof s_resume;
        if (nvs_get_blob(h, "resume", &s_resume, &len) != ESP_OK || len != sizeof s_resume) {
            s_resume.id = 0xFFFFFFFFu;
            s_resume.pos_ms = 0;
        }
        s_resume_saved = s_resume;
        len = sizeof s_station;
        if (nvs_get_blob(h, "station", &s_station, &len) != ESP_OK || len != sizeof s_station) memset(&s_station, 0, sizeof s_station);
        s_station.name[sizeof s_station.name - 1] = s_station.url[sizeof s_station.url - 1] = 0;
        nvs_close(h);
    }
#ifdef TD_STORE                             /* the apps for the App Store don't have these two, whatever was saved by another version */
    s_settings.keep_served = s_settings.others_play = false;
    s_settings.history = true;               /* no switch for it there: off in the full version before, it would stay off, and Most played and Siri would learn nothing */
#endif
}

void app_state_init(void)
{
    settings_load();
    s_state = DECK_STOPPED;
}

static bool is_rec(deck_state_t s) { return s == DECK_REC_STANDBY || s == DECK_RECORDING || s == DECK_REC_PAUSED; }
static bool is_play(deck_state_t s) { return s == DECK_SPEAKER_PICK || s == DECK_PLAYING || s == DECK_PAUSED; }

/* REC_STANDBY and up have one source armed: the Bluetooth sink, or a microphone: on-board, USB, headset */
static enum { ARM_NONE, ARM_PHONE, ARM_MIC, ARM_USB, ARM_BT } s_armed;
static int source_arm(void)
{
    static const uint8_t arm[] = { [REC_SRC_PHONE] = ARM_PHONE, [REC_SRC_MIC] = ARM_MIC, [REC_SRC_USB] = ARM_USB, [REC_SRC_BT] = ARM_BT };
    return s_settings.rec_source < sizeof arm ? arm[s_settings.rec_source] : ARM_PHONE;
}

bool app_mic_voice(void)
{
    return s_settings.rec_source != REC_SRC_PHONE && s_settings.rec_source <= REC_SRC_BT && s_settings.voice[s_settings.rec_source];
}

bool app_mic_raw(void)
{
    if (s_settings.rec_source != REC_SRC_USB) return false;
    return usb_mic_raw_only() || (s_settings.mic_to && !app_mic_voice());
}
bool app_mic_wav(void) { return s_settings.rec_source != REC_SRC_PHONE && (s_settings.mic_to || app_mic_raw()); }

/* FLAC ends at 8 channels of 24 bit */
static bool to_flac(void)
{
    if (s_settings.mic_to != MIC_TO_FLAC || !app_mic_wav()) return false;
    if (!app_mic_raw()) return true;
    const wav_fmt_t f = mic_raw_format();
    return f.rate ? flac_can(&f) : __builtin_popcount(usb_mic_picked()) <= FLAC_MAX_CH;
}
const char *app_mic_file(void) { return to_flac() ? "FLAC" : app_mic_wav() ? "WAV" : "Opus"; }

/* A plain mono one has the fader on the deck; WAV, and anything with more inputs, a screen of its own. */
bool app_inputs(void)
{
    if (s_settings.rec_source != REC_SRC_USB) return false;
    usb_inputs_t in;
    usb_mic_inputs(&in);
    return in.channels > 1 || (in.channels && app_mic_raw());
}
int app_mic_level(void) { return app_inputs() ? UP_UNITY : s_settings.mic_level; }

static uint32_t s_picked;                                     /* and which of its inputs */
static uint32_t s_raw_rate;                                   /* what the USB microphone was armed with; 0: not raw */
static uint32_t raw_rate(void) { return app_mic_raw() ? (s_settings.usb_khz ? s_settings.usb_khz : 48) * 1000u : 0; }

/* what the armed microphone sends, and the format of its file (.rate 0: Opus) */
static rec_input_t mic_input(wav_fmt_t *wav)
{
    const bool voice = app_mic_voice() && !s_raw_rate;
    *wav = !app_mic_wav() ? (wav_fmt_t){ 0 } : voice ? (wav_fmt_t){ 16000, 1, 16, false } : s_raw_rate ? mic_raw_format() : (wav_fmt_t){ 48000, 2, 16, false };
    return voice ? REC_IN_VOICE : REC_IN_MIC;
}

static void keep_last_seconds(void)
{
    if (s_armed < ARM_MIC) return;
    wav_fmt_t wav;
    const rec_input_t in = mic_input(&wav);
    recorder_ready(in, wav.rate ? &wav : NULL, s_settings.prerec_s * 1000u);
}

static void disarm(void)
{
    recorder_unready();
    if (s_armed >= ARM_MIC) mic_stop();
    if (s_armed == ARM_PHONE) bt_sink_disable();
    s_armed = ARM_NONE;
}

/* for the tags of what will be recorded; a phone's name comes with its connection */
static void name_source(int arm)
{
    char name[64] = "";
    usb_inputs_t in;
    if (arm == ARM_USB) { usb_mic_inputs(&in); snprintf(name, sizeof name, "%s", in.channels && in.name[0] ? in.name : "a USB microphone"); }
    else if (arm == ARM_BT) { uint8_t bda[6]; bt_source_headset(bda, name, sizeof name); if (!name[0]) strcpy(name, "a Bluetooth headset"); }
    else strcpy(name, "the deck's microphones");
    recorder_set_source(name);
}

static bool arm(void)
{
    if (source_arm() != ARM_PHONE) {
        mic_set_level(s_settings.mic_auto, app_mic_level());
        s_raw_rate = raw_rate();
        s_picked = usb_mic_picked();
        mic_set_voice(app_mic_voice());
        if (mic_start(source_arm() == ARM_BT ? MIC_HEADSET : source_arm() == ARM_USB ? MIC_USB : MIC_BOARD, s_raw_rate) != ESP_OK) return false;
        s_armed = source_arm();
        name_source(s_armed);
        keep_last_seconds();
    } else {
        bt_sink_enable(deck_called());
        s_armed = ARM_PHONE;
    }
    return true;
}

void app_state_rearm(void)
{
    if (s_state != DECK_REC_STANDBY) return;
    if (source_arm() != (int)s_armed || raw_rate() != s_raw_rate || (s_armed == ARM_USB && usb_mic_picked() != s_picked)) disarm();
    if (!arm()) { disarm(); s_state = DECK_STOPPED; }
}

static void change(deck_state_t next)
{
    deck_state_t prev = s_state;
    if (next == prev) return;
    ESP_LOGI(TAG, "%s -> %s", k_names[prev], k_names[next]);

    /* Leaving a role entirely */
    if (is_rec(prev) && !is_rec(next)) { recorder_stop(); disarm(); }
    if (is_play(prev) && !is_play(next)) { recorder_stop(); player_stop(); spk_out_select(false); usb_spk_select(false); bt_source_disable(); }

    switch (next) {
    case DECK_REC_STANDBY:
        if (prev == DECK_RECORDING || prev == DECK_REC_PAUSED) { recorder_stop(); keep_last_seconds(); }   /* phone left */
        if (!is_rec(prev)) {
            if (!arm()) { s_state = DECK_STOPPED; return; }
            recorder_new_tape();                              /* every REC press = a new Tape */
        }
        break;
    case DECK_RECORDING:
        if (prev == DECK_REC_PAUSED) recorder_pause(false);
        else {
            wav_fmt_t wav = { 0 };
            const rec_input_t in = s_armed == ARM_PHONE ? REC_IN_PHONE : mic_input(&wav);
            if (recorder_start(in, wav.rate ? &wav : NULL, to_flac()) != ESP_OK) { ESP_LOGW(TAG, "cannot record (no SD card?)"); return; }
        }
        break;
    case DECK_REC_PAUSED:
        recorder_pause(true);
        break;
    case DECK_SPEAKER_PICK:
        if (!is_play(prev)) {                 /* entering PLAY: reconnects the last speaker too */
            spk_out_select(s_settings.output == OUT_BOARD);
            usb_spk_select(s_settings.output == OUT_USB);
            if (s_settings.output == OUT_BT) { bt_source_enable(); bt_source_scan(10); }      /* only then: it takes 76 KB inside the chip */
        }
        break;
    default:
        break;
    }
    s_state = next;
}

/* Called only from the Tape Deck event loop (app_controller), so no locking. */
void app_state_request(deck_state_t next)
{
    static awake_t *rec, *play;
    awake_t *busy = awake_acquire("the deck");              /* no gap on the way from one to the other */
    change(next);
    awake_keep(&rec, "recording", s_state == DECK_RECORDING || recorder_radio());
    awake_keep(&play, "playing", s_state == DECK_PLAYING);
    awake_release(busy);
}
