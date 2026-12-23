/* There is no Bluetooth in the Mac app: through Apple's stack it would test neither our codecs nor our endpoints. The deck
 * looks for phones and speakers, and finds none. */
#include "chip.h"
#include "app/app_events.h"
#include "bt/bt_avrc_play.h"
#include "bt/bt_core.h"
#include "bt/bt_mic.h"
#include "bt/bt_sink.h"
#include "bt/bt_source.h"

esp_err_t bt_core_init(void) { return ESP_OK; }
void bt_core_forget(const uint8_t bda[6]) { (void)bda; }
bool bt_core_up(void) { return false; }
void bt_core_down(void) {}

static _Atomic bool s_pairing;
static void pairing(bool on) { if (s_pairing != on) { s_pairing = on; td_post(TD_EVT_SINK_PAIRING, &on, sizeof on); } }
esp_err_t bt_sink_enable(const char *name) { (void)name; pairing(true); return ESP_OK; }
void bt_sink_disable(void) { pairing(false); }
void bt_sink_pair(bool on) { pairing(on); }
bool bt_sink_pairing(void) { return s_pairing; }
void bt_sink_answer(const uint8_t bda[6], bool yes) { (void)bda; (void)yes; }
void bt_sink_forget(const uint8_t bda[6]) { (void)bda; }
void bt_sink_refresh_metadata(void) {}
void bt_sink_remote_play_pause(void) {}
bool bt_sink_remote_next(void) { return false; }
bool bt_sink_remote_prev(void) { return false; }

static void scan_task(void *arg) { (void)arg; vTaskDelay(4000); td_post(TD_EVT_SPEAKER_SCAN_DONE, NULL, 0); vTaskDelete(NULL); }
esp_err_t bt_source_enable(void) { return ESP_OK; }
void bt_source_disable(void) {}
esp_err_t bt_source_scan(uint8_t s) { (void)s; return xTaskCreatePinnedToCore(scan_task, "scan", 0, NULL, 5, NULL, 0) ? ESP_OK : ESP_FAIL; }
void bt_source_scan_stop(void) {}
bool bt_source_connecting(void) { return false; }
esp_err_t bt_source_connect(const uint8_t bda[6], bool picked) { (void)bda; (void)picked; return ESP_FAIL; }
void bt_source_forget(const uint8_t bda[6]) { (void)bda; }
void bt_source_disconnect(void) {}
bool bt_source_connected(void) { return false; }
const char *bt_source_peer_name(void) { return ""; }
bool bt_source_last(uint8_t bda[6]) { (void)bda; return false; }
bool bt_source_headset(uint8_t bda[6], char *name, size_t cap) { (void)bda; if (name && cap) name[0] = 0; return false; }
void bt_source_last_name(char *out, size_t cap) { if (cap) out[0] = 0; }
const bt_src_link_t *bt_source_link(void) { static const bt_src_link_t l = { .codec = TD_CODEC_AAC, .sample_rate = 44100, .channels = 2, .mtu = 1000 }; return &l; }
const td_codec_info_t *bt_source_codec(void) { static const td_codec_info_t c; return &c; }
bool bt_source_speaker_supports_aac(void) { return false; }
void bt_source_stream_start(void) {}
void bt_source_stream_stop(void) {}
bool bt_source_streaming(void) { return false; }
uint32_t bt_source_delay_ms(void) { return 150; }
esp_err_t bt_source_send(const uint8_t *d, size_t n, uint16_t f, uint32_t ts) { (void)d; (void)n; (void)f; (void)ts; return ESP_ERR_INVALID_STATE; }

bool bt_mic_known(void) { return false; }
esp_err_t bt_mic_start(void) { return ESP_ERR_NOT_FOUND; }
void bt_mic_stop(void) {}
bool bt_mic_ready(void) { return false; }
esp_err_t bt_mic_read(int16_t *o, size_t n, bool *c) { (void)o; (void)n; (void)c; vTaskDelay(20); return ESP_ERR_NOT_FINISHED; }
void bt_mic_set_level(bool a, int l) { (void)a; (void)l; }

void bt_avrc_play_enable(void) {}
void bt_avrc_play_disable(void) {}
void bt_avrc_play_set_track(const td_now_playing_t *np) { (void)np; }
void bt_avrc_play_set_status(td_play_state_t st, uint32_t ms) { (void)st; (void)ms; }
void bt_avrc_play_set_art(const uint8_t *j, size_t n, uint32_t id) { (void)j; (void)n; (void)id; }
void bt_avrc_play_set_art_path(const char *p) { (void)p; }
void bt_avrc_play_volume(uint8_t v) { (void)v; }
bool bt_avrc_play_has_volume(void) { return false; }
