#include "app/psram.h"
#include "bt/bt_sink.h"
#include "bt/bt_core.h"
#include "bt/bt_known.h"
#include "esp_td_pairing.h"
#include "esp_coexist.h"
#include "app/app_state.h"
#include "bt/bt_source.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "rec/recorder.h"
#include "bt/bip_xml.h"
#include "esp_a2dp_api.h"
#include "esp_avrc_api.h"
#include "esp_gap_bt_api.h"
#include "esp_heap_caps.h"
#include "esp_check.h"
#include "esp_log.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "bt_sink";

#define SEID_SBC 0
#define SEID_AAC 1

/* The app task switches it on and off and answers, the Bluetooth task brings the events, a timer closes the window:
 * s_lock keeps them apart. The sound doesn't take it; it only asks s_ok. Events can still come after the end. */
static SemaphoreHandle_t s_lock;
static bool            s_enabled, s_connected;
static _Atomic bool    s_streams, s_aac;
static _Atomic bool    s_pairing;
static _Atomic bool    s_heard;          /* since the phone's sound channel is open there has been sound in it. An iPad opens it as it connects, and sends silence */
static bool            s_plays;          /* it says it plays */
static _Atomic bool    s_rests;          /* there was sound, and now it says that it doesn't play */
static _Atomic int64_t s_rest_at;        /* since when, us */
static int64_t         s_since;          /* the phone is connected since then */
static _Atomic uint8_t s_phone_vol = 0x7f;       /* what the phone's volume slider shows */
static _Atomic bool    s_vol_asked;              /* it wants to hear of the next change: of one, then it asks again */
static _Atomic bool    s_waits;           /* for the stack to be rid of what A2DP did before: only then does it start again */
static _Atomic bool    s_ok;             /* the phone that is connected is allowed */
static td_peer_t       s_peer;
static esp_timer_handle_t s_window;
static td_track_meta_t s_meta IN_PSRAM, s_told IN_PSRAM;   /* s_told: what the others have of it */
static td_codec_info_t s_codec;
static bool            s_have_codec;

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
static uint8_t     s_no_thumb_handle[8]; /* the phone has none for this one */
static uint8_t     s_no_hq_handle[8];    /* phone offered no bigger JPEG for this one */
static uint8_t    *s_rx;  static size_t s_rx_len, s_rx_cap;  static bool s_rx_overflow;
static art_cache_t s_thumb, s_hq;

static uint8_t s_tl;
static uint8_t next_tl(void) { s_tl = (s_tl + 1) & 0x0F; return s_tl; }

#define MD_MASK (ESP_AVRC_MD_ATTR_TITLE | ESP_AVRC_MD_ATTR_ARTIST | ESP_AVRC_MD_ATTR_ALBUM | \
                 ESP_AVRC_MD_ATTR_TRACK_NUM | ESP_AVRC_MD_ATTR_NUM_TRACKS | ESP_AVRC_MD_ATTR_GENRE | \
                 ESP_AVRC_MD_ATTR_PLAYING_TIME | ESP_AVRC_MD_ATTR_COVER_ART)

/* ---- art fan-out: recorder and UI each get their own copy ------------------- */
static uint8_t *copy_of(const uint8_t *p, size_t n)
{
    uint8_t *c = heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
    if (c) memcpy(c, p, n);
    return c;
}

static void publish_rec(const art_cache_t *a)
{
    uint8_t *c = copy_of(a->jpeg, a->len);
    if (c) recorder_push_art(c, a->len);     /* a later (bigger) push replaces this one */
}

static void publish_ui(const art_cache_t *a)
{
    td_cover_art_t ev = { .jpeg = copy_of(a->jpeg, a->len), .len = a->len, .width = 200, .height = 200, .is_thumbnail = true };
    if (ev.jpeg && td_post(TD_EVT_COVER_ART_READY, &ev, sizeof ev) != ESP_OK) heap_caps_free(ev.jpeg);
}

static void cache_set(art_cache_t *c, const uint8_t *handle, const uint8_t *jpeg, size_t len)
{
    uint8_t *img = copy_of(jpeg, len);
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
    memset(s_no_thumb_handle, 0, sizeof s_no_thumb_handle);
    s_ca_step = CA_IDLE;
}

/* ---- stream endpoints --------------------------------------------------------- */
static void register_endpoints(void)
{
    esp_a2d_mcc_t sbc = { .type = ESP_A2D_MCT_SBC };
    sbc.cie.sbc_info.samp_freq    = ESP_A2D_SBC_CIE_SF_44K | ESP_A2D_SBC_CIE_SF_48K;
    /* Everything the standard makes a receiver take, not only what phones use: this stack refuses an endpoint
     * that says less ("A2DP capability check failed"), and a deck with no endpoint is "not supported" to a phone. */
    sbc.cie.sbc_info.ch_mode      = ESP_A2D_SBC_CIE_CH_MODE_MONO | ESP_A2D_SBC_CIE_CH_MODE_DUAL_CHANNEL |
                                    ESP_A2D_SBC_CIE_CH_MODE_STEREO | ESP_A2D_SBC_CIE_CH_MODE_JOINT_STEREO;
    sbc.cie.sbc_info.block_len    = ESP_A2D_SBC_CIE_BLOCK_LEN_4 | ESP_A2D_SBC_CIE_BLOCK_LEN_8 |
                                    ESP_A2D_SBC_CIE_BLOCK_LEN_12 | ESP_A2D_SBC_CIE_BLOCK_LEN_16;
    sbc.cie.sbc_info.num_subbands = ESP_A2D_SBC_CIE_NUM_SUBBANDS_4 | ESP_A2D_SBC_CIE_NUM_SUBBANDS_8;
    sbc.cie.sbc_info.alloc_mthd   = ESP_A2D_SBC_CIE_ALLOC_MTHD_SNR | ESP_A2D_SBC_CIE_ALLOC_MTHD_LOUDNESS;
    sbc.cie.sbc_info.min_bitpool  = 2;
    sbc.cie.sbc_info.max_bitpool  = 53;
    esp_a2d_sink_register_stream_endpoint(SEID_SBC, &sbc);   /* mandatory */

    /* AAC-LC only: the .m4a writer describes LC, and phones prefer AAC over SBC. */
    esp_a2d_mcc_t aac = { .type = ESP_A2D_MCT_M24 };
    aac.cie.m24_info.obj_type   = ESP_A2D_M24_CIE_OBJ_TYPE_2_AAC_LC | ESP_A2D_M24_CIE_OBJ_TYPE_4_AAC_LC;
    aac.cie.m24_info.samp_freq1 = ESP_A2D_M24_CIE_SF1_44K;
    aac.cie.m24_info.samp_freq2 = ESP_A2D_M24_CIE_SF2_48K;
    aac.cie.m24_info.ch         = ESP_A2D_M24_CIE_CH_1 | ESP_A2D_M24_CIE_CH_2;
    aac.cie.m24_info.vbr        = ESP_A2D_M24_CIE_VBR_SUPPORT;
    aac.cie.m24_info.br1 = 0x7F; aac.cie.m24_info.br2 = 0xFF; aac.cie.m24_info.br3 = 0xFF;  /* no cap */
    esp_a2d_sink_register_stream_endpoint(SEID_AAC, &aac);
}

static void tell_codec(void)
{
    recorder_set_input_codec(&s_codec);
    td_post(TD_EVT_SINK_CODEC_CONFIGURED, &s_codec, sizeof s_codec);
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
    s_have_codec = true;
    s_aac = s_codec.codec == TD_CODEC_AAC;
    if (s_ok) tell_codec();
}

/* ---- who may connect ----------------------------------------------------------- */
static void request_metadata(void);

/* open: phones see the deck and a new one can pair. Else those that are paired can still connect. */
static void window(bool open)
{
    esp_td_pairing(open, NULL);
    esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, open ? ESP_BT_GENERAL_DISCOVERABLE : ESP_BT_NON_DISCOVERABLE);
    esp_timer_stop(s_window);
    if (open) esp_timer_start_once(s_window, BT_PAIR_S * 1000000ull);
    if (open != s_pairing) { s_pairing = open; td_post(TD_EVT_SINK_PAIRING, &open, sizeof open); }
}

static void turn_away(uint8_t bda[6])
{
    esp_a2d_sink_disconnect(bda);
    esp_bt_gap_remove_bond_device(bda);
}

/* The tape starts with the music, not when the sound channel opens: when the phone says that it plays, or at the first piece of AAC that
 * isn't silence (that takes some 35 bytes, music 700). SBC is as long in either case, and counts at once */
#define SILENT 120
#define REST_US 2000000
static void heard(void) { if (s_ok && s_streams && (!s_heard || s_rests)) { s_heard = true; s_rests = false; td_post(TD_EVT_SINK_STREAM_STARTED, NULL, 0); } }
/* Paused on the phone, which goes on sending silence for a while, or for good: the end of the song is still coming, so it is over only when the phone says so */
static void rests(void) { if (s_ok && s_heard && !s_rests) { s_rest_at = esp_timer_get_time(); s_rests = true; td_post(TD_EVT_SINK_STREAM_SUSPENDED, NULL, 0); } }

/* the phone is one of ours: everything about it that was held back */
static void welcome(void)
{
    uint8_t gone[6];
    if (known_add(s_peer.bda, KNOWN_PHONE, s_peer.name, gone)) esp_bt_gap_remove_bond_device(gone);
    recorder_set_source(s_peer.name[0] ? s_peer.name : "a phone");
    s_ok = true;
    td_post(TD_EVT_SINK_CONNECTED, &s_peer, sizeof s_peer);
    if (s_have_codec) tell_codec();
    request_metadata();
    if (s_plays) heard();
}

/* The deck calls a phone it knows, as a car radio does: nobody has to pick the deck on the phone. It is the one
 * that was here last. If it isn't there it doesn't answer, and the deck goes on waiting. Lock held. */
static uint8_t s_calls[6];               /* the phone that is being called */
static bool    s_calling, s_new_only;    /* a new phone is wanted: the one that was called meanwhile isn't, nor the one that has to go first */
static void call(void)
{
    static known_t all[KNOWN_MAX] IN_PSRAM;
    const int n = known_list(all);
    int i = 0;
    while (i < n && all[i].kind != KNOWN_PHONE) i++;
    if (i >= n) return;
    memcpy(s_calls, all[i].bda, 6);
    ESP_LOGI(TAG, "calling the phone %02x:%02x:..:%02x", s_calls[0], s_calls[1], s_calls[5]);
    s_calling = esp_a2d_sink_connect(s_calls) == ESP_OK;
}

/* lost: nobody hung up, the link broke. The deck calls, unless it breaks again and again */
#define HELD_US 60000000
static void on_connection(esp_a2d_connection_state_t state, uint8_t bda[6], bool lost)
{
    if (state == ESP_A2D_CONNECTION_STATE_CONNECTED) {
        const bool known = known_is(bda, KNOWN_PHONE), called = s_calling && !memcmp(bda, s_calls, 6);
        if (called) s_calling = false;
        if (called && s_new_only && !s_connected) { ESP_LOGI(TAG, "it answers, but a new phone is wanted"); esp_a2d_sink_disconnect(bda); return; }
        if (s_connected || (!known && !s_pairing)) { ESP_LOGW(TAG, "turned away: %s", s_connected ? "one at a time" : "not a phone we know"); if (known) esp_a2d_sink_disconnect(bda); else turn_away(bda); return; }
        s_connected = true;
        s_since = esp_timer_get_time();
        s_new_only = false;
        memset(&s_peer, 0, sizeof s_peer);
        memcpy(s_peer.bda, bda, 6);
        window(false);
        /* it goes on once we know its name */
        if (esp_bt_gap_read_remote_name(bda) != ESP_OK) {
            if (known) welcome(); else td_post(TD_EVT_SINK_ASK, &s_peer, sizeof s_peer);
        }
    } else if (state == ESP_A2D_CONNECTION_STATE_DISCONNECTED) {
        if (s_calling && !memcmp(bda, s_calls, 6)) s_calling = false;     /* it doesn't answer */
        if (!s_connected || memcmp(bda, s_peer.bda, 6)) return;           /* one we turned away */
        s_connected = s_streams = s_have_codec = s_heard = s_rests = s_plays = s_vol_asked = false;
        s_ok = false;
        td_post(TD_EVT_SINK_DISCONNECTED, NULL, 0);
        if (s_new_only) window(true);                                     /* it was hung up on for a new one */
        else if (lost && known_is(bda, KNOWN_PHONE)) {
            const int64_t held = esp_timer_get_time() - s_since;
            ESP_LOGW(TAG, "the link to the phone broke after %d s", (int)(held / 1000000));
            if (held > HELD_US) call();                                   /* the last one: that is it */
        }
    }
}

/* ---- A2DP ------------------------------------------------------------------------ */
static void a2d_event(esp_a2d_cb_event_t ev, esp_a2d_cb_param_t *p)
{
    switch (ev) {
    case ESP_A2D_CONNECTION_STATE_EVT:
        on_connection(p->conn_stat.state, p->conn_stat.remote_bda, p->conn_stat.disc_rsn == ESP_A2D_DISC_RSN_ABNORMAL);
        break;
    case ESP_A2D_AUDIO_STATE_EVT:
        s_streams = p->audio_stat.state == ESP_A2D_AUDIO_STATE_STARTED;
        if (!s_streams) { s_heard = false; if (s_ok) td_post(TD_EVT_SINK_STREAM_SUSPENDED, NULL, 0); }
        else if (s_plays) heard();
        break;
    case ESP_A2D_AUDIO_CFG_EVT:
        on_codec_cfg(&p->audio_cfg.mcc);
        break;
    case ESP_A2D_PROF_STATE_EVT:
        /* init is asynchronous: SEPs can only be registered once it has completed */
        if (p->a2d_prof_stat.init_state == ESP_A2D_INIT_SUCCESS) { register_endpoints(); if (!s_connected && !s_new_only) call(); }
        break;
    default:
        break;
    }
}

static void start(void);
static void a2d_cb(esp_a2d_cb_event_t ev, esp_a2d_cb_param_t *p)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const bool gone = ev == ESP_A2D_PROF_STATE_EVT && p->a2d_prof_stat.init_state == ESP_A2D_DEINIT_SUCCESS;
    const bool again = gone && s_enabled && s_waits;
    if (ev == ESP_A2D_PROF_STATE_EVT && p->a2d_prof_stat.init_state == ESP_A2D_INIT_SUCCESS) s_waits = false;
    if (s_enabled && !s_waits) a2d_event(ev, p);             /* what comes while it waits is about the time before */
    xSemaphoreGive(s_lock);
    if (again) start();
}

/* BTC task: one raw AAC access unit (LATM already stripped by the stack) or one SBC packet. */
static void a2d_data_cb(esp_a2d_conn_hdl_t conn, esp_a2d_audio_buff_t *buf)
{
    (void)conn;
    if (!s_heard && (s_aac ? buf->data_len > SILENT : !s_rests)) heard();
    /* paused: a phone may go on sending silence for hours, and that isn't part of the song. What still comes of the song's end is; where
     * silence can't be told from music (SBC), that is taken to be over after a moment */
    const bool nothing = s_rests && (s_aac ? buf->data_len <= SILENT : esp_timer_get_time() - s_rest_at > REST_US);
    if (s_ok && !nothing) recorder_push_encoded(buf->data, buf->data_len, buf->number_frame, buf->timestamp);
    esp_a2d_audio_buff_free(buf);
}

static void gap_cb(esp_bt_gap_cb_event_t ev, esp_bt_gap_cb_param_t *p)
{
    if (ev != ESP_BT_GAP_READ_REMOTE_NAME_EVT) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_enabled && s_connected && !s_ok && !memcmp(p->read_rmt_name.bda, s_peer.bda, 6)) {
        if (p->read_rmt_name.stat == ESP_BT_STATUS_SUCCESS)
            snprintf(s_peer.name, sizeof s_peer.name, "%s", (const char *)p->read_rmt_name.rmt_name);
        for (char *c = s_peer.name; *c; c++) if ((unsigned char)*c < ' ') *c = ' ';
        ESP_LOGI(TAG, "connected: %s", s_peer.name[0] ? s_peer.name : "(unnamed phone)");
        if (known_is(s_peer.bda, KNOWN_PHONE)) welcome();
        else td_post(TD_EVT_SINK_ASK, &s_peer, sizeof s_peer);
    }
    xSemaphoreGive(s_lock);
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

static void request_metadata(void) { memset(&s_told, 0, sizeof s_told); esp_avrc_ct_send_metadata_cmd(next_tl(), MD_MASK); }

/* Starts the next transfer the current song still needs, if the channel is free. */
static void ca_next(void)
{
    if (!s_ca_connected || s_ca_step != CA_IDLE || !s_cur_handle[0]) return;
    memcpy(s_req_handle, s_cur_handle, sizeof s_req_handle);
    s_rx_len = 0;
    s_rx_overflow = false;
    if (!same_handle(s_thumb.handle, s_cur_handle) && !same_handle(s_no_thumb_handle, s_cur_handle)) {
        if (esp_avrc_ct_cover_art_get_linked_thumbnail(s_req_handle) == ESP_OK) s_ca_step = CA_THUMB;
    } else if (!same_handle(s_hq.handle, s_cur_handle) && !same_handle(s_no_hq_handle, s_cur_handle)) {
        if (esp_avrc_ct_cover_art_get_image_properties(s_req_handle) == ESP_OK) s_ca_step = CA_PROPS;
    }
}

static void on_image_handle(const uint8_t *t, int n)
{
    if (n != 7) { memset(s_cur_handle, 0, sizeof s_cur_handle); return; }   /* no art for this song */
    if (same_handle(t, s_cur_handle)) { ca_next(); return; }                /* nothing new */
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
    } else if (step == CA_THUMB) {
        memcpy(s_no_thumb_handle, s_req_handle, sizeof s_no_thumb_handle);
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

static void avrc_event(esp_avrc_ct_cb_event_t ev, esp_avrc_ct_cb_param_t *p)
{
    switch (ev) {
    case ESP_AVRC_CT_CONNECTION_STATE_EVT:
        if (p->conn_stat.connected) {
            memset(&s_meta, 0, sizeof s_meta);
            memset(&s_told, 0, sizeof s_told);
            esp_avrc_ct_send_register_notification_cmd(next_tl(), ESP_AVRC_RN_TRACK_CHANGE, 0);
            esp_avrc_ct_send_register_notification_cmd(next_tl(), ESP_AVRC_RN_PLAY_POS_CHANGED, 1);
            esp_avrc_ct_send_register_notification_cmd(next_tl(), ESP_AVRC_RN_PLAY_STATUS_CHANGE, 0);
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
        if (!s_ok) break;                          /* asked for again once it is allowed */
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
        if (!memcmp(&s_meta, &s_told, sizeof s_meta)) break;
        s_told = s_meta;
        recorder_push_meta(&s_meta);
        td_post(TD_EVT_TRACK_CHANGED, &s_meta, sizeof s_meta);
        break;
    }

    case ESP_AVRC_CT_CHANGE_NOTIFY_EVT:
        if (p->change_ntf.event_id == ESP_AVRC_RN_TRACK_CHANGE) {
            /* Order matters: boundary first, so the new tags go to the new file. */
            if (s_ok) recorder_mark_track_boundary();
            memset(&s_meta, 0, sizeof s_meta);
            memset(s_cur_handle, 0, sizeof s_cur_handle);   /* late art for the old song is not used */
            s_meta.position_known_from_start = true;
            if (s_ok) recorder_note_position(0);
            request_metadata();
            esp_avrc_ct_send_register_notification_cmd(next_tl(), ESP_AVRC_RN_TRACK_CHANGE, 0);
        } else if (p->change_ntf.event_id == ESP_AVRC_RN_PLAY_STATUS_CHANGE) {
            s_plays = p->change_ntf.event_parameter.playback == ESP_AVRC_PLAYBACK_PLAYING;
            ESP_LOGI(TAG, "the phone says it %s", s_plays ? "plays" : "doesn't play");
            if (s_plays) heard(); else rests();
            esp_avrc_ct_send_register_notification_cmd(next_tl(), ESP_AVRC_RN_PLAY_STATUS_CHANGE, 0);
        } else if (p->change_ntf.event_id == ESP_AVRC_RN_PLAY_POS_CHANGED) {
            uint32_t ms = p->change_ntf.event_parameter.play_pos;
            if (s_ok) { recorder_note_position(ms); td_post(TD_EVT_PLAY_POSITION, &ms, sizeof ms); }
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

static void avrc_ct_cb(esp_avrc_ct_cb_event_t ev, esp_avrc_ct_cb_param_t *p)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_enabled) avrc_event(ev, p);
    xSemaphoreGive(s_lock);
}

/* ---- public ------------------------------------------------------------------------ */
static void on_window_end(void *arg) { (void)arg; bt_sink_pair(false); }

/* A volume control for the phone: its keys set how loud the deck's speaker plays along. A phone that finds none turns the
 * sound down itself, in the numbers it sends, and that is what gets on the tape: quiet, and coarser. Offered one, it sends
 * the sound at full level and tells the deck how loud it would like it. */
void bt_sink_volume(uint8_t v)
{
    if (v == s_phone_vol || !atomic_exchange(&s_vol_asked, false)) return;          /* not asked: it is told when it asks */
    s_phone_vol = v;
    esp_avrc_rn_param_t p = { .volume = v };
    esp_avrc_tg_send_rn_rsp(ESP_AVRC_RN_VOLUME_CHANGE, ESP_AVRC_RN_RSP_CHANGED, &p);
}

static void avrc_tg_cb(esp_avrc_tg_cb_event_t ev, esp_avrc_tg_cb_param_t *p)
{
    if (ev == ESP_AVRC_TG_SET_ABSOLUTE_VOLUME_CMD_EVT) {
        const uint8_t v = s_phone_vol = p->set_abs_vol.volume;
        ESP_LOGI(TAG, "the phone asks for volume %u of 127", (unsigned)v);
        if (s_ok) td_post(TD_EVT_SINK_VOLUME, &v, sizeof v);       /* of the speaker that plays along */
    } else if (ev == ESP_AVRC_TG_REGISTER_NOTIFICATION_EVT && p->reg_ntf.event_id == ESP_AVRC_RN_VOLUME_CHANGE) {
        const int here = app_volume();            /* -1: no speaker plays along */
        if (here >= 0) s_phone_vol = (uint8_t)here;
        esp_avrc_rn_param_t v = { .volume = s_phone_vol };
        esp_avrc_tg_send_rn_rsp(ESP_AVRC_RN_VOLUME_CHANGE, ESP_AVRC_RN_RSP_INTERIM, &v);
        s_vol_asked = true;
        const int now = app_volume();             /* the slider moved in the meantime */
        if (now >= 0) bt_sink_volume((uint8_t)now);
    }
}

/* AVRCP before A2DP, as the stack asks. While a phone or a speaker of a moment ago is still being hung up on, the stack takes neither:
 * once it says that it is done all of it is asked for again (a2d_cb) */
static void start(void)
{
    s_waits = true;
    esp_avrc_ct_register_callback(avrc_ct_cb);
    esp_avrc_ct_init();
    esp_avrc_tg_register_callback(avrc_tg_cb);
    if (esp_avrc_tg_init() == ESP_OK) {
        esp_avrc_rn_evt_cap_mask_t evs = { 0 };
        esp_avrc_rn_evt_bit_mask_operation(ESP_AVRC_BIT_MASK_OP_SET, &evs, ESP_AVRC_RN_VOLUME_CHANGE);
        esp_avrc_tg_set_rn_evt_cap(&evs);
    } else ESP_LOGW(TAG, "no volume control is offered to the phone: it turns the sound down itself");
    esp_a2d_register_callback(a2d_cb);
    esp_a2d_sink_register_audio_data_callback(a2d_data_cb);
    if (esp_a2d_sink_init() == ESP_OK) s_waits = false;      /* endpoints are registered on ESP_A2D_PROF_STATE_EVT */
    else ESP_LOGI(TAG, "the connection of before is still being ended: it starts after that");
}

esp_err_t bt_sink_enable(const char *name)
{
    if (s_enabled) return ESP_OK;
    if (!s_lock && !(s_lock = xSemaphoreCreateMutex())) return ESP_ERR_NO_MEM;
    if (!s_window) {
        const esp_timer_create_args_t t = { .callback = on_window_end, .name = "bt_pair" };
        ESP_RETURN_ON_ERROR(esp_timer_create(&t, &s_window), TAG, "timer");
    }
    ESP_RETURN_ON_ERROR(bt_core_init(), TAG, "bt core");
    esp_bt_gap_set_device_name(name);
    esp_bt_gap_register_callback(gap_cb);
    {                                 /* the speaker the deck plays to calls it too, as it would a phone: not while phones are let in */
        uint8_t spk[6];
        const bool has = bt_source_last(spk);
        esp_td_refuse(has ? spk : NULL);
        if (has) ESP_LOGI(TAG, "calls from the speaker aren't taken meanwhile");
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_connected = s_streams = s_have_codec = s_pairing = s_calling = s_new_only = s_heard = s_plays = s_vol_asked = false;
    s_ok = false;
    s_enabled = true;                 /* the events of what follows count */
    xSemaphoreGive(s_lock);
    esp_td_awake(true);
    /* The radio is Bluetooth's before it is Wi-Fi's, as with a speaker (bt_source.c). While sound came in, what the deck's controller had to say
     * to the phone's waited for up to 16 s, and after 30 s without an answer it hangs up ("PEER_LMP_RSP_TO", then 0x22) */
    esp_coex_preference_set(ESP_COEX_PREFER_BT);
    start();

    /* Audio/Video major class, "HiFi audio device": phones show a speaker icon. */
    esp_bt_cod_t cod = { .major = ESP_BT_COD_MAJOR_DEV_AV, .minor = 0x0A,
                         .service = ESP_BT_COD_SRVC_RENDERING | ESP_BT_COD_SRVC_AUDIO };
    esp_bt_gap_set_cod(cod, ESP_BT_SET_COD_ALL);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (!s_connected) window(!known_any(KNOWN_PHONE));      /* the first phone needn't be asked for */
    xSemaphoreGive(s_lock);
    ESP_LOGI(TAG, "\"%s\" is there for phones", name);
    return ESP_OK;
}

void bt_sink_disable(void)
{
    if (!s_enabled) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    window(false);
    s_enabled = s_connected = false;
    s_ok = false;
    const bool ca = s_ca_connected;
    s_ca_connected = false;
    forget_art();
    xSemaphoreGive(s_lock);
    esp_td_awake(false);
    esp_coex_preference_set(ESP_COEX_PREFER_BALANCE);
    esp_bt_gap_set_scan_mode(ESP_BT_NON_CONNECTABLE, ESP_BT_NON_DISCOVERABLE);
    esp_td_refuse(NULL);
    if (ca) esp_avrc_ct_cover_art_disconnect();
    esp_a2d_sink_deinit();
    esp_avrc_tg_deinit();
    esp_avrc_ct_deinit();
}

/* everything once more, for the next file */
void bt_sink_refresh_metadata(void)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    memset(s_cur_handle, 0, sizeof s_cur_handle);
    if (s_ok) request_metadata();
    xSemaphoreGive(s_lock);
}

void bt_sink_pair(bool on)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (!on) s_new_only = false;
    if (s_enabled && !s_connected) window(on);
    xSemaphoreGive(s_lock);
}

void bt_sink_pair_new(void)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_enabled) {
        s_new_only = true;
        if (!s_connected) window(true);
        else { s_ok = false; esp_a2d_sink_disconnect(s_peer.bda); }       /* the window opens when it has gone */
    }
    xSemaphoreGive(s_lock);
}

bool bt_sink_pairing(void) { return s_pairing; }

void bt_sink_answer(const uint8_t bda[6], bool yes)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_enabled && s_connected && !s_ok && !memcmp(bda, s_peer.bda, 6)) { if (yes) welcome(); else turn_away(s_peer.bda); }
    xSemaphoreGive(s_lock);
}

void bt_sink_forget(const uint8_t bda[6])
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_enabled && s_connected && !memcmp(bda, s_peer.bda, 6)) { s_ok = false; esp_a2d_sink_disconnect(s_peer.bda); }
    xSemaphoreGive(s_lock);
}

static bool passthrough(uint8_t key)
{
    if (!s_connected || !s_ok) return false;
    esp_avrc_ct_send_passthrough_cmd(next_tl(), key, ESP_AVRC_PT_CMD_STATE_PRESSED);
    esp_avrc_ct_send_passthrough_cmd(next_tl(), key, ESP_AVRC_PT_CMD_STATE_RELEASED);
    return true;
}
void bt_sink_remote_play_pause(void) { passthrough(ESP_AVRC_PT_CMD_PLAY); }
bool bt_sink_remote_next(void)       { return passthrough(ESP_AVRC_PT_CMD_FORWARD); }
bool bt_sink_remote_prev(void)       { return passthrough(ESP_AVRC_PT_CMD_BACKWARD); }
