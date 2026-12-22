#include "bt/bt_sink.h"
#include "bt/bt_core.h"
#include "rec/recorder.h"
#include "bt/bip_xml.h"
#include "esp_a2dp_api.h"
#include "esp_avrc_api.h"
#include "esp_gap_bt_api.h"
#include "esp_heap_caps.h"
#include "esp_check.h"
#include "esp_log.h"
#include <stdlib.h>
#include <string.h>

static const char *TAG = "bt_sink";

#define SEID_SBC 0
#define SEID_AAC 1

static bool            s_enabled, s_initialised;
static td_track_meta_t s_meta;
static td_codec_info_t s_codec;

/* Cover art (AVRCP 1.6 BIP). One OBEX transfer at a time:
 *   linked thumbnail (200x200: the cassette label, and the fallback)
 *   → GetImageProperties → GetImage of the largest JPEG up to HQ_MAX_PX (for the files)
 * Both are cached by image handle so songs from the same album don't re-download,
 * and a result is only used while its handle is still the current song's. */
#define HQ_MAX_PX     1000
#define ART_MAX_BYTES (1024 * 1024)
typedef enum { CA_IDLE, CA_THUMB, CA_PROPS, CA_IMAGE } ca_step_t;
typedef struct { uint8_t handle[8]; uint8_t *jpeg; size_t len; } art_cache_t;

static bool        s_ca_connected;
static ca_step_t   s_ca_step;
static uint8_t     s_cur_handle[8];      /* song playing now ("" = no art) */
static uint8_t     s_req_handle[8];      /* transfer in flight */
static uint8_t     s_no_hq_handle[8];    /* phone offered no bigger JPEG for this one */
static uint8_t    *s_rx;  static size_t s_rx_len, s_rx_cap;  static bool s_rx_overflow;
static art_cache_t s_thumb, s_hq;

static uint8_t s_tl;
static uint8_t next_tl(void) { s_tl = (s_tl + 1) & 0x0F; return s_tl; }

#define MD_MASK (ESP_AVRC_MD_ATTR_TITLE | ESP_AVRC_MD_ATTR_ARTIST | ESP_AVRC_MD_ATTR_ALBUM | \
                 ESP_AVRC_MD_ATTR_TRACK_NUM | ESP_AVRC_MD_ATTR_NUM_TRACKS | ESP_AVRC_MD_ATTR_GENRE | \
                 ESP_AVRC_MD_ATTR_PLAYING_TIME | ESP_AVRC_MD_ATTR_COVER_ART)

/* ---- art fan-out: recorder and UI each get their own copy ------------------- */
static uint8_t *dup(const uint8_t *p, size_t n)
{
    uint8_t *c = heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
    if (c) memcpy(c, p, n);
    return c;
}

static void publish_rec(const art_cache_t *a)
{
    uint8_t *c = dup(a->jpeg, a->len);
    if (c) recorder_push_art(c, a->len);     /* a later (bigger) push replaces this one */
}

static void publish_ui(const art_cache_t *a)
{
    td_cover_art_t ev = { .jpeg = dup(a->jpeg, a->len), .len = a->len, .width = 200, .height = 200, .is_thumbnail = true };
    if (ev.jpeg && td_post(TD_EVT_COVER_ART_READY, &ev, sizeof ev) != ESP_OK) heap_caps_free(ev.jpeg);
}

static void cache_set(art_cache_t *c, const uint8_t *handle, const uint8_t *jpeg, size_t len)
{
    uint8_t *img = dup(jpeg, len);
    if (!img) return;
    heap_caps_free(c->jpeg);
    c->jpeg = img;
    c->len = len;
    memcpy(c->handle, handle, sizeof c->handle);
}

static bool same_handle(const uint8_t *a, const uint8_t *b) { return a[0] && !memcmp(a, b, 7); }

static void forget_art(void)
{
    heap_caps_free(s_thumb.jpeg);
    heap_caps_free(s_hq.jpeg);
    memset(&s_thumb, 0, sizeof s_thumb);
    memset(&s_hq, 0, sizeof s_hq);
    memset(s_cur_handle, 0, sizeof s_cur_handle);
    memset(s_no_hq_handle, 0, sizeof s_no_hq_handle);
    s_ca_step = CA_IDLE;
}

/* ---- stream endpoints --------------------------------------------------------- */
static void register_endpoints(void)
{
    esp_a2d_mcc_t sbc = { .type = ESP_A2D_MCT_SBC };
    sbc.cie.sbc_info.samp_freq    = ESP_A2D_SBC_CIE_SF_44K | ESP_A2D_SBC_CIE_SF_48K;
    sbc.cie.sbc_info.ch_mode      = ESP_A2D_SBC_CIE_CH_MODE_JOINT_STEREO | ESP_A2D_SBC_CIE_CH_MODE_STEREO;
    sbc.cie.sbc_info.block_len    = ESP_A2D_SBC_CIE_BLOCK_LEN_16;
    sbc.cie.sbc_info.num_subbands = ESP_A2D_SBC_CIE_NUM_SUBBANDS_8;
    sbc.cie.sbc_info.alloc_mthd   = ESP_A2D_SBC_CIE_ALLOC_MTHD_LOUDNESS;
    sbc.cie.sbc_info.min_bitpool  = 2;
    sbc.cie.sbc_info.max_bitpool  = 53;
    esp_a2d_sink_register_stream_endpoint(SEID_SBC, &sbc);   /* mandatory */

    /* AAC-LC only: the .m4a writer describes LC, and phones prefer AAC over SBC. */
    esp_a2d_mcc_t aac = { .type = ESP_A2D_MCT_M24 };
    aac.cie.m24_info.obj_type   = ESP_A2D_M24_CIE_OBJ_TYPE_2_AAC_LC | ESP_A2D_M24_CIE_OBJ_TYPE_4_AAC_LC;
    aac.cie.m24_info.samp_freq1 = ESP_A2D_M24_CIE_SF1_44K;
    aac.cie.m24_info.samp_freq2 = ESP_A2D_M24_CIE_SF2_48K;
    aac.cie.m24_info.ch         = ESP_A2D_M24_CIE_CH_2;
    aac.cie.m24_info.vbr        = ESP_A2D_M24_CIE_VBR_SUPPORT;
    aac.cie.m24_info.br1 = 0x7F; aac.cie.m24_info.br2 = 0xFF; aac.cie.m24_info.br3 = 0xFF;  /* no cap */
    esp_a2d_sink_register_stream_endpoint(SEID_AAC, &aac);
}

static void on_codec_cfg(const esp_a2d_mcc_t *mcc)
{
    memset(&s_codec, 0, sizeof s_codec);
    s_codec.bits_per_sample = 16;
    if (mcc->type == ESP_A2D_MCT_SBC) {
        uint8_t sf = mcc->cie.sbc_info.samp_freq;
        s_codec.codec = TD_CODEC_SBC;
        s_codec.sample_rate = (sf & ESP_A2D_SBC_CIE_SF_48K) ? 48000 : (sf & ESP_A2D_SBC_CIE_SF_44K) ? 44100 :
                              (sf & ESP_A2D_SBC_CIE_SF_32K) ? 32000 : 16000;
        s_codec.channels = (mcc->cie.sbc_info.ch_mode & ESP_A2D_SBC_CIE_CH_MODE_MONO) ? 1 : 2;
        s_codec.bitrate_kbps = 328;
    } else if (mcc->type == ESP_A2D_MCT_M24) {
        const esp_a2d_cie_m24_t *m = &mcc->cie.m24_info;
        s_codec.codec = TD_CODEC_AAC;
        s_codec.sample_rate = (m->samp_freq2 & ESP_A2D_M24_CIE_SF2_48K) ? 48000 : 44100;
        s_codec.channels = (m->ch & ESP_A2D_M24_CIE_CH_1) ? 1 : 2;
        s_codec.bitrate_kbps = (((uint32_t)m->br1 << 16) | ((uint32_t)m->br2 << 8) | m->br3) / 1000;
    } else {
        s_codec.codec = TD_CODEC_UNKNOWN;
    }
    ESP_LOGI(TAG, "codec %s %lu Hz, %u ch, %lu kbps", s_codec.codec == TD_CODEC_AAC ? "AAC" : "SBC",
             (unsigned long)s_codec.sample_rate, s_codec.channels, (unsigned long)s_codec.bitrate_kbps);
    recorder_set_input_codec(&s_codec);
    td_post(TD_EVT_SINK_CODEC_CONFIGURED, &s_codec, sizeof s_codec);
}

/* ---- A2DP ------------------------------------------------------------------------ */
static void a2d_cb(esp_a2d_cb_event_t ev, esp_a2d_cb_param_t *p)
{
    switch (ev) {
    case ESP_A2D_CONNECTION_STATE_EVT:
        if (p->conn_stat.state == ESP_A2D_CONNECTION_STATE_CONNECTED) {
            esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_NON_DISCOVERABLE);
            /* SINK_CONNECTED is posted once we know the phone's name. */
            if (esp_bt_gap_read_remote_name(p->conn_stat.remote_bda) != ESP_OK) {
                td_peer_t peer = { 0 };
                memcpy(peer.bda, p->conn_stat.remote_bda, 6);
                recorder_set_source("a phone");
                td_post(TD_EVT_SINK_CONNECTED, &peer, sizeof peer);
            }
        } else if (p->conn_stat.state == ESP_A2D_CONNECTION_STATE_DISCONNECTED) {
            if (s_enabled) esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_GENERAL_DISCOVERABLE);
            td_post(TD_EVT_SINK_DISCONNECTED, NULL, 0);
        }
        break;
    case ESP_A2D_AUDIO_STATE_EVT:
        td_post(p->audio_stat.state == ESP_A2D_AUDIO_STATE_STARTED ? TD_EVT_SINK_STREAM_STARTED
                                                                     : TD_EVT_SINK_STREAM_SUSPENDED, NULL, 0);
        break;
    case ESP_A2D_AUDIO_CFG_EVT:
        on_codec_cfg(&p->audio_cfg.mcc);
        break;
    case ESP_A2D_PROF_STATE_EVT:
        /* init is asynchronous: SEPs can only be registered once it has completed */
        if (p->a2d_prof_stat.init_state == ESP_A2D_INIT_SUCCESS) register_endpoints();
        break;
    default:
        break;
    }
}

/* BTC task: one raw AAC access unit (LATM already stripped by the stack) or one SBC packet. */
static void a2d_data_cb(esp_a2d_conn_hdl_t conn, esp_a2d_audio_buff_t *buf)
{
    (void)conn;
    recorder_push_encoded(buf->data, buf->data_len, buf->number_frame, buf->timestamp);
    esp_a2d_audio_buff_free(buf);
}

static void gap_cb(esp_bt_gap_cb_event_t ev, esp_bt_gap_cb_param_t *p)
{
    if (ev == ESP_BT_GAP_READ_REMOTE_NAME_EVT) {
        td_peer_t peer = { 0 };
        memcpy(peer.bda, p->read_rmt_name.bda, 6);
        if (p->read_rmt_name.stat == ESP_BT_STATUS_SUCCESS)
            snprintf(peer.name, sizeof peer.name, "%s", (const char *)p->read_rmt_name.rmt_name);
        recorder_set_source(peer.name[0] ? peer.name : "a phone");
        ESP_LOGI(TAG, "connected: %s", peer.name[0] ? peer.name : "(unnamed phone)");
        td_post(TD_EVT_SINK_CONNECTED, &peer, sizeof peer);
    }
}

/* ---- AVRCP controller: metadata, track changes, cover art ------------------------ */
static void copy_attr(char *dst, size_t cap, const uint8_t *src, int len)
{
    size_t n = (len > 0 && (size_t)len < cap - 1) ? (size_t)len : (len > 0 ? cap - 1 : 0);
    if (src && n) memcpy(dst, src, n);
    dst[n] = 0;
}

static uint32_t attr_u32(const uint8_t *t, int n)
{
    char b[16];
    copy_attr(b, sizeof b, t, n);
    return (uint32_t)strtoul(b, NULL, 10);
}

static void request_metadata(void) { esp_avrc_ct_send_metadata_cmd(next_tl(), MD_MASK); }

/* Starts the next transfer the current song still needs, if the channel is free. */
static void ca_next(void)
{
    if (!s_ca_connected || s_ca_step != CA_IDLE || !s_cur_handle[0]) return;
    memcpy(s_req_handle, s_cur_handle, sizeof s_req_handle);
    s_rx_len = 0;
    s_rx_overflow = false;
    if (!same_handle(s_thumb.handle, s_cur_handle)) {
        if (esp_avrc_ct_cover_art_get_linked_thumbnail(s_req_handle) == ESP_OK) s_ca_step = CA_THUMB;
    } else if (!same_handle(s_hq.handle, s_cur_handle) && !same_handle(s_no_hq_handle, s_cur_handle)) {
        if (esp_avrc_ct_cover_art_get_image_properties(s_req_handle) == ESP_OK) s_ca_step = CA_PROPS;
    }
}

static void on_image_handle(const uint8_t *t, int n)
{
    if (n != 7) { memset(s_cur_handle, 0, sizeof s_cur_handle); return; }   /* no art for this song */
    copy_attr((char *)s_cur_handle, sizeof s_cur_handle, t, n);
    /* Already have it (same album as the last song)? Hand it out again: thumbnail first, then HQ. */
    if (same_handle(s_thumb.handle, s_cur_handle)) { publish_ui(&s_thumb); publish_rec(&s_thumb); }
    if (same_handle(s_hq.handle, s_cur_handle)) publish_rec(&s_hq);
    ca_next();
}

static void on_transfer_done(bool ok)
{
    ca_step_t step = s_ca_step;
    s_ca_step = CA_IDLE;
    bool current = same_handle(s_req_handle, s_cur_handle);

    if (step == CA_THUMB && ok) {
        cache_set(&s_thumb, s_req_handle, s_rx, s_rx_len);
        ESP_LOGI(TAG, "cover thumbnail %u bytes", (unsigned)s_rx_len);
        if (current) { publish_ui(&s_thumb); publish_rec(&s_thumb); }
    } else if (step == CA_PROPS) {
        uint32_t w = 0, h = 0;
        char desc[128];
        size_t dl;
        if (ok && bip_pick_jpeg((const char *)s_rx, s_rx_len, HQ_MAX_PX, &w, &h) && w > 200 &&
            (dl = bip_descriptor(desc, sizeof desc, w, h)) && current) {
            ESP_LOGI(TAG, "fetching %ux%u cover", (unsigned)w, (unsigned)h);
            s_rx_len = 0;
            s_rx_overflow = false;
            if (esp_avrc_ct_cover_art_get_image(s_req_handle, (uint8_t *)desc, (uint16_t)dl) == ESP_OK) {
                s_ca_step = CA_IMAGE;
                return;
            }
        }
        if (current) memcpy(s_no_hq_handle, s_req_handle, sizeof s_no_hq_handle);
    } else if (step == CA_IMAGE) {
        if (ok) {
            cache_set(&s_hq, s_req_handle, s_rx, s_rx_len);
            ESP_LOGI(TAG, "cover art %u bytes", (unsigned)s_rx_len);
            if (current) publish_rec(&s_hq);
        } else {
            memcpy(s_no_hq_handle, s_req_handle, sizeof s_no_hq_handle);
        }
    }
    ca_next();
}

static void on_art_data(const esp_avrc_ct_cb_param_t *p)
{
    if (s_ca_step == CA_IDLE) return;
    if (p->cover_art_data.status != ESP_BT_STATUS_SUCCESS) { on_transfer_done(false); return; }
    size_t need = s_rx_len + p->cover_art_data.data_len;
    if (need > ART_MAX_BYTES) s_rx_overflow = true;
    if (!s_rx_overflow && need > s_rx_cap) {
        size_t cap = need < 16384 ? 16384 : need * 2;
        if (cap > ART_MAX_BYTES) cap = ART_MAX_BYTES;
        uint8_t *nb = heap_caps_realloc(s_rx, cap, MALLOC_CAP_SPIRAM);
        if (nb) { s_rx = nb; s_rx_cap = cap; } else s_rx_overflow = true;
    }
    if (!s_rx_overflow) {
        memcpy(s_rx + s_rx_len, p->cover_art_data.p_data, p->cover_art_data.data_len);   /* only valid now */
        s_rx_len = need;
    }
    if (p->cover_art_data.final) on_transfer_done(!s_rx_overflow && s_rx_len > 0);
}

static void avrc_ct_cb(esp_avrc_ct_cb_event_t ev, esp_avrc_ct_cb_param_t *p)
{
    switch (ev) {
    case ESP_AVRC_CT_CONNECTION_STATE_EVT:
        if (p->conn_stat.connected) {
            memset(&s_meta, 0, sizeof s_meta);
            esp_avrc_ct_send_register_notification_cmd(next_tl(), ESP_AVRC_RN_TRACK_CHANGE, 0);
            esp_avrc_ct_send_register_notification_cmd(next_tl(), ESP_AVRC_RN_PLAY_POS_CHANGED, 1);
            request_metadata();
        } else {
            s_ca_connected = false;
            forget_art();
        }
        break;

    case ESP_AVRC_CT_REMOTE_FEATURES_EVT:
        if (p->rmt_feats.tg_feat_flag & ESP_AVRC_FEAT_FLAG_TG_COVER_ART) {
            ESP_LOGI(TAG, "phone offers cover art");
            esp_avrc_ct_cover_art_connect(ESP_AVRC_CA_MTU_MAX);
        }
        break;

    case ESP_AVRC_CT_COVER_ART_STATE_EVT:
        s_ca_connected = p->cover_art_state.state == ESP_AVRC_COVER_ART_CONNECTED;
        s_ca_step = CA_IDLE;
        if (s_ca_connected) request_metadata();   /* image handles are only sent once connected */
        break;

    case ESP_AVRC_CT_METADATA_RSP_EVT: {
        const uint8_t *t = p->meta_rsp.attr_text;
        int n = p->meta_rsp.attr_length;
        switch (p->meta_rsp.attr_id) {
        case ESP_AVRC_MD_ATTR_TITLE:        copy_attr(s_meta.title, sizeof s_meta.title, t, n); break;
        case ESP_AVRC_MD_ATTR_ARTIST:       copy_attr(s_meta.artist, sizeof s_meta.artist, t, n); break;
        case ESP_AVRC_MD_ATTR_ALBUM:        copy_attr(s_meta.album, sizeof s_meta.album, t, n); break;
        case ESP_AVRC_MD_ATTR_GENRE:        copy_attr(s_meta.genre, sizeof s_meta.genre, t, n); break;
        case ESP_AVRC_MD_ATTR_TRACK_NUM:    s_meta.track_no = (uint16_t)attr_u32(t, n); break;
        case ESP_AVRC_MD_ATTR_NUM_TRACKS:   s_meta.track_total = (uint16_t)attr_u32(t, n); break;
        case ESP_AVRC_MD_ATTR_PLAYING_TIME: s_meta.duration_ms = attr_u32(t, n); break;
        case ESP_AVRC_MD_ATTR_COVER_ART:    on_image_handle(t, n); return;
        default: return;
        }
        recorder_push_meta(&s_meta);
        td_post(TD_EVT_TRACK_CHANGED, &s_meta, sizeof s_meta);
        break;
    }

    case ESP_AVRC_CT_CHANGE_NOTIFY_EVT:
        if (p->change_ntf.event_id == ESP_AVRC_RN_TRACK_CHANGE) {
            /* Order matters: boundary first, so the new tags go to the new file. */
            recorder_mark_track_boundary();
            memset(&s_meta, 0, sizeof s_meta);
            memset(s_cur_handle, 0, sizeof s_cur_handle);   /* late art for the old song is not used */
            s_meta.position_known_from_start = true;
            recorder_note_position(0);
            request_metadata();
            esp_avrc_ct_send_register_notification_cmd(next_tl(), ESP_AVRC_RN_TRACK_CHANGE, 0);
        } else if (p->change_ntf.event_id == ESP_AVRC_RN_PLAY_POS_CHANGED) {
            uint32_t ms = p->change_ntf.event_parameter.play_pos;
            recorder_note_position(ms);
            td_post(TD_EVT_PLAY_POSITION, &ms, sizeof ms);
            esp_avrc_ct_send_register_notification_cmd(next_tl(), ESP_AVRC_RN_PLAY_POS_CHANGED, 1);
        }
        break;

    case ESP_AVRC_CT_COVER_ART_DATA_EVT:
        on_art_data(p);    /* p_data is only valid during this callback */
        break;

    default:
        break;
    }
}

/* ---- public ------------------------------------------------------------------------ */
esp_err_t bt_sink_enable(const char *name, rec_mode_t mode)
{
    (void)mode;
    if (s_enabled) return ESP_OK;
    ESP_RETURN_ON_ERROR(bt_core_init(), TAG, "bt core");
    esp_bt_gap_set_device_name(name);
    esp_bt_gap_register_callback(gap_cb);

    if (!s_initialised) {
        esp_avrc_ct_register_callback(avrc_ct_cb);
        esp_avrc_ct_init();
        esp_a2d_register_callback(a2d_cb);
        esp_a2d_sink_register_audio_data_callback(a2d_data_cb);
        esp_a2d_sink_init();          /* endpoints are registered on ESP_A2D_PROF_STATE_EVT */
        s_initialised = true;
    }

    /* Audio/Video major class, "HiFi audio device": phones show a speaker icon. */
    esp_bt_cod_t cod = { .major = ESP_BT_COD_MAJOR_DEV_AV, .minor = 0x0A,
                         .service = ESP_BT_COD_SRVC_RENDERING | ESP_BT_COD_SRVC_AUDIO };
    esp_bt_gap_set_cod(cod, ESP_BT_SET_COD_ALL);
    esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_GENERAL_DISCOVERABLE);
    s_enabled = true;
    td_post(TD_EVT_SINK_DISCOVERABLE, NULL, 0);
    ESP_LOGI(TAG, "\"%s\" is discoverable", name);
    return ESP_OK;
}

void bt_sink_disable(void)
{
    if (!s_enabled) return;
    s_enabled = false;
    esp_bt_gap_set_scan_mode(ESP_BT_NON_CONNECTABLE, ESP_BT_NON_DISCOVERABLE);
    if (s_ca_connected) esp_avrc_ct_cover_art_disconnect();
    esp_a2d_sink_deinit();
    esp_avrc_ct_deinit();
    s_initialised = false;
    s_ca_connected = false;
    forget_art();
}

void bt_sink_refresh_metadata(void) { request_metadata(); }

static void passthrough(uint8_t key)
{
    esp_avrc_ct_send_passthrough_cmd(next_tl(), key, ESP_AVRC_PT_CMD_STATE_PRESSED);
    esp_avrc_ct_send_passthrough_cmd(next_tl(), key, ESP_AVRC_PT_CMD_STATE_RELEASED);
}
void bt_sink_remote_play_pause(void) { passthrough(ESP_AVRC_PT_CMD_PLAY); }
void bt_sink_remote_next(void)       { passthrough(ESP_AVRC_PT_CMD_FORWARD); }
void bt_sink_remote_prev(void)       { passthrough(ESP_AVRC_PT_CMD_BACKWARD); }
