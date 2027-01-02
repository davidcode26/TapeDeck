#include "bt/bt_source.h"
#include "app/called.h"
#include "bt/bt_core.h"
#include "bt/bt_known.h"
#include "esp_td_pairing.h"
#include "bt/bt_avrc_play.h"
#include "app/app_state.h"
#include "esp_timer.h"
#include "esp_a2dp_api.h"
#include "esp_gap_bt_api.h"
#include "esp_log.h"
#include "esp_check.h"
#include "esp_coexist.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

static const char *TAG = "bt_src";

#define SEID_AAC 0     /* lower SEID = preferred when we initiate */
#define SEID_SBC 1
#define HANDS_FREE 0x111E                   /* the service of a headset: it takes phone calls, so it has a microphone */
#define SBC_MAX_BITPOOL 53   /* "high quality" joint stereo, ~328 kbps at 44.1 kHz */

typedef enum { MS_IDLE, MS_CHECKING, MS_STARTING, MS_STARTED, MS_STOPPING } media_state_t;

static bool            s_enabled, s_initialised, s_connected;
static _Atomic bool    s_waits;          /* for the stack to be rid of what A2DP did before (a phone that is still being hung up on): it takes a new start only then */
static volatile uint32_t s_trying;          /* ms, when it began to connect; 0: it doesn't */
static _Atomic media_state_t s_media;
#define USUAL_DELAY_MS 150
#define MOST_DELAY_MS  600                  /* the level meter can't wait for ever (vu.c) */
static _Atomic uint32_t s_delay_ms = USUAL_DELAY_MS;
static bool            s_want_stream;
static esp_a2d_conn_hdl_t s_conn;
static uint8_t         s_bda[6];
static char            s_name[64];
static bt_src_link_t   s_link;
static td_codec_info_t s_out;
static bool            s_peer_aac;

/* ---- remembered speaker ----------------------------------------------------------- */
static void remember(const uint8_t bda[6])
{
    nvs_handle_t h;
    if (nvs_open("td", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_blob(h, "speaker", bda, 6);
        nvs_commit(h);
        nvs_close(h);
    }
}

static bool recall(uint8_t bda[6])
{
    nvs_handle_t h;
    size_t n = 6;
    bool ok = false;
    if (nvs_open("td", NVS_READONLY, &h) == ESP_OK) {
        ok = nvs_get_blob(h, "speaker", bda, &n) == ESP_OK && n == 6;
        nvs_close(h);
    }
    return ok;
}

bool bt_source_last(uint8_t bda[6]) { return recall(bda); }

void bt_source_last_name(char *out, size_t cap)
{
    nvs_handle_t h;
    out[0] = 0;
    if (nvs_open("td", NVS_READONLY, &h) != ESP_OK) return;
    if (nvs_get_str(h, "speaker_name", out, &cap) != ESP_OK) out[0] = 0;
    nvs_close(h);
}

/* The last one that said it has a microphone; it stays when a plain speaker is connected after it. */
bool bt_source_headset(uint8_t bda[6], char *name, size_t cap)
{
    nvs_handle_t h;
    size_t n = 6;
    if (name) name[0] = 0;
    if (nvs_open("td", NVS_READONLY, &h) != ESP_OK) return false;
    const bool ok = nvs_get_blob(h, "headset", bda, &n) == ESP_OK && n == 6;
    if (ok && name && nvs_get_str(h, "headset_name", name, &cap) != ESP_OK) name[0] = 0;
    nvs_close(h);
    return ok;
}

static void remember_headset(void)
{
    nvs_handle_t h;
    if (nvs_open("td", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "headset", s_bda, 6);
    nvs_set_str(h, "headset_name", s_name);
    nvs_commit(h);
    nvs_close(h);
    td_post(TD_EVT_SPEAKER_MIC, NULL, 0);
}

/* ---- codec negotiation ------------------------------------------------------------ */
static void register_endpoints(void)
{
    esp_a2d_mcc_t aac = { .type = ESP_A2D_MCT_M24 };
    aac.cie.m24_info.obj_type   = ESP_A2D_M24_CIE_OBJ_TYPE_2_AAC_LC | ESP_A2D_M24_CIE_OBJ_TYPE_4_AAC_LC;
    aac.cie.m24_info.samp_freq1 = ESP_A2D_M24_CIE_SF1_44K;
    aac.cie.m24_info.samp_freq2 = ESP_A2D_M24_CIE_SF2_48K;
    aac.cie.m24_info.ch         = ESP_A2D_M24_CIE_CH_2;
    aac.cie.m24_info.vbr        = ESP_A2D_M24_CIE_VBR_SUPPORT;
    aac.cie.m24_info.br1 = 0x04; aac.cie.m24_info.br2 = 0xE2; aac.cie.m24_info.br3 = 0x00;  /* 320 kbps */
    esp_err_t e = esp_a2d_source_register_stream_endpoint(SEID_AAC, &aac);
    if (e != ESP_OK) ESP_LOGW(TAG, "AAC endpoint: %s (needs ESP_A2D_MAX_SEPS >= 2)", esp_err_to_name(e));

    esp_a2d_mcc_t sbc = { .type = ESP_A2D_MCT_SBC };
    sbc.cie.sbc_info.samp_freq    = ESP_A2D_SBC_CIE_SF_44K | ESP_A2D_SBC_CIE_SF_48K;
    sbc.cie.sbc_info.ch_mode      = ESP_A2D_SBC_CIE_CH_MODE_JOINT_STEREO | ESP_A2D_SBC_CIE_CH_MODE_STEREO |
                                    ESP_A2D_SBC_CIE_CH_MODE_DUAL_CHANNEL | ESP_A2D_SBC_CIE_CH_MODE_MONO;
    sbc.cie.sbc_info.block_len    = ESP_A2D_SBC_CIE_BLOCK_LEN_4 | ESP_A2D_SBC_CIE_BLOCK_LEN_8 |
                                    ESP_A2D_SBC_CIE_BLOCK_LEN_12 | ESP_A2D_SBC_CIE_BLOCK_LEN_16;
    sbc.cie.sbc_info.num_subbands = ESP_A2D_SBC_CIE_NUM_SUBBANDS_4 | ESP_A2D_SBC_CIE_NUM_SUBBANDS_8;
    sbc.cie.sbc_info.alloc_mthd   = ESP_A2D_SBC_CIE_ALLOC_MTHD_SNR | ESP_A2D_SBC_CIE_ALLOC_MTHD_LOUDNESS;
    sbc.cie.sbc_info.min_bitpool  = 2;
    sbc.cie.sbc_info.max_bitpool  = SBC_MAX_BITPOOL;
    esp_a2d_source_register_stream_endpoint(SEID_SBC, &sbc);
}

/* Narrow the selected sink SEP's capabilities to one configuration we like:
 * 44.1 kHz (what nearly all music and our recordings are), stereo, best quality. */
static void set_preference(esp_a2d_conn_hdl_t conn, const esp_a2d_mcc_t *caps)
{
    esp_a2d_mcc_t pref = { .type = caps->type };
    if (caps->type == ESP_A2D_MCT_M24) {
        const esp_a2d_cie_m24_t *c = &caps->cie.m24_info;
        esp_a2d_cie_m24_t *p = &pref.cie.m24_info;
        p->obj_type = (c->obj_type & ESP_A2D_M24_CIE_OBJ_TYPE_2_AAC_LC) ? ESP_A2D_M24_CIE_OBJ_TYPE_2_AAC_LC
                                                                         : ESP_A2D_M24_CIE_OBJ_TYPE_4_AAC_LC;
        if (c->samp_freq1 & ESP_A2D_M24_CIE_SF1_44K) p->samp_freq1 = ESP_A2D_M24_CIE_SF1_44K;
        else p->samp_freq2 = ESP_A2D_M24_CIE_SF2_48K;
        p->ch = (c->ch & ESP_A2D_M24_CIE_CH_2) ? ESP_A2D_M24_CIE_CH_2 : ESP_A2D_M24_CIE_CH_1;
        p->vbr = c->vbr & ESP_A2D_M24_CIE_VBR_SUPPORT;
        uint32_t br = ((uint32_t)(c->br1 & ESP_A2D_M24_CIE_BR1_MSK) << 16) | ((uint32_t)c->br2 << 8) | c->br3;
        if (!br || br > 320000) br = 320000;
        p->br1 = (br >> 16) & ESP_A2D_M24_CIE_BR1_MSK; p->br2 = (br >> 8) & 0xFF; p->br3 = br & 0xFF;
        p->drc = 0;
    } else if (caps->type == ESP_A2D_MCT_SBC) {
        const esp_a2d_cie_sbc_t *c = &caps->cie.sbc_info;
        esp_a2d_cie_sbc_t *p = &pref.cie.sbc_info;
        p->samp_freq = (c->samp_freq & ESP_A2D_SBC_CIE_SF_44K) ? ESP_A2D_SBC_CIE_SF_44K : ESP_A2D_SBC_CIE_SF_48K;
        p->ch_mode = (c->ch_mode & ESP_A2D_SBC_CIE_CH_MODE_JOINT_STEREO) ? ESP_A2D_SBC_CIE_CH_MODE_JOINT_STEREO
                   : (c->ch_mode & ESP_A2D_SBC_CIE_CH_MODE_STEREO)       ? ESP_A2D_SBC_CIE_CH_MODE_STEREO
                   : (c->ch_mode & ESP_A2D_SBC_CIE_CH_MODE_DUAL_CHANNEL) ? ESP_A2D_SBC_CIE_CH_MODE_DUAL_CHANNEL
                                                                         : ESP_A2D_SBC_CIE_CH_MODE_MONO;
        p->block_len = (c->block_len & ESP_A2D_SBC_CIE_BLOCK_LEN_16) ? ESP_A2D_SBC_CIE_BLOCK_LEN_16
                     : (c->block_len & ESP_A2D_SBC_CIE_BLOCK_LEN_12) ? ESP_A2D_SBC_CIE_BLOCK_LEN_12
                     : (c->block_len & ESP_A2D_SBC_CIE_BLOCK_LEN_8)  ? ESP_A2D_SBC_CIE_BLOCK_LEN_8
                                                                     : ESP_A2D_SBC_CIE_BLOCK_LEN_4;
        p->num_subbands = (c->num_subbands & ESP_A2D_SBC_CIE_NUM_SUBBANDS_8) ? ESP_A2D_SBC_CIE_NUM_SUBBANDS_8
                                                                             : ESP_A2D_SBC_CIE_NUM_SUBBANDS_4;
        p->alloc_mthd = (c->alloc_mthd & ESP_A2D_SBC_CIE_ALLOC_MTHD_LOUDNESS) ? ESP_A2D_SBC_CIE_ALLOC_MTHD_LOUDNESS
                                                                              : ESP_A2D_SBC_CIE_ALLOC_MTHD_SNR;
        p->min_bitpool = c->min_bitpool > 2 ? c->min_bitpool : 2;
        p->max_bitpool = c->max_bitpool < SBC_MAX_BITPOOL ? c->max_bitpool : SBC_MAX_BITPOOL;
    } else {
        return;
    }
    esp_err_t e = esp_a2d_source_set_pref_mcc(conn, &pref);
    if (e != ESP_OK) ESP_LOGW(TAG, "set_pref_mcc: %s", esp_err_to_name(e));
}

static void on_codec_cfg(const esp_a2d_mcc_t *mcc)
{
    memset(&s_out, 0, sizeof s_out);
    uint16_t mtu = s_link.mtu;
    memset(&s_link, 0, sizeof s_link);
    s_link.mtu = mtu;
    s_out.bits_per_sample = 16;
    if (mcc->type == ESP_A2D_MCT_M24) {
        const esp_a2d_cie_m24_t *m = &mcc->cie.m24_info;
        s_link.codec = TD_CODEC_AAC;
        s_link.sample_rate = (m->samp_freq1 & ESP_A2D_M24_CIE_SF1_44K) ? 44100 : 48000;
        s_link.channels = (m->ch & ESP_A2D_M24_CIE_CH_1) ? 1 : 2;
        s_link.aac_max_bps = ((uint32_t)(m->br1 & ESP_A2D_M24_CIE_BR1_MSK) << 16) | ((uint32_t)m->br2 << 8) | m->br3;
        s_link.aac_vbr = m->vbr & ESP_A2D_M24_CIE_VBR_SUPPORT;
        s_out.bitrate_kbps = s_link.aac_max_bps ? s_link.aac_max_bps / 1000 : 256;
    } else {
        const esp_a2d_cie_sbc_t *c = &mcc->cie.sbc_info;
        s_link.codec = TD_CODEC_SBC;
        s_link.sample_rate = (c->samp_freq & ESP_A2D_SBC_CIE_SF_48K) ? 48000 : (c->samp_freq & ESP_A2D_SBC_CIE_SF_44K) ? 44100
                           : (c->samp_freq & ESP_A2D_SBC_CIE_SF_32K) ? 32000 : 16000;
        s_link.sbc_ch_mode = (c->ch_mode & ESP_A2D_SBC_CIE_CH_MODE_JOINT_STEREO) ? 3 : (c->ch_mode & ESP_A2D_SBC_CIE_CH_MODE_STEREO) ? 2
                           : (c->ch_mode & ESP_A2D_SBC_CIE_CH_MODE_DUAL_CHANNEL) ? 1 : 0;
        s_link.channels = s_link.sbc_ch_mode == 0 ? 1 : 2;
        s_link.sbc_blocks = (c->block_len & ESP_A2D_SBC_CIE_BLOCK_LEN_16) ? 16 : (c->block_len & ESP_A2D_SBC_CIE_BLOCK_LEN_12) ? 12
                          : (c->block_len & ESP_A2D_SBC_CIE_BLOCK_LEN_8) ? 8 : 4;
        s_link.sbc_subbands = (c->num_subbands & ESP_A2D_SBC_CIE_NUM_SUBBANDS_8) ? 8 : 4;
        s_link.sbc_alloc = (c->alloc_mthd & ESP_A2D_SBC_CIE_ALLOC_MTHD_LOUDNESS) ? 0 : 1;
        s_link.sbc_bitpool = c->max_bitpool < SBC_MAX_BITPOOL ? c->max_bitpool : SBC_MAX_BITPOOL;
        s_out.bitrate_kbps = 328;
    }
    s_out.codec = s_link.codec;
    s_out.sample_rate = s_link.sample_rate;
    s_out.channels = s_link.channels;
    ESP_LOGI(TAG, "speaker takes %s %lu Hz %u ch", s_link.codec == TD_CODEC_AAC ? "AAC" : "SBC",
             (unsigned long)s_link.sample_rate, s_link.channels);
    td_post(TD_EVT_SPEAKER_CODEC, &s_out, sizeof s_out);
}

/* ---- media channel --------------------------------------------------------------- */
static void media_kick(void)
{
    if (!s_connected || !s_want_stream || s_media != MS_IDLE) return;
    s_media = MS_CHECKING;
    esp_a2d_media_ctrl(ESP_A2D_MEDIA_CTRL_CHECK_SRC_RDY);
}

static void set_streaming(bool on)
{
    bool was = s_media == MS_STARTED;
    s_media = on ? MS_STARTED : MS_IDLE;
    if (was != on) td_post(TD_EVT_SPEAKER_STREAMING, &on, sizeof on);
}

static void on_media_ack(esp_a2d_media_ctrl_t cmd, bool ok)
{
    switch (cmd) {
    case ESP_A2D_MEDIA_CTRL_CHECK_SRC_RDY:
        if (ok && s_want_stream) { s_media = MS_STARTING; esp_a2d_media_ctrl(ESP_A2D_MEDIA_CTRL_START); }
        else s_media = MS_IDLE;
        break;
    case ESP_A2D_MEDIA_CTRL_START:
        if (ok) set_streaming(true);
        else { ESP_LOGW(TAG, "speaker refused to start"); s_media = MS_IDLE; }
        if (ok && !s_want_stream) { s_media = MS_STOPPING; esp_a2d_media_ctrl(ESP_A2D_MEDIA_CTRL_SUSPEND); }
        break;
    case ESP_A2D_MEDIA_CTRL_SUSPEND:
        set_streaming(false);
        if (s_want_stream) media_kick();      /* resumed while we were suspending */
        break;
    default:
        break;
    }
}

/* Wi-Fi and Bluetooth share one radio. While a speaker plays, the sound goes first: or a page that
 * shows the screen takes the radio for so long that the speaker runs dry (heard on the CoreBoard-1). */
static void radio_for_sound(bool on)
{
    static bool was;
    if (on == was) return;
    was = on;
    esp_coex_preference_set(on ? ESP_COEX_PREFER_BT : ESP_COEX_PREFER_BALANCE);
}

void bt_source_stream_start(void)
{
    s_want_stream = true;
    radio_for_sound(true);
    media_kick();
}

void bt_source_stream_stop(void)
{
    s_want_stream = false;
    radio_for_sound(false);
    if (s_media == MS_STARTED) {
        s_media = MS_STOPPING;
        esp_a2d_media_ctrl(ESP_A2D_MEDIA_CTRL_SUSPEND);
    }
}

bool bt_source_streaming(void) { return s_media == MS_STARTED; }

esp_err_t bt_source_send(const uint8_t *data, size_t len, uint16_t frames, uint32_t ts)
{
    if (s_media != MS_STARTED) return ESP_ERR_INVALID_STATE;
    if (!len || len + BT_SRC_OVERHEAD > s_link.mtu) return ESP_ERR_INVALID_SIZE;
    esp_a2d_audio_buff_t *b = esp_a2d_audio_buff_alloc((uint16_t)len);
    if (!b) return ESP_ERR_NO_MEM;
    memcpy(b->data, data, len);
    b->data_len = (uint16_t)len;
    b->number_frame = frames;
    b->timestamp = ts;
    for (int retry = 0; retry < 10; retry++) {
        esp_err_t e = esp_a2d_source_audio_data_send(s_conn, b);
        if (e == ESP_OK) return ESP_OK;            /* the stack owns b now */
        if (e == ESP_ERR_INVALID_ARG || e == ESP_ERR_INVALID_SIZE || e == ESP_ERR_INVALID_STATE) {
            esp_a2d_audio_buff_free(b);
            return e;
        }
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    esp_a2d_audio_buff_free(b);
    return ESP_ERR_TIMEOUT;
}

/* ---- callbacks ---------------------------------------------------------------------- */
static void start(void);
static void a2d_cb(esp_a2d_cb_event_t ev, esp_a2d_cb_param_t *p)
{
    if (ev == ESP_A2D_PROF_STATE_EVT) {
        const bool again = p->a2d_prof_stat.init_state == ESP_A2D_DEINIT_SUCCESS && s_enabled && s_waits;
        s_waits = false;
        if (again) { start(); return; }
    } else if (s_waits) return;                              /* about the time before */
    switch (ev) {
    case ESP_A2D_PROF_STATE_EVT:
        if (p->a2d_prof_stat.init_state == ESP_A2D_INIT_SUCCESS) {
            register_endpoints();
            uint8_t bda[6];
            if (s_enabled && app_settings()->output == OUT_BT && recall(bda)) bt_source_connect(bda, false);   /* the speaker from last time */
        }
        break;
    case ESP_A2D_CONNECTION_STATE_EVT:
        if (p->conn_stat.state == ESP_A2D_CONNECTION_STATE_CONNECTED) {
            /* only the one we called, or one the user picked before */
            if (!(s_trying && !memcmp(p->conn_stat.remote_bda, s_bda, 6)) && !known_is(p->conn_stat.remote_bda, KNOWN_SPEAKER)) {
                ESP_LOGW(TAG, "turned away: nobody picked it");
                esp_a2d_source_disconnect(p->conn_stat.remote_bda);
                break;
            }
            esp_td_pairing(false, NULL);
            s_connected = true;
            s_trying = 0;
            s_conn = p->conn_stat.conn_hdl;
            s_link.mtu = p->conn_stat.audio_mtu;
            memcpy(s_bda, p->conn_stat.remote_bda, 6);
            remember(s_bda);
            esp_bt_gap_read_remote_name(s_bda);    /* SPEAKER_CONNECTED follows with the name */
            ESP_LOGI(TAG, "speaker connected, MTU %u", s_link.mtu);
        } else if (p->conn_stat.state == ESP_A2D_CONNECTION_STATE_DISCONNECTED) {
            if (!s_trying && memcmp(p->conn_stat.remote_bda, s_bda, 6)) break;            /* one we turned away */
            const bool was = s_connected, other = s_trying && memcmp(p->conn_stat.remote_bda, s_bda, 6);
            if (!other) { s_trying = 0; esp_td_pairing(false, NULL); }
            s_connected = false;
            s_delay_ms = USUAL_DELAY_MS;
            set_streaming(false);
            s_media = MS_IDLE;
            radio_for_sound(false);
            const td_spk_gone_t why = other ? TD_SPK_CHANGED : was ? TD_SPK_LOST : TD_SPK_NO_ANSWER;
            td_post(TD_EVT_SPEAKER_DISCONNECTED, &why, sizeof why);
        }
        break;
    case ESP_A2D_REPORT_SNK_ALL_CODEC_CAPS_EVT:
        s_peer_aac = false;
        for (int i = 0; i < p->a2d_report_snk_all_codec_caps_stat.sep_num; i++) {
            const esp_a2d_mcc_t *m = &p->a2d_report_snk_all_codec_caps_stat.sep_mcc[i].mcc;
            if (m->type == ESP_A2D_MCT_M24) s_peer_aac = true;
            /* every codec the speaker offers, also those the deck has no encoder for: to see what is worth adding */
            const uint8_t *c = (const uint8_t *)&m->cie;
            const unsigned maker = c[0] | c[1] << 8 | (unsigned)c[2] << 16 | (unsigned)c[3] << 24, id = c[4] | c[5] << 8;
            const char *name = m->type == ESP_A2D_MCT_SBC ? "SBC" : m->type == ESP_A2D_MCT_M12 ? "MPEG-1/2 audio (MP3)" :
                               m->type == ESP_A2D_MCT_M24 ? "AAC" : m->type == ESP_A2D_MCT_ATRAC ? "ATRAC" :
                               m->type != ESP_A2D_MCT_NON_A2DP ? "of a kind the deck doesn't know" :
                               maker == 0x004F && id == 0x0001 ? "aptX" : maker == 0x00D7 && id == 0x0024 ? "aptX HD" :
                               maker == 0x012D && id == 0x00AA ? "LDAC" : "a maker's own";
            (void)name; (void)maker; (void)id;              /* a build without a log uses none of them */
            ESP_LOGI(TAG, "the speaker offers %s (endpoint %u, kind 0x%02x, %02x %02x %02x %02x %02x %02x %02x)", name,
                     p->a2d_report_snk_all_codec_caps_stat.sep_mcc[i].seid, m->type, c[0], c[1], c[2], c[3], c[4], c[5], c[6]);
        }
        break;
    case ESP_A2D_REPORT_SNK_CODEC_CAPS_EVT:
        set_preference(p->a2d_report_snk_codec_caps_stat.conn_hdl, &p->a2d_report_snk_codec_caps_stat.mcc);
        break;
    case ESP_A2D_REPORT_SNK_DELAY_VALUE_EVT: {          /* in 0.1 ms; may come before it counts as connected, and again */
        const uint32_t ms = p->a2d_report_delay_value_stat.delay_value / 10;
        if (!ms) break;                                 /* nobody is that fast */
        s_delay_ms = ms < MOST_DELAY_MS ? ms : MOST_DELAY_MS;
        ESP_LOGI(TAG, "the speaker's delay: %u ms", (unsigned)ms);
        break;
    }
    case ESP_A2D_AUDIO_CFG_EVT:
        on_codec_cfg(&p->audio_cfg.mcc);
        break;
    case ESP_A2D_MEDIA_CTRL_ACK_EVT:
        on_media_ack(p->media_ctrl_stat.cmd, p->media_ctrl_stat.status == ESP_A2D_MEDIA_CTRL_ACK_SUCCESS);
        break;
    case ESP_A2D_AUDIO_STATE_EVT:
        /* the speaker can suspend us itself (e.g. its own pause button, or a phone call) */
        if (p->audio_stat.state == ESP_A2D_AUDIO_STATE_STARTED) set_streaming(true);
        else if (s_media == MS_STARTED) set_streaming(false);
        break;
    default:
        break;
    }
}

static void gap_cb(esp_bt_gap_cb_event_t ev, esp_bt_gap_cb_param_t *p)
{
    switch (ev) {
    case ESP_BT_GAP_DISC_RES_EVT: {
        td_peer_t peer = { .rssi = -127 };
        memcpy(peer.bda, p->disc_res.bda, 6);
        bool is_audio = false;
        for (int i = 0; i < p->disc_res.num_prop; i++) {
            esp_bt_gap_dev_prop_t *pr = &p->disc_res.prop[i];
            if (pr->type == ESP_BT_GAP_DEV_PROP_COD) {
                uint32_t cod;
                memcpy(&cod, pr->val, 4);
                is_audio = (esp_bt_gap_get_cod_srvc(cod) & ESP_BT_COD_SRVC_RENDERING) ||
                           esp_bt_gap_get_cod_major_dev(cod) == ESP_BT_COD_MAJOR_DEV_AV;
            } else if (pr->type == ESP_BT_GAP_DEV_PROP_RSSI) {
                peer.rssi = *(int8_t *)pr->val;
            } else if (pr->type == ESP_BT_GAP_DEV_PROP_BDNAME && !peer.name[0]) {
                size_t n = pr->len < (int)sizeof peer.name - 1 ? (size_t)pr->len : sizeof peer.name - 1;
                memcpy(peer.name, pr->val, n);
            } else if (pr->type == ESP_BT_GAP_DEV_PROP_EIR && !peer.name[0]) {
                uint8_t len = 0;
                uint8_t *nm = esp_bt_gap_resolve_eir_data(pr->val, ESP_BT_EIR_TYPE_CMPL_LOCAL_NAME, &len);
                if (!nm) nm = esp_bt_gap_resolve_eir_data(pr->val, ESP_BT_EIR_TYPE_SHORT_LOCAL_NAME, &len);
                if (nm) { len = len < sizeof peer.name - 1 ? len : sizeof peer.name - 1; memcpy(peer.name, nm, len); }
            }
        }
        ESP_LOGI(TAG, "found %02x:%02x:..:%02x \"%s\" at %d dBm: %s", peer.bda[0], peer.bda[1], peer.bda[5], peer.name, peer.rssi, is_audio ? "a speaker" : "not for sound, left out");
        if (is_audio) td_post(TD_EVT_SPEAKER_FOUND, &peer, sizeof peer);
        break;
    }
    case ESP_BT_GAP_DISC_STATE_CHANGED_EVT:
        if (p->disc_st_chg.state == ESP_BT_GAP_DISCOVERY_STOPPED) td_post(TD_EVT_SPEAKER_SCAN_DONE, NULL, 0);
        break;
    case ESP_BT_GAP_READ_REMOTE_NAME_EVT: {
        td_peer_t peer = { .rssi = 0 };
        memcpy(peer.bda, s_bda, 6);
        if (p->read_rmt_name.stat == ESP_BT_STATUS_SUCCESS)
            strlcpy(peer.name, (const char *)p->read_rmt_name.rmt_name, sizeof peer.name);
        strlcpy(s_name, peer.name[0] ? peer.name : "Speaker", sizeof s_name);
        nvs_handle_t h;
        if (s_connected && nvs_open("td", NVS_READWRITE, &h) == ESP_OK) {     /* for recordings with its microphone */
            nvs_set_str(h, "speaker_name", peer.name);
            nvs_commit(h);
            nvs_close(h);
        }
        uint8_t gone[6];
        if (s_connected && known_add(s_bda, KNOWN_SPEAKER, peer.name, gone)) { bt_source_forget(gone); esp_bt_gap_remove_bond_device(gone); }
        if (s_connected) td_post(TD_EVT_SPEAKER_CONNECTED, &peer, sizeof peer);
        if (s_connected) esp_bt_gap_get_remote_services(s_bda);     /* has it a microphone? */
        break;
    }
    case ESP_BT_GAP_RMT_SRVCS_EVT:
        if (p->rmt_srvcs.stat != ESP_BT_STATUS_SUCCESS || !s_connected || memcmp(p->rmt_srvcs.bda, s_bda, 6)) break;
        for (int i = 0; i < p->rmt_srvcs.num_uuids; i++) {
            const esp_bt_uuid_t *u = &p->rmt_srvcs.uuid_list[i];
            if (u->len == ESP_UUID_LEN_16 && u->uuid.uuid16 == HANDS_FREE) { remember_headset(); break; }
        }
        break;
    case ESP_BT_GAP_AUTH_CMPL_EVT:
        if (p->auth_cmpl.stat != ESP_BT_STATUS_SUCCESS) ESP_LOGW(TAG, "pairing failed: %d", p->auth_cmpl.stat);
        break;
    default:
        break;
    }
}

/* ---- public ------------------------------------------------------------------------ */
static void start(void)
{
    s_waits = true;
    bt_avrc_play_enable();                      /* AVRCP before A2DP, as the stack asks */
    esp_a2d_register_callback(a2d_cb);
    if (esp_a2d_source_init() == ESP_OK) s_waits = false;       /* endpoints + reconnect on PROF_STATE_EVT */
    else ESP_LOGI(TAG, "the connection of before is still being ended: it starts after that");
}

esp_err_t bt_source_enable(void)
{
    if (s_enabled) return ESP_OK;
    bt_core_doze(true);
    ESP_RETURN_ON_ERROR(bt_core_init(), TAG, "bt core");
    esp_bt_gap_set_device_name(deck_called());
    esp_bt_gap_register_callback(gap_cb);
    s_enabled = true;
    if (!s_initialised) {
        start();
        s_initialised = true;
    }
    /* A player, not a speaker: Audio/Video major class, "capturing" service. */
    esp_bt_cod_t cod = { .major = ESP_BT_COD_MAJOR_DEV_AV, .minor = 0x0A, .service = ESP_BT_COD_SRVC_CAPTURING | ESP_BT_COD_SRVC_AUDIO };
    esp_bt_gap_set_cod(cod, ESP_BT_SET_COD_ALL);
    /* connectable so a remembered speaker can reconnect to us; not discoverable */
    esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_NON_DISCOVERABLE);
    return ESP_OK;
}

void bt_source_disable(void)
{
    if (!s_enabled) return;
    s_enabled = false;
    s_want_stream = false;
    esp_td_pairing(false, NULL);
    esp_bt_gap_cancel_discovery();
    if (s_connected) esp_a2d_source_disconnect(s_bda);
    esp_bt_gap_set_scan_mode(ESP_BT_NON_CONNECTABLE, ESP_BT_NON_DISCOVERABLE);
    esp_a2d_source_deinit();
    bt_avrc_play_disable();
    s_initialised = false;
    s_connected = false;
    s_trying = 0;
    s_media = MS_IDLE;
}

esp_err_t bt_source_scan(uint8_t seconds)
{
    uint8_t len = (uint8_t)((seconds * 100) / 128);   /* inquiry length in 1.28 s units */
    if (len < 1) len = 1;
    if (len > 0x30) len = 0x30;
    return esp_bt_gap_start_discovery(ESP_BT_INQ_MODE_GENERAL_INQUIRY, len, 0);
}

void bt_source_scan_stop(void) { esp_bt_gap_cancel_discovery(); }

/* a speaker that never answers doesn't block it for ever */
bool bt_source_connecting(void)
{
    const uint32_t t = s_trying;
    if (t && (uint32_t)(esp_timer_get_time() / 1000) - t >= 45000) {       /* it stalled (seen: the chip never answered "encrypt"): hang up, or no later pick is heard */
        ESP_LOGW(TAG, "no answer in 45 s: gave up");
        s_trying = 0;
        esp_td_pairing(false, NULL);
        esp_a2d_source_disconnect(s_bda);
        return false;
    }
    return t && (uint32_t)(esp_timer_get_time() / 1000) - t < 45000;      /* pairing with a new one takes its time: no scan gets in its way (it did after 20 s) */
}

void bt_source_forget(const uint8_t bda[6])
{
    uint8_t last[6];
    nvs_handle_t h;
    if (s_enabled && s_connected && !memcmp(bda, s_bda, 6)) esp_a2d_source_disconnect(s_bda);
    const bool speaker = recall(last) && !memcmp(last, bda, 6), headset = bt_source_headset(last, NULL, 0) && !memcmp(last, bda, 6);
    if ((!speaker && !headset) || nvs_open("td", NVS_READWRITE, &h) != ESP_OK) return;
    if (speaker) { nvs_erase_key(h, "speaker"); nvs_erase_key(h, "speaker_name"); }
    if (headset) { nvs_erase_key(h, "headset"); nvs_erase_key(h, "headset_name"); }
    nvs_commit(h);
    nvs_close(h);
}

esp_err_t bt_source_connect(const uint8_t bda[6], bool picked)
{
    esp_bt_gap_cancel_discovery();
    if (s_connected && !memcmp(bda, s_bda, 6)) return ESP_OK;
    if (s_connected) esp_a2d_source_disconnect(s_bda);
    memcpy(s_bda, bda, 6);
    esp_bd_addr_t a;
    memcpy(a, bda, 6);
    ESP_LOGI(TAG, "connecting to %02x:%02x:%02x:%02x:%02x:%02x", a[0], a[1], a[2], a[3], a[4], a[5]);
    s_trying = (uint32_t)(esp_timer_get_time() / 1000) | 1;
    esp_td_pairing(false, picked ? bda : NULL);
    const esp_err_t e = esp_a2d_source_connect(a);
    if (e != ESP_OK) { s_trying = 0; esp_td_pairing(false, NULL); }
    return e;
}

void bt_source_disconnect(void)
{
    if (s_connected) esp_a2d_source_disconnect(s_bda);
}

bool bt_source_connected(void) { return s_connected; }
uint32_t bt_source_delay_ms(void) { return s_delay_ms; }
const char *bt_source_peer_name(void) { return s_name; }
const bt_src_link_t *bt_source_link(void) { return &s_link; }
const td_codec_info_t *bt_source_codec(void) { return &s_out; }
bool bt_source_speaker_supports_aac(void) { return s_peer_aac || s_link.codec == TD_CODEC_AAC; }
