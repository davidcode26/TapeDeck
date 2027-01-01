/* What the app doesn't have yet (docs/ANDROID.md, 7): each function here goes when the step that is named with it brings the real one. */
#include "chip.h"
#include "mac.h"
#include "board/board.h"
#include "net/group.h"
#include "net/near.h"
#include <errno.h>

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
