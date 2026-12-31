/* What the app doesn't have yet (docs/ANDROID.md, 7): each function here goes when the step that is named with it brings the real one. */
#include "chip.h"
#include "mac.h"
#include "board/board.h"
#include "bt/bt_avrc_play.h"
#include "net/group.h"
#include "net/near.h"
#include "decoder/impl/esp_aac_dec.h"
#include "decoder/impl/esp_alac_dec.h"
#include "decoder/impl/esp_mp3_dec.h"
#include "encoder/impl/esp_aac_enc.h"
#include <errno.h>

/* ---- step 2: sound ---- a speaker that nobody hears, and takes as long as a real one: a song runs, and the needles move */
struct chip_codec { esp_codec_dev_sample_info_t f; bool open; int64_t due; };       /* due: what was written has been played then */
esp_codec_dev_handle_t board_codec(void) { static struct chip_codec c; return &c; }
int esp_codec_dev_open(esp_codec_dev_handle_t d, esp_codec_dev_sample_info_t *f) { if (d->open) return -1; d->f = *f; d->open = true; d->due = 0; return 0; }
int esp_codec_dev_close(esp_codec_dev_handle_t d) { d->open = false; return 0; }
int esp_codec_dev_set_out_vol(esp_codec_dev_handle_t d, int v) { (void)d; (void)v; return 0; }
int esp_codec_dev_set_in_gain(esp_codec_dev_handle_t d, float db) { (void)d; (void)db; return 0; }
int chip_codec_reg(int reg, int v) { (void)reg; (void)v; return 0; }
static int64_t us(esp_codec_dev_handle_t d, int n) { return (int64_t)n / 2 / d->f.channel * 1000000 / d->f.sample_rate; }
static void wait_for(int64_t t) { const int64_t left = t - esp_timer_get_time(); if (left > 0) usleep((useconds_t)left); }
int esp_codec_dev_write(esp_codec_dev_handle_t d, void *p, int n)
{
    (void)p;
    if (!d->open) return -1;
    const int64_t now = esp_timer_get_time();
    d->due = (d->due > now ? d->due : now) + us(d, n);
    wait_for(d->due - SND_QUEUE_MS * 1000);
    return 0;
}
int esp_codec_dev_read(esp_codec_dev_handle_t d, void *p, int n)
{
    if (!d->open) return -1;
    memset(p, 0, (size_t)n);
    usleep((useconds_t)us(d, n));
    return 0;
}

/* ---- step 2: AAC, MP3 and Apple Lossless ---- */
#define NO return ESP_AUDIO_ERR_NOT_SUPPORT
esp_audio_err_t esp_aac_dec_open(void *c, uint32_t n, void **h) { (void)c; (void)n; *h = NULL; NO; }
esp_audio_err_t esp_aac_dec_decode(void *h, esp_audio_dec_in_raw_t *i, esp_audio_dec_out_frame_t *o, esp_audio_dec_info_t *f) { (void)h; (void)i; (void)o; (void)f; NO; }
esp_audio_err_t esp_aac_dec_close(void *h) { (void)h; return ESP_AUDIO_ERR_OK; }
esp_audio_err_t esp_mp3_dec_open(void *c, uint32_t n, void **h) { (void)c; (void)n; *h = NULL; NO; }
esp_audio_err_t esp_mp3_dec_decode(void *h, esp_audio_dec_in_raw_t *i, esp_audio_dec_out_frame_t *o, esp_audio_dec_info_t *f) { (void)h; (void)i; (void)o; (void)f; NO; }
esp_audio_err_t esp_mp3_dec_reset(void *h) { (void)h; return ESP_AUDIO_ERR_OK; }
esp_audio_err_t esp_mp3_dec_close(void *h) { (void)h; return ESP_AUDIO_ERR_OK; }
esp_audio_err_t esp_alac_dec_open(void *c, uint32_t n, void **h) { (void)c; (void)n; *h = NULL; NO; }
esp_audio_err_t esp_alac_dec_decode(void *h, esp_audio_dec_in_raw_t *i, esp_audio_dec_out_frame_t *o, esp_audio_dec_info_t *f) { (void)h; (void)i; (void)o; (void)f; NO; }
esp_audio_err_t esp_alac_dec_reset(void *h) { (void)h; return ESP_AUDIO_ERR_OK; }
esp_audio_err_t esp_alac_dec_close(void *h) { (void)h; return ESP_AUDIO_ERR_OK; }
esp_audio_err_t esp_aac_enc_open(void *c, uint32_t n, void **h) { (void)c; (void)n; *h = NULL; NO; }
esp_audio_err_t esp_aac_enc_process(void *h, esp_audio_enc_in_frame_t *i, esp_audio_enc_out_frame_t *o) { (void)h; (void)i; (void)o; NO; }
esp_audio_err_t esp_aac_enc_get_frame_size(void *h, int *in, int *out) { (void)h; *in = *out = 0; NO; }
void esp_aac_enc_close(void *h) { (void)h; }

/* ---- step 4: the network ---- a Wi-Fi that finds nothing */
ESP_EVENT_DEFINE_BASE(WIFI_EVENT);
ESP_EVENT_DEFINE_BASE(IP_EVENT);
static esp_err_t lost(void) { const wifi_event_sta_disconnected_t e = { WIFI_REASON_NO_AP_FOUND }; return chip_event_post(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, &e, sizeof e); }
esp_err_t esp_wifi_init(const wifi_init_config_t *c) { (void)c; return ESP_OK; }
esp_err_t esp_wifi_deinit(void) { return ESP_OK; }
esp_err_t esp_wifi_start(void) { return ESP_OK; }
esp_err_t esp_wifi_stop(void) { return ESP_OK; }
esp_err_t esp_wifi_set_config(int itf, wifi_config_t *c) { (void)itf; (void)c; return ESP_OK; }
esp_err_t esp_wifi_connect(void) { return lost(); }
esp_err_t esp_wifi_disconnect(void) { return ESP_OK; }
esp_err_t esp_wifi_scan_start(const void *cfg, bool block) { (void)cfg; (void)block; const wifi_event_sta_scan_done_t e = { 0 }; return chip_event_post(WIFI_EVENT, WIFI_EVENT_SCAN_DONE, &e, sizeof e); }
esp_err_t esp_wifi_scan_get_ap_records(uint16_t *n, wifi_ap_record_t *r) { (void)r; *n = 0; return ESP_OK; }
esp_err_t esp_netif_sntp_init(const esp_sntp_config_t *c) { (void)c; return ESP_OK; }
int chip_socket(int d, int t, int p) { (void)d; (void)t; (void)p; errno = ENETUNREACH; return -1; }
esp_err_t  esp_crt_bundle_attach(void *c) { (void)c; return ESP_FAIL; }
esp_tls_t *esp_tls_init(void) { return NULL; }
int        esp_tls_conn_new_async(const char *h, int n, int port, const esp_tls_cfg_t *c, esp_tls_t *t) { (void)h; (void)n; (void)port; (void)c; (void)t; return -1; }
ssize_t    esp_tls_conn_write(esp_tls_t *t, const void *p, size_t n) { (void)t; (void)p; (void)n; return -1; }
ssize_t    esp_tls_conn_read(esp_tls_t *t, void *p, size_t n) { (void)t; (void)p; (void)n; return -1; }
int        esp_tls_conn_destroy(esp_tls_t *t) { (void)t; return 0; }
ssize_t    esp_tls_get_bytes_avail(esp_tls_t *t) { (void)t; return 0; }
esp_err_t  esp_tls_get_conn_sockfd(esp_tls_t *t, int *fd) { (void)t; *fd = -1; return ESP_FAIL; }
bool group_can_scan(void) { return false; }
void group_scan(void) {}

/* ---- step 7: boards nearby, over Bluetooth ---- */
bool near_board(void) { return false; }
void near_keep(void) {}
bool near_due(void) { return false; }
void near_pair(bool on) { (void)on; }
int  near_pair_s(void) { return 0; }
void near_pair_code(char out[SHARE_CODE]) { out[0] = 0; }
int  near_boards(void) { return 0; }
void near_look(bool on) { (void)on; }
near_state_t near_state(void) { return NEAR_NO_BLUETOOTH; }
void near_add(const char *code) { (void)code; }
bool near_there(const char *name) { (void)name; return false; }
bool near_wake(const char *name, wake_ask_t what, uint8_t minutes, bool (*go_on)(void *), void *arg) { (void)name; (void)what; (void)minutes; (void)go_on; (void)arg; return false; }
void near_ask(wake_ask_t what, uint8_t minutes, bool only, void (*then)(bool yes)) { (void)what; (void)minutes; (void)only; if (then) then(false); }

/* ---- step 2: the cover on the lock screen ---- */
void bt_avrc_play_set_art(const uint8_t *jpeg, size_t len, uint32_t id) { (void)jpeg; (void)len; (void)id; }
