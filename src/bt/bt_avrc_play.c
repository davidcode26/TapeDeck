#include "bt/bt_avrc_play.h"
#include "lib/library.h"
#include "bt/bip_xml.h"
#include "play/play_queue.h"
#include "esp_avrc_api.h"
#if __has_include("esp_avrc_tg_media.h")
#include "esp_avrc_tg_media.h"           /* from the patched Bluedroid (tools/bt_patch) */
#endif
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "avrc_play";

static bool     s_on;
/* the volume: asked for by the event loop, answered in Bluedroid's task */
static _Atomic bool s_ct_connected;
static _Atomic enum { TAKES_ASKING, TAKES_YES, TAKES_NO } s_takes_vol;
static _Atomic int  s_vol = -1;                        /* what the speaker is to have; -1: nothing yet */
static _Atomic uint32_t s_vol_ms;                      /* when it was told */
#define ECHO_MS 1000                                   /* that soon after, it is only repeating what it was told */
static _Atomic uint8_t s_tl;
static td_play_state_t s_state = TD_PLAY_STOPPED;
static uint32_t s_pos_ms;
static bool     s_reg[ESP_AVRC_RN_MAX_EVT];            /* speaker asked to be told about this */
static char     s_art_dir[LIB_PATH_MAX];

static uint8_t next_tl(void) { return atomic_fetch_add(&s_tl, 1) & 0x0F; }
static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static void send_volume(void)
{
    const int v = s_vol;
    if (v < 0) return;
    s_vol_ms = now_ms();
    esp_avrc_ct_send_set_absolute_volume_cmd(next_tl(), (uint8_t)v);
}

/* one answer per request, when it is turned */
static void ask_volume(void) { esp_avrc_ct_send_register_notification_cmd(next_tl(), ESP_AVRC_RN_VOLUME_CHANGE, 0); }

static esp_avrc_playback_stat_t to_avrc(td_play_state_t s)
{
    switch (s) {
    case TD_PLAY_PLAYING: return ESP_AVRC_PLAYBACK_PLAYING;
    case TD_PLAY_PAUSED:
    case TD_PLAY_WAITING: return ESP_AVRC_PLAYBACK_PAUSED;
    default:              return ESP_AVRC_PLAYBACK_STOPPED;
    }
}

static void notify(esp_avrc_rn_event_ids_t ev, esp_avrc_rn_rsp_t rsp)
{
    esp_avrc_rn_param_t p;
    memset(&p, 0, sizeof p);
    switch (ev) {
    case ESP_AVRC_RN_PLAY_STATUS_CHANGE: p.playback = to_avrc(s_state); break;
    case ESP_AVRC_RN_TRACK_CHANGE:       /* no browsing: 0 = "a track is selected" */
        if (s_state == TD_PLAY_STOPPED) memset(p.elm_id, 0xFF, 8);
        break;
    case ESP_AVRC_RN_PLAY_POS_CHANGED:   p.play_pos = s_state == TD_PLAY_STOPPED ? 0xFFFFFFFF : s_pos_ms; break;
    default: break;
    }
    if (rsp == ESP_AVRC_RN_RSP_CHANGED) {
        if (!s_reg[ev]) return;                         /* one CHANGED per registration */
        s_reg[ev] = false;
    }
    esp_avrc_tg_send_rn_rsp(ev, rsp, &p);
}

static td_key_t key_from_pt(uint8_t code, bool *ok)
{
    *ok = true;
    switch (code) {
    case ESP_AVRC_PT_CMD_PLAY:         return TD_KEY_PLAY;
    case ESP_AVRC_PT_CMD_PAUSE:        return TD_KEY_PAUSE;
    case ESP_AVRC_PT_CMD_STOP:         return TD_KEY_STOP;
    case ESP_AVRC_PT_CMD_FORWARD:      return TD_KEY_FF;
    case ESP_AVRC_PT_CMD_BACKWARD:     return TD_KEY_REW;
    default: *ok = false; return TD_KEY_PLAY;
    }
}

static void tg_cb(esp_avrc_tg_cb_event_t ev, esp_avrc_tg_cb_param_t *p)
{
    switch (ev) {
    case ESP_AVRC_TG_CONNECTION_STATE_EVT:
        if (!p->conn_stat.connected) { memset(s_reg, 0, sizeof s_reg); td_wind(0); }
        ESP_LOGI(TAG, "speaker remote control %s", p->conn_stat.connected ? "connected" : "gone");
        break;
    case ESP_AVRC_TG_PASSTHROUGH_CMD_EVT:
        if (p->psth_cmd.key_code == ESP_AVRC_PT_CMD_FAST_FORWARD || p->psth_cmd.key_code == ESP_AVRC_PT_CMD_REWIND) {      /* these are held */
            td_wind(p->psth_cmd.key_state ? 0 : p->psth_cmd.key_code == ESP_AVRC_PT_CMD_REWIND ? -1 : 1);
            break;
        }
        if (p->psth_cmd.key_state == 0) {               /* on press */
            bool ok;
            td_key_t k = key_from_pt(p->psth_cmd.key_code, &ok);
            td_key_event_t e = { .key = k };
            if (ok) td_post(TD_EVT_SPEAKER_REMOTE, &e, sizeof e);
        }
        break;
    case ESP_AVRC_TG_REGISTER_NOTIFICATION_EVT: {
        uint8_t id = p->reg_ntf.event_id;
        if (id < ESP_AVRC_RN_MAX_EVT) {
            s_reg[id] = true;
            notify((esp_avrc_rn_event_ids_t)id, ESP_AVRC_RN_RSP_INTERIM);
        }
        break;
    }
    case ESP_AVRC_TG_SET_ABSOLUTE_VOLUME_CMD_EVT:
        ESP_LOGI(TAG, "speaker volume %u/127", p->set_abs_vol.volume);
        break;
    default:
        break;
    }
}

static void ct_cb(esp_avrc_ct_cb_event_t ev, esp_avrc_ct_cb_param_t *p)
{
    switch (ev) {
    case ESP_AVRC_CT_CONNECTION_STATE_EVT:
        s_ct_connected = p->conn_stat.connected;
        s_takes_vol = TAKES_ASKING;
        if (!s_ct_connected) s_vol = -1;
        else esp_avrc_ct_send_get_rn_capabilities_cmd(next_tl());
        break;
    case ESP_AVRC_CT_GET_RN_CAPABILITIES_RSP_EVT: {
        esp_avrc_rn_evt_cap_mask_t caps = { .bits = p->get_rn_caps_rsp.evt_set.bits };
        const bool takes = esp_avrc_rn_evt_bit_mask_operation(ESP_AVRC_BIT_MASK_OP_TEST, &caps, ESP_AVRC_RN_VOLUME_CHANGE);
        s_takes_vol = takes ? TAKES_YES : TAKES_NO;
        if (takes) { send_volume(); ask_volume(); }
        break;
    }
    case ESP_AVRC_CT_CHANGE_NOTIFY_EVT:
        if (p->change_ntf.event_id != ESP_AVRC_RN_VOLUME_CHANGE) break;
        ask_volume();
        if (now_ms() - s_vol_ms > ECHO_MS) {
            const uint8_t v = p->change_ntf.event_parameter.volume & 0x7F;
            s_vol = v;
            td_post(TD_EVT_SPEAKER_VOLUME, &v, sizeof v);
        }
        break;
    default:
        break;
    }
}

void bt_avrc_play_enable(void)
{
    if (s_on) return;
    memset(s_reg, 0, sizeof s_reg);
#ifdef ESP_AVRC_TG_MEDIA_PATCH
    esp_avrc_tg_cover_art_enable(true);               /* before tg_init: goes into the SDP record */
#endif
    esp_avrc_ct_register_callback(ct_cb);
    esp_avrc_ct_init();
    esp_avrc_tg_register_callback(tg_cb);
    esp_avrc_tg_init();

    esp_avrc_rn_evt_cap_mask_t evs = { 0 };
    esp_avrc_rn_evt_bit_mask_operation(ESP_AVRC_BIT_MASK_OP_SET, &evs, ESP_AVRC_RN_PLAY_STATUS_CHANGE);
    esp_avrc_rn_evt_bit_mask_operation(ESP_AVRC_BIT_MASK_OP_SET, &evs, ESP_AVRC_RN_TRACK_CHANGE);
    esp_avrc_rn_evt_bit_mask_operation(ESP_AVRC_BIT_MASK_OP_SET, &evs, ESP_AVRC_RN_PLAY_POS_CHANGED);
    esp_avrc_tg_set_rn_evt_cap(&evs);

    esp_avrc_psth_bit_mask_t cmds = { 0 };
    const esp_avrc_pt_cmd_t want[] = { ESP_AVRC_PT_CMD_PLAY, ESP_AVRC_PT_CMD_PAUSE, ESP_AVRC_PT_CMD_STOP,
                                       ESP_AVRC_PT_CMD_FORWARD, ESP_AVRC_PT_CMD_BACKWARD,
                                       ESP_AVRC_PT_CMD_FAST_FORWARD, ESP_AVRC_PT_CMD_REWIND };
    for (size_t i = 0; i < sizeof want / sizeof want[0]; i++)
        esp_avrc_psth_bit_mask_operation(ESP_AVRC_BIT_MASK_OP_SET, &cmds, want[i]);
    esp_avrc_tg_set_psth_cmd_filter(ESP_AVRC_PSTH_FILTER_SUPPORTED_CMD, &cmds);
    s_on = true;
#ifndef ESP_AVRC_TG_MEDIA_PATCH
    ESP_LOGW(TAG, "stock Bluedroid: speakers get play status and buttons but no track info or art");
#endif
}

void bt_avrc_play_disable(void)
{
    if (!s_on) return;
    esp_avrc_tg_deinit();
    esp_avrc_ct_deinit();
    s_on = false;
    s_ct_connected = false;
    s_vol = -1;
}

void bt_avrc_play_set_track(const td_now_playing_t *np)
{
#ifdef ESP_AVRC_TG_MEDIA_PATCH
    esp_avrc_tg_media_info_t mi = { .title = np->title, .artist = np->artist, .album = np->album,
                                    .genre = np->genre, .track_no = np->track_no,
                                    .track_total = np->track_total, .duration_ms = np->duration_ms };
    if (!mi.track_no) { mi.track_no = np->queue_pos + 1; mi.track_total = queue_whole() ? np->queue_len : 0; }
    esp_avrc_tg_set_media_info(&mi);
#endif
    s_pos_ms = 0;
    if (s_on) notify(ESP_AVRC_RN_TRACK_CHANGE, ESP_AVRC_RN_RSP_CHANGED);
}

void bt_avrc_play_set_status(td_play_state_t st, uint32_t pos_ms)
{
    bool changed = to_avrc(st) != to_avrc(s_state);
    s_state = st;
    s_pos_ms = pos_ms;
#ifdef ESP_AVRC_TG_MEDIA_PATCH
    esp_avrc_tg_set_play_status(to_avrc(st), pos_ms, 0);
#endif
    if (!s_on) return;
    if (changed) notify(ESP_AVRC_RN_PLAY_STATUS_CHANGE, ESP_AVRC_RN_RSP_CHANGED);
    notify(ESP_AVRC_RN_PLAY_POS_CHANGED, ESP_AVRC_RN_RSP_CHANGED);
}

void bt_avrc_play_set_art_path(const char *track_path)
{
    snprintf(s_art_dir, sizeof s_art_dir, "%s", track_path ? track_path : "");
    char *slash = strrchr(s_art_dir, '/');
    if (slash) slash[1] = 0;
    else s_art_dir[0] = 0;
}

void bt_avrc_play_set_art(const uint8_t *jpeg, size_t len, uint32_t track_id)
{
#ifdef ESP_AVRC_TG_MEDIA_PATCH
    uint16_t w = 0, h = 0;
    if (!jpeg || !len || !jpeg_size(jpeg, len, &w, &h)) {
        esp_avrc_tg_set_cover_art(NULL, NULL, 0, 0, 0, NULL, 0);
        return;
    }
    uint8_t *thumb = NULL;
    size_t tlen = 0;
    if (s_art_dir[0]) {
        char p[LIB_BESIDE];
        snprintf(p, sizeof p, "%sthumb.jpg", s_art_dir);
        FILE *f = fopen(p, "rb");
        if (f) {
            fseek(f, 0, SEEK_END);
            long n = ftell(f);
            fseek(f, 0, SEEK_SET);
            if (n > 0 && n < 256 * 1024 && (thumb = malloc((size_t)n)) && fread(thumb, 1, (size_t)n, f) == (size_t)n)
                tlen = (size_t)n;
            fclose(f);
        }
    }
    /* BIP image handles are 7 digits; a new one makes the speaker fetch again */
    char handle[8];
    snprintf(handle, sizeof handle, "%07u", (unsigned)(track_id % 9999999u) + 1);
    esp_avrc_tg_set_cover_art(handle, jpeg, len, w, h, tlen ? thumb : NULL, tlen);
    free(thumb);
#else
    (void)jpeg; (void)len; (void)track_id;
#endif
}

void bt_avrc_play_volume(uint8_t vol127)
{
    s_vol = vol127 > 127 ? 127 : vol127;
    if (s_ct_connected && s_takes_vol == TAKES_YES) send_volume();        /* else when it has said so */
}

bool bt_avrc_play_has_volume(void) { return s_ct_connected && s_takes_vol != TAKES_NO; }
