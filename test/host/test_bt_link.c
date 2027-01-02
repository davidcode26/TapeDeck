/* Who gets in over Bluetooth: bt_sink.c, bt_source.c and bt_known.c with pretend phones and speakers, some of which nobody
 * asked for. One of them hammers away while the deck switches in and out of recording (run with the thread sanitizer too). */
#include "bt/bt_sink.h"
#include "bt/bt_source.h"
#include "bt/bt_known.h"
#include "bt/bt_avrc_play.h"
#include "bt/bt_core.h"
#include "bt/bt_mic.h"
#include "rec/recorder.h"
#include "esp_a2dp_api.h"
#include "esp_avrc_api.h"
#include "esp_td_pairing.h"
#include "esp_timer.h"
#include "nvs.h"
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

/* the stack */
static _Atomic(esp_a2d_cb_t) s_a; static _Atomic(esp_a2d_data_cb_t) s_d; static void (*_Atomic s_g)(esp_bt_gap_cb_event_t, esp_bt_gap_cb_param_t *); static void (*_Atomic s_c)(esp_avrc_ct_cb_event_t, esp_avrc_ct_cb_param_t *);
static _Atomic int s_any, s_one, s_conn, s_disc, s_hung, s_unbond, s_called, s_meta_asked, s_thumbs, s_named;
void esp_td_pairing(bool any, const uint8_t *b) { s_any = any; s_one = !any && b ? b[0] : 0; }
void esp_td_refuse(const uint8_t *b) { (void)b; }
static _Atomic bool s_awake; void esp_td_awake(bool on) { s_awake = on; }
static _Atomic int s_here = -1; int app_volume(void) { return s_here; }
static void (*_Atomic s_t)(esp_avrc_tg_cb_event_t, esp_avrc_tg_cb_param_t *);
void esp_avrc_tg_register_callback(void (*cb)(esp_avrc_tg_cb_event_t, esp_avrc_tg_cb_param_t *)) { s_t = cb; }
static _Atomic int s_interim = -1, s_changed = -1, s_changes;            /* the volume as the phone was told it */
void esp_avrc_tg_send_rn_rsp(int event, int rsp, const esp_avrc_rn_param_t *p) { (void)event; if (rsp == ESP_AVRC_RN_RSP_CHANGED) { s_changed = p->volume; s_changes++; } else s_interim = p->volume; }
esp_err_t esp_a2d_register_callback(esp_a2d_cb_t cb) { s_a = cb; return 0; }
esp_err_t esp_a2d_sink_register_audio_data_callback(esp_a2d_data_cb_t cb) { s_d = cb; return 0; }
static _Atomic int s_rang, s_leaving, s_starts, s_speaks;             /* the phone that is called; the stack isn't rid of the last connection; how often it has started, for phones and for speakers */
esp_err_t esp_a2d_sink_connect(esp_bd_addr_t a) { s_rang = a[0]; return 0; }
esp_err_t esp_a2d_sink_init(void) { if (s_leaving) return ESP_ERR_INVALID_STATE; s_starts++; return 0; }
esp_err_t esp_a2d_sink_deinit(void) { return 0; }
esp_err_t esp_a2d_source_init(void) { if (s_leaving) return ESP_ERR_INVALID_STATE; s_speaks++; return 0; }
esp_err_t esp_a2d_source_deinit(void) { return 0; }
esp_err_t esp_a2d_sink_disconnect(esp_bd_addr_t a) { s_hung = a[0]; return 0; }
esp_err_t esp_a2d_source_connect(esp_bd_addr_t a) { s_called = a[0]; return 0; }
esp_err_t esp_a2d_source_disconnect(esp_bd_addr_t a) { s_hung = a[0]; return 0; }
esp_err_t esp_avrc_ct_register_callback(void (*cb)(esp_avrc_ct_cb_event_t, esp_avrc_ct_cb_param_t *)) { s_c = cb; return 0; }
esp_err_t esp_avrc_ct_send_metadata_cmd(uint8_t t, uint8_t m) { (void)t; (void)m; s_meta_asked++; return 0; }
esp_err_t esp_avrc_ct_cover_art_get_linked_thumbnail(uint8_t *h) { (void)h; s_thumbs++; return 0; }
esp_err_t esp_bt_gap_register_callback(void (*cb)(esp_bt_gap_cb_event_t, esp_bt_gap_cb_param_t *)) { s_g = cb; return 0; }
esp_err_t esp_bt_gap_set_scan_mode(esp_bt_connection_mode_t c, esp_bt_discovery_mode_t d) { s_conn = c; s_disc = d; return 0; }
esp_err_t esp_bt_gap_read_remote_name(esp_bd_addr_t a) { s_named = a[0]; return 0; }
static _Atomic int s_services; esp_err_t esp_bt_gap_get_remote_services(esp_bd_addr_t a) { s_services = a[0]; return 0; }
esp_err_t esp_bt_gap_remove_bond_device(esp_bd_addr_t a) { s_unbond = a[0]; return 0; }
esp_err_t bt_core_init(void) { return 0; }
void bt_core_doze(bool may) { (void)may; }
void bt_avrc_play_enable(void) {}
void bt_avrc_play_disable(void) {}
/* one timer: the window */
static void (*s_tcb)(void *); static _Atomic int s_armed;
esp_err_t esp_timer_create(const esp_timer_create_args_t *a, esp_timer_handle_t *h) { static int x; s_tcb = a->callback; *h = (esp_timer_handle_t)&x; return 0; }
esp_err_t esp_timer_start_once(esp_timer_handle_t h, uint64_t us) { (void)h; CHECK(us == 120000000); s_armed = 1; return 0; }
esp_err_t esp_timer_stop(esp_timer_handle_t h) { (void)h; s_armed = 0; return 0; }
static _Atomic int64_t s_now = 5000000; int64_t esp_timer_get_time(void) { return s_now; }
/* the flash */
static struct { char k[16]; size_t n; uint8_t v[1200]; } s_nvs[8];
static int slot(const char *k, bool make) { for (int i = 0; i < 8; i++) if (!strcmp(s_nvs[i].k, k)) return i; if (make) for (int i = 0; i < 8; i++) if (!s_nvs[i].k[0]) { strcpy(s_nvs[i].k, k); return i; } return -1; }
int nvs_set_blob(nvs_handle_t h, const char *k, const void *v, size_t n) { (void)h; int i = slot(k, true); CHECK(i >= 0 && n <= sizeof s_nvs[0].v); memcpy(s_nvs[i].v, v, n); s_nvs[i].n = n; return 0; }
int nvs_get_blob(nvs_handle_t h, const char *k, void *v, size_t *n) { (void)h; int i = slot(k, false); if (i < 0 || s_nvs[i].n > *n) return -1; memcpy(v, s_nvs[i].v, *n = s_nvs[i].n); return 0; }
int nvs_set_str(nvs_handle_t h, const char *k, const char *v) { return nvs_set_blob(h, k, v, strlen(v) + 1); }
int nvs_get_str(nvs_handle_t h, const char *k, char *v, size_t *n) { return nvs_get_blob(h, k, v, n); }
int nvs_erase_key(nvs_handle_t h, const char *k) { (void)h; int i = slot(k, false); if (i >= 0) memset(&s_nvs[i], 0, sizeof s_nvs[i]); return 0; }
/* the recorder and the app */
static _Atomic int s_pushed, s_metas, s_arts, s_marks, s_ev[256], s_asked_for; static char s_src[64];
esp_err_t recorder_push_encoded(const uint8_t *d, size_t n, uint16_t f, uint32_t t) { (void)d; (void)n; (void)f; (void)t; s_pushed++; return 0; }
void recorder_push_meta(const td_track_meta_t *m) { (void)m; s_metas++; }
void recorder_push_art(uint8_t *j, size_t n) { CHECK(n == 3000 && j[2999] == 0x5A); free(j); s_arts++; }
void recorder_set_input_codec(const td_codec_info_t *c) { (void)c; }
void recorder_set_source(const char *n) { snprintf(s_src, sizeof s_src, "%s", n); }
void recorder_mark_track_boundary(void) { s_marks++; }
static _Atomic uint32_t s_where; static _Atomic int s_where_asked;
void recorder_note_position(uint32_t ms) { s_where = ms; }
uint32_t recorder_track_ms(void) { return 0; }
esp_err_t esp_avrc_ct_send_get_play_status_cmd(uint8_t t) { (void)t; s_where_asked++; return 0; }
esp_err_t td_post(td_event_id_t id, const void *d, size_t n) { (void)n; if (id == TD_EVT_COVER_ART_READY) free(((const td_cover_art_t *)d)->jpeg); if (id == TD_EVT_SINK_ASK) s_asked_for = ((const td_peer_t *)d)->bda[0]; s_ev[id]++; return 0; }
static deck_settings_t s_set = { .output = OUT_BT }; deck_settings_t *app_settings(void) { return &s_set; }

#define BDA(n) { (uint8_t)(n), 2, 3, 4, 5, 6 }
static void a2d(int ev, esp_a2d_cb_param_t p) { s_a((esp_a2d_cb_event_t)ev, &p); }
static void conn(int n, bool on) { a2d(ESP_A2D_CONNECTION_STATE_EVT, (esp_a2d_cb_param_t){ .conn_stat = { .state = on ? ESP_A2D_CONNECTION_STATE_CONNECTED : ESP_A2D_CONNECTION_STATE_DISCONNECTED, .remote_bda = BDA(n), .audio_mtu = 895 } }); }
static void name(int n, const char *s) { esp_bt_gap_cb_param_t p = { .read_rmt_name = { .bda = BDA(n) } }; snprintf((char *)p.read_rmt_name.rmt_name, 249, "%s", s); s_g(ESP_BT_GAP_READ_REMOTE_NAME_EVT, &p); }
static void serves(int n, int stat, uint16_t what) { esp_bt_uuid_t u[] = { { .len = ESP_UUID_LEN_16, .uuid = { .uuid16 = 0x110B } }, { .len = ESP_UUID_LEN_16, .uuid = { .uuid16 = what } } };
    esp_bt_gap_cb_param_t p = { .rmt_srvcs = { .bda = BDA(n), .stat = stat, .num_uuids = 2, .uuid_list = u } }; s_g(ESP_BT_GAP_RMT_SRVCS_EVT, &p); }
static void plays(void) { a2d(ESP_A2D_AUDIO_STATE_EVT, (esp_a2d_cb_param_t){ .audio_stat = { ESP_A2D_AUDIO_STATE_STARTED } }); }
static void sound(void) { esp_a2d_audio_buff_t b = { .data_len = 4, .data = (uint8_t *)"abc" }; s_d(1, &b); }
static void avrc(int ev, esp_avrc_ct_cb_param_t p) { s_c((esp_avrc_ct_cb_event_t)ev, &p); }
static void title(const char *t) { avrc(ESP_AVRC_CT_METADATA_RSP_EVT, (esp_avrc_ct_cb_param_t){ .meta_rsp = { ESP_AVRC_MD_ATTR_TITLE, (int)strlen(t), (uint8_t *)(uintptr_t)t } }); }
static void image(const char *h) { avrc(ESP_AVRC_CT_METADATA_RSP_EVT, (esp_avrc_ct_cb_param_t){ .meta_rsp = { ESP_AVRC_MD_ATTR_COVER_ART, 7, (uint8_t *)(uintptr_t)h } }); }
static uint8_t s_jpg[3000];
static void art(bool ok) { avrc(ESP_AVRC_CT_COVER_ART_DATA_EVT, (esp_avrc_ct_cb_param_t){ .cover_art_data = { ok ? 0 : 1, true, sizeof s_jpg, s_jpg } }); }

static _Atomic bool s_stop;
static void *hammer(void *x)
{
    (void)x;
    for (int i = 0; !s_stop; i++) { conn(1, true); name(1, "Mine"); avrc(ESP_AVRC_CT_COVER_ART_STATE_EVT, (esp_avrc_ct_cb_param_t){ .cover_art_state = { ESP_AVRC_COVER_ART_CONNECTED } });
        title(i & 1 ? "A" : "B"); image(i & 2 ? "1000001" : "1000002"); art(i % 5); sound(); if (i % 7 == 0) conn(1, false); }
    return NULL;
}

int main(void)
{
    const uint8_t p1[6] = BDA(1), p2[6] = BDA(2), p9[6] = BDA(9);
    s_jpg[2999] = 0x5A;
    /* no phone known: the window is open by itself. The new one is asked about, and until then nothing of it counts */
    CHECK(bt_sink_enable("Tape Deck") == 0 && s_any && s_disc == ESP_BT_GENERAL_DISCOVERABLE && s_armed && bt_sink_pairing());
    conn(1, true); CHECK(!s_any && s_disc == ESP_BT_NON_DISCOVERABLE && !s_ev[TD_EVT_SINK_CONNECTED] && s_named == 1);
    name(1, "Mine\nALLOWED"); CHECK(s_ev[TD_EVT_SINK_ASK] == 1 && s_asked_for == 1);
    plays(); sound(); title("Secret"); avrc(ESP_AVRC_CT_CHANGE_NOTIFY_EVT, (esp_avrc_ct_cb_param_t){ .change_ntf = { .event_id = ESP_AVRC_RN_TRACK_CHANGE } });
    CHECK(!s_pushed && !s_metas && !s_marks && !s_ev[TD_EVT_SINK_STREAM_STARTED]);
    bt_sink_answer(p2, true); CHECK(!s_ev[TD_EVT_SINK_CONNECTED]);                       /* an answer to an older question */
    const int asked = s_meta_asked;
    bt_sink_answer(p1, true); CHECK(s_ev[TD_EVT_SINK_CONNECTED] == 1 && !s_ev[TD_EVT_SINK_STREAM_STARTED] && s_meta_asked > asked && known_is(p1, KNOWN_PHONE) && !strcmp(s_src, "Mine ALLOWED"));
    sound(); CHECK(s_ev[TD_EVT_SINK_STREAM_STARTED] == 1); title("One"); title("One"); CHECK(s_pushed == 1 && s_metas == 1);
    /* art: once per handle, and a phone that has none isn't asked for ever */
    avrc(ESP_AVRC_CT_COVER_ART_STATE_EVT, (esp_avrc_ct_cb_param_t){ .cover_art_state = { ESP_AVRC_COVER_ART_CONNECTED } });
    image("1000001"); art(true); image("1000001"); image("1000001"); CHECK(s_arts == 1 && s_ev[TD_EVT_COVER_ART_READY] == 1);
    image("1000002"); int th = s_thumbs; art(false); art(false); image("1000002"); CHECK(s_thumbs == th);
    /* a second one meanwhile, and once it has gone a stranger: both are sent away */
    s_hung = 0; conn(2, true); CHECK(s_hung == 2 && s_unbond == 2); conn(2, false); sound(); CHECK(s_pushed == 2 && !s_ev[TD_EVT_SINK_DISCONNECTED]);
    conn(1, false); CHECK(s_ev[TD_EVT_SINK_DISCONNECTED] == 1); sound(); CHECK(s_pushed == 2);
    s_hung = s_unbond = 0; conn(2, true); CHECK(s_hung == 2 && s_unbond == 2 && s_ev[TD_EVT_SINK_ASK] == 1); conn(2, false);
    conn(1, true); name(1, "Mine"); CHECK(s_ev[TD_EVT_SINK_CONNECTED] == 2); conn(1, false);                     /* the known one just comes in */
    /* PAIR: open, runs out; open, and NO */
    bt_sink_pair(true); CHECK(s_any && s_armed); s_tcb(NULL); CHECK(!s_any && !bt_sink_pairing() && s_disc == ESP_BT_NON_DISCOVERABLE);
    bt_sink_pair(true); conn(2, true); name(2, ""); CHECK(s_ev[TD_EVT_SINK_ASK] == 2); s_hung = s_unbond = 0; bt_sink_answer(p2, false); CHECK(s_hung == 2 && s_unbond == 2 && !known_is(p2, KNOWN_PHONE)); sound(); CHECK(s_pushed == 2); conn(2, false);
    /* left while it is being asked about */
    bt_sink_pair(true); conn(2, true); name(2, "Two"); conn(2, false); bt_sink_answer(p2, true); CHECK(!known_is(p2, KNOWN_PHONE));
    /* a new one, although a phone is connected: that is hung up on, and once it has gone the window opens. A phone that is let in ends the wish */
    { conn(1, true); name(1, "Mine"); bt_sink_pair(true); CHECK(!s_any); s_hung = 0; bt_sink_pair_new(); CHECK(s_hung == 1 && !s_any); const int p = s_pushed; sound(); CHECK(s_pushed == p); conn(1, false); CHECK(s_any && s_armed && bt_sink_pairing());
      conn(2, true); name(2, "Two"); CHECK(!s_any); conn(2, false); CHECK(!s_any); }
    /* although one is being called: when that answers it is hung up on and the window stays. If it comes by itself then, it may */
    a2d(ESP_A2D_PROF_STATE_EVT, (esp_a2d_cb_param_t){ .a2d_prof_stat = { ESP_A2D_INIT_SUCCESS } });      /* now it calls */
    bt_sink_pair_new(); CHECK(s_any); s_hung = 0; conn(1, true); CHECK(s_hung == 1 && s_any); conn(1, false); CHECK(s_any); conn(1, true); name(1, "Mine"); CHECK(!s_any); conn(1, false); CHECK(!s_any);
    /* not after all, before the other has gone */
    conn(1, true); name(1, "Mine"); CHECK(!s_any);
    bt_sink_pair_new(); bt_sink_pair(false); conn(1, false); CHECK(!s_any);
    conn(1, true); name(1, "Mine"); s_hung = 0; known_forget(p1); bt_sink_forget(p1); CHECK(s_hung == 1); const int was = s_pushed; sound(); CHECK(s_pushed == was); conn(1, false);
    bt_sink_disable(); CHECK(!s_any && s_conn == ESP_BT_NON_CONNECTABLE); conn(1, true); sound(); CHECK(s_pushed == was);
    /* off and on again at once, with a phone connected: the stack refuses, and is asked once more when it has hung up. The end of the old connection isn't the new one's */
    { uint8_t g2[6]; const esp_a2d_cb_param_t in = { .a2d_prof_stat = { ESP_A2D_INIT_SUCCESS } }, out = { .a2d_prof_stat = { ESP_A2D_DEINIT_SUCCESS } };
      known_add(p1, KNOWN_PHONE, "Mine", g2); bt_sink_enable("Tape Deck"); s_rang = 0; a2d(ESP_A2D_PROF_STATE_EVT, in); CHECK(s_rang == 1); conn(1, true); name(1, "Mine");
      bt_sink_disable(); s_leaving = 1; s_starts = 0; bt_sink_enable("Tape Deck"); CHECK(!s_starts); const int had = s_ev[TD_EVT_SINK_CONNECTED]; conn(1, true); name(1, "Mine"); conn(1, false); CHECK(s_ev[TD_EVT_SINK_CONNECTED] == had);
      s_leaving = 0; s_rang = 0; a2d(ESP_A2D_PROF_STATE_EVT, out); CHECK(s_starts == 1 && !s_rang); a2d(ESP_A2D_PROF_STATE_EVT, in); CHECK(s_rang == 1); conn(1, true); name(1, "Mine"); CHECK(s_ev[TD_EVT_SINK_CONNECTED] == had + 1);
      /* a link that breaks: the deck calls. One that was hung up on: it doesn't */
      s_rang = 0; conn(1, false); CHECK(!s_rang); conn(1, true); name(1, "Mine"); s_now += 61000000;
      a2d(ESP_A2D_CONNECTION_STATE_EVT, (esp_a2d_cb_param_t){ .conn_stat = { .state = ESP_A2D_CONNECTION_STATE_DISCONNECTED, .remote_bda = BDA(1), .disc_rsn = ESP_A2D_DISC_RSN_ABNORMAL } }); CHECK(s_rang == 1 && s_awake);
      /* not again if that one breaks soon, too */
      conn(1, true); name(1, "Mine"); s_now += 30000000; s_rang = 0; a2d(ESP_A2D_CONNECTION_STATE_EVT, (esp_a2d_cb_param_t){ .conn_stat = { .state = ESP_A2D_CONNECTION_STATE_DISCONNECTED, .remote_bda = BDA(1), .disc_rsn = ESP_A2D_DISC_RSN_ABNORMAL } }); CHECK(!s_rang);
      /* the phone's volume slider follows the deck's: one answer to each time it asks, and none for what it set itself */
      { esp_avrc_tg_cb_param_t asks = { .reg_ntf = { .event_id = ESP_AVRC_RN_VOLUME_CHANGE } }, sets = { .set_abs_vol = { .volume = 40 } };
        conn(1, true); name(1, "Mine"); s_changes = 0; s_here = 60; bt_sink_volume(70); CHECK(!s_changes);
        s_t(ESP_AVRC_TG_REGISTER_NOTIFICATION_EVT, &asks); CHECK(s_interim == 60 && !s_changes);
        const int ev = s_ev[TD_EVT_SINK_VOLUME]; s_t(ESP_AVRC_TG_SET_ABSOLUTE_VOLUME_CMD_EVT, &sets); s_here = 40; bt_sink_volume(40); CHECK(s_ev[TD_EVT_SINK_VOLUME] == ev + 1 && !s_changes);
        s_here = 55; bt_sink_volume(55); CHECK(s_changes == 1 && s_changed == 55); s_here = 58; bt_sink_volume(58); CHECK(s_changes == 1);
        s_t(ESP_AVRC_TG_REGISTER_NOTIFICATION_EVT, &asks); CHECK(s_interim == 58 && s_changes == 1); conn(1, false); bt_sink_volume(90); CHECK(s_changes == 1); s_here = -1; }
      /* the sound channel opens, with silence in it: that is no music yet. A piece of music is, and so is a phone that says it plays */
      { static uint8_t much[700]; esp_a2d_audio_buff_t hush = { .data_len = 35, .data = much }, music = { .data_len = 700, .data = much };
        const esp_avrc_ct_cb_param_t says = { .change_ntf = { .event_id = ESP_AVRC_RN_PLAY_STATUS_CHANGE, .event_parameter = { .playback = ESP_AVRC_PLAYBACK_PLAYING } } }, paused = { .change_ntf = { .event_id = ESP_AVRC_RN_PLAY_STATUS_CHANGE, .event_parameter = { .playback = ESP_AVRC_PLAYBACK_PAUSED } } };
        const esp_a2d_cb_param_t aac = { .audio_cfg = { .mcc = { .type = ESP_A2D_MCT_M24 } } };
        conn(1, true); a2d(ESP_A2D_AUDIO_CFG_EVT, aac); name(1, "Mine"); const int st = s_ev[TD_EVT_SINK_STREAM_STARTED]; plays(); avrc(ESP_AVRC_CT_CHANGE_NOTIFY_EVT, paused); s_d(1, &hush); s_d(1, &hush); CHECK(s_ev[TD_EVT_SINK_STREAM_STARTED] == st);
        s_d(1, &music); s_d(1, &music); CHECK(s_ev[TD_EVT_SINK_STREAM_STARTED] == st + 1); conn(1, false);
        conn(1, true); a2d(ESP_A2D_AUDIO_CFG_EVT, aac); name(1, "Mine"); plays(); s_d(1, &hush); avrc(ESP_AVRC_CT_CHANGE_NOTIFY_EVT, says); CHECK(s_ev[TD_EVT_SINK_STREAM_STARTED] == st + 2);
        /* paused there, once, though the end of the song still comes; it plays again; the channel closes, and opens with silence, then music */
        const int su = s_ev[TD_EVT_SINK_STREAM_SUSPENDED]; const esp_a2d_cb_param_t shut = { .audio_stat = { ESP_A2D_AUDIO_STATE_SUSPEND } };
        s_pushed = 0; s_d(1, &hush); CHECK(s_pushed == 1);      /* silence in a song is part of it; once paused it isn't, but the song's end is */
        for (int i = 0; i < 2; i++) { avrc(ESP_AVRC_CT_CHANGE_NOTIFY_EVT, paused); s_d(1, &music); s_d(1, &hush); } CHECK(s_ev[TD_EVT_SINK_STREAM_SUSPENDED] == su + 1 && s_ev[TD_EVT_SINK_STREAM_STARTED] == st + 2 && s_pushed == 3);
        for (int i = 0; i < 2; i++) avrc(ESP_AVRC_CT_CHANGE_NOTIFY_EVT, says); CHECK(s_ev[TD_EVT_SINK_STREAM_STARTED] == st + 3); s_d(1, &hush); CHECK(s_pushed == 4);
        avrc(ESP_AVRC_CT_CHANGE_NOTIFY_EVT, paused); a2d(ESP_A2D_AUDIO_STATE_EVT, shut); plays(); s_d(1, &hush); CHECK(s_ev[TD_EVT_SINK_STREAM_SUSPENDED] > su + 1 && s_ev[TD_EVT_SINK_STREAM_STARTED] == st + 3);
        s_d(1, &music); s_d(1, &music); CHECK(s_ev[TD_EVT_SINK_STREAM_STARTED] == st + 4); conn(1, false);
        /* where the phone is in its song: asked for with the tags, and again when it has been silent about it for 3 s while it plays, once each time */
        conn(1, true); a2d(ESP_A2D_AUDIO_CFG_EVT, aac); int w = s_where_asked; name(1, "Mine"); CHECK(s_where_asked > w);
        plays(); avrc(ESP_AVRC_CT_CHANGE_NOTIFY_EVT, says); const int po = s_ev[TD_EVT_PLAY_POSITION];
        const esp_avrc_ct_cb_param_t there = { .play_status_rsp = { 200000, 83000, 1 } }, nowhere = { .play_status_rsp = { 0, UINT32_MAX, 0 } };
        avrc(ESP_AVRC_CT_PLAY_STATUS_RSP_EVT, there); CHECK(s_where == 83000 && s_ev[TD_EVT_PLAY_POSITION] == po + 1);
        avrc(ESP_AVRC_CT_PLAY_STATUS_RSP_EVT, nowhere); CHECK(s_where == 83000 && s_ev[TD_EVT_PLAY_POSITION] == po + 1);
        w = s_where_asked; s_d(1, &music); CHECK(s_where_asked == w); s_now += 3100000; s_d(1, &music); s_d(1, &music); CHECK(s_where_asked == w + 1);
        avrc(ESP_AVRC_CT_CHANGE_NOTIFY_EVT, (esp_avrc_ct_cb_param_t){ .change_ntf = { .event_id = ESP_AVRC_RN_PLAY_POS_CHANGED, .event_parameter = { .play_pos = 86000 } } }); CHECK(s_where == 86000 && s_ev[TD_EVT_PLAY_POSITION] == po + 2);
        avrc(ESP_AVRC_CT_CHANGE_NOTIFY_EVT, paused); s_now += 3100000; s_d(1, &music); CHECK(s_where_asked == w + 1); conn(1, false);
        /* SBC: what is silence can't be seen. Two seconds after it was paused nothing more is taken, until the phone plays, also if the channel closes meanwhile */
        const esp_a2d_cb_param_t sbc = { .audio_cfg = { .mcc = { .type = ESP_A2D_MCT_SBC } } };
        conn(1, true); a2d(ESP_A2D_AUDIO_CFG_EVT, sbc); name(1, "Mine"); plays(); s_d(1, &music); const int s5 = s_ev[TD_EVT_SINK_STREAM_STARTED]; CHECK(s5 == st + 6);
        avrc(ESP_AVRC_CT_CHANGE_NOTIFY_EVT, paused); s_pushed = 0; s_now += 1000000; s_d(1, &music); CHECK(s_pushed == 1); s_now += 2000000; s_d(1, &music); CHECK(s_pushed == 1);
        a2d(ESP_A2D_AUDIO_STATE_EVT, shut); plays(); s_d(1, &music); CHECK(s_pushed == 1 && s_ev[TD_EVT_SINK_STREAM_STARTED] == s5);
        avrc(ESP_AVRC_CT_CHANGE_NOTIFY_EVT, says); s_d(1, &music); CHECK(s_pushed == 2 && s_ev[TD_EVT_SINK_STREAM_STARTED] == s5 + 1);
        /* gone while it was paused: the next connection begins anew */
        avrc(ESP_AVRC_CT_CHANGE_NOTIFY_EVT, paused); conn(1, false); conn(1, true); a2d(ESP_A2D_AUDIO_CFG_EVT, sbc); name(1, "Mine"); plays(); s_d(1, &music); CHECK(s_pushed == 3 && s_ev[TD_EVT_SINK_STREAM_STARTED] == s5 + 2); conn(1, false); }
      conn(1, true); name(1, "Mine"); CHECK(s_ev[TD_EVT_SINK_CONNECTED] > had + 3);
      /* from a phone to a speaker at once: the same */
      bt_sink_disable(); CHECK(!s_awake); s_leaving = 1; s_speaks = 0; bt_source_enable(); CHECK(!s_speaks); s_leaving = 0; a2d(ESP_A2D_PROF_STATE_EVT, out); CHECK(s_speaks == 1); a2d(ESP_A2D_PROF_STATE_EVT, in); bt_source_disable(); known_forget(p1); }
    /* on and off while a phone is busy */
    uint8_t g[6]; CHECK(!known_add(p1, KNOWN_PHONE, "Mine", g));
    pthread_t t; bt_sink_enable("Tape Deck"); CHECK(!s_any); pthread_create(&t, NULL, hammer, NULL);
    for (int i = 0; i < 400; i++) { usleep(500); bt_sink_disable(); bt_sink_refresh_metadata(); bt_sink_enable("Tape Deck"); }
    s_stop = true; pthread_join(t, NULL); bt_sink_disable(); CHECK(s_arts > 1);

    /* playing: only the speaker that was picked can pair, and only one that was picked can connect */
    memset(s_ev, 0, sizeof s_ev); s_called = 0; bt_source_enable(); a2d(ESP_A2D_PROF_STATE_EVT, (esp_a2d_cb_param_t){ .a2d_prof_stat = { ESP_A2D_INIT_SUCCESS } }); CHECK(!s_called);
    s_hung = 0; conn(9, true); CHECK(s_hung == 9 && !bt_source_connected() && !s_any && !s_one); conn(9, false); CHECK(!s_ev[TD_EVT_SPEAKER_DISCONNECTED]);
    s_hung = 0; conn(1, true); CHECK(s_hung == 1);                                       /* a phone isn't a speaker */
    CHECK(!bt_source_last(g)); bt_source_connect(p9, true); CHECK(s_called == 9 && s_one == 9);
    conn(8, true); CHECK(s_hung == 8 && !bt_source_connected());
    a2d(ESP_A2D_REPORT_SNK_DELAY_VALUE_EVT, (esp_a2d_cb_param_t){ .a2d_report_delay_value_stat = { 1920 } }); CHECK(bt_source_delay_ms() == 192);       /* it may say so before it is connected */
    conn(9, true); name(9, "Porch"); CHECK(bt_source_connected() && !s_one && s_ev[TD_EVT_SPEAKER_CONNECTED] == 1 && known_is(p9, KNOWN_SPEAKER) && bt_source_last(g) && g[0] == 9);
    CHECK(bt_source_delay_ms() == 192); a2d(ESP_A2D_REPORT_SNK_DELAY_VALUE_EVT, (esp_a2d_cb_param_t){ .a2d_report_delay_value_stat = { 0 } }); CHECK(bt_source_delay_ms() == 192);
    a2d(ESP_A2D_REPORT_SNK_DELAY_VALUE_EVT, (esp_a2d_cb_param_t){ .a2d_report_delay_value_stat = { 65535 } }); CHECK(bt_source_delay_ms() == 600);
    /* which have a microphone: asked once connected, and remembered apart from the speaker */
    char hn[64]; CHECK(s_services == 9 && !bt_source_headset(g, hn, sizeof hn));
    serves(9, ESP_BT_STATUS_SUCCESS, 0x110E); serves(9, ESP_BT_STATUS_FAIL, 0x111E); serves(8, ESP_BT_STATUS_SUCCESS, 0x111E); CHECK(!bt_source_headset(g, hn, sizeof hn) && !s_ev[TD_EVT_SPEAKER_MIC]);
    serves(9, ESP_BT_STATUS_SUCCESS, 0x111E); CHECK(bt_source_headset(g, hn, sizeof hn) && g[0] == 9 && !strcmp(hn, "Porch") && s_ev[TD_EVT_SPEAKER_MIC] == 1);
    conn(9, false); CHECK(bt_source_delay_ms() == 150); const uint8_t p7[6] = BDA(7); bt_source_connect(p7, true); conn(7, true); name(7, "Plain"); serves(7, ESP_BT_STATUS_SUCCESS, 0x110E);
    CHECK(bt_source_last(g) && g[0] == 7 && bt_source_headset(g, hn, sizeof hn) && g[0] == 9); conn(7, false);
    known_forget(p7); bt_source_forget(p7); CHECK(!bt_source_last(g) && bt_source_headset(g, NULL, 0)); bt_source_connect(p9, true); conn(9, true); name(9, "Porch"); s_ev[TD_EVT_SPEAKER_DISCONNECTED] = 0;
    conn(9, false); CHECK(s_ev[TD_EVT_SPEAKER_DISCONNECTED] == 1); conn(9, true); name(9, "Porch"); CHECK(bt_source_connected()); conn(9, false); bt_source_disable();
    s_called = 0; bt_source_enable(); a2d(ESP_A2D_PROF_STATE_EVT, (esp_a2d_cb_param_t){ .a2d_prof_stat = { ESP_A2D_INIT_SUCCESS } }); CHECK(s_called == 9 && !s_one); conn(9, false);      /* called again by itself: with its old key or not at all */
    known_forget(p9); bt_source_forget(p9); CHECK(!bt_source_last(g) && !bt_source_headset(g, NULL, 0)); s_hung = 0; conn(9, true); CHECK(s_hung == 9); bt_source_disable();

    /* the list: eight of each, the one not seen for longest goes */
    known_t k[KNOWN_MAX]; known_forget(p1); CHECK(known_list(k) == 0);
    for (int i = 0; i < 8; i++) { const uint8_t a[6] = BDA(20 + i), b[6] = BDA(40 + i); CHECK(!known_add(a, KNOWN_PHONE, "P", g) && !known_add(b, KNOWN_SPEAKER, "S", g)); }
    const uint8_t a20[6] = BDA(20), a21[6] = BDA(21), a30[6] = BDA(30); CHECK(!known_add(a20, KNOWN_PHONE, "", g) && known_add(a30, KNOWN_PHONE, "New", g) && g[0] == 21 && !known_is(a21, KNOWN_PHONE) && known_is(a20, KNOWN_PHONE));
    CHECK(known_list(k) == KNOWN_MAX && !strcmp(k[0].name, "New") && !strcmp(k[1].name, "P") && k[1].bda[0] == 20);
    CHECK(!known_add(a20, KNOWN_SPEAKER, "Both", g) || g[0] == 40); known_forget(a20); CHECK(!known_is(a20, KNOWN_PHONE) && !known_is(a20, KNOWN_SPEAKER) && known_list(k) == KNOWN_MAX - 2);
    fprintf(stderr, "test_bt_link OK\n");
    return 0;
}
