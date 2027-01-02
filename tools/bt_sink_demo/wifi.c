/* Added to Espressif's example by demo.sh build wifi: the board is on Wi-Fi as well, as with Tape Deck, and does nothing there. It joins the
 * network that Tape Deck joined last, which it reads from the board's own settings; neither its name nor its password is written to the log. */
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "netkit/net_brain.h"
#include "nvs.h"
#include <stdlib.h>
#include <string.h>

static const char *TAG = "DEMO_WIFI";

static void on_wifi(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        wifi_ap_record_t a;
        if (esp_wifi_sta_get_ap_info(&a) == ESP_OK) ESP_LOGW(TAG, "on Wi-Fi: channel %d, %d dBm", a.primary, a.rssi);
        memset(&a, 0, sizeof a);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        ESP_LOGW(TAG, "off Wi-Fi: reason %d", ((const wifi_event_sta_disconnected_t *)data)->reason);
        esp_wifi_connect();
    }
}

void demo_wifi(void)
{
    nvs_handle_t h;
    net_book_t *k = calloc(1, sizeof *k);
    size_t len = sizeof *k;
    esp_err_t e = k ? nvs_open("wifi", NVS_READONLY, &h) : ESP_ERR_NO_MEM;
    if (e == ESP_OK) { e = nvs_get_blob(h, "nets", k, &len); nvs_close(h); }
    if (e != ESP_OK || len != sizeof *k || !k->n || k->n > NET_SAVED) { ESP_LOGE(TAG, "no saved network: %s", esp_err_to_name(e)); free(k); return; }
    const net_saved_t *s = &k->s[0];
    wifi_config_t c = { 0 };
    memcpy(c.sta.ssid, s->ssid, strnlen(s->ssid, sizeof c.sta.ssid));
    memcpy(c.sta.password, s->pass, strnlen(s->pass, sizeof c.sta.password));
    c.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    c.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    c.sta.threshold.authmode = s->pass[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    c.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    c.sta.pmf_cfg.capable = true;
    c.sta.owe_enabled = !s->pass[0];
    memset(k, 0, sizeof *k);
    free(k);
    esp_log_level_set("wifi", ESP_LOG_WARN);                 /* it would write the network's name */
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_wifi, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, on_wifi, NULL));
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    cfg.nvs_enable = 0;
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &c));
    memset(&c, 0, sizeof c);
    ESP_ERROR_CHECK(esp_wifi_connect());                     /* with the radio's ordinary pauses, as Tape Deck has it while Bluetooth is on */
}
