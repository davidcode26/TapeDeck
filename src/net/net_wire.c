#include "net/net_wire.h"
#ifdef TAPEDECK_BOARD_COREBOARD1
#include "esp_check.h"
#include "esp_eth.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

/* The chip's own Ethernet and a Motorcomm YT8531 beside it, over RGMII. All pins are those that ESP-IDF has for this chip
 * (ETH_ESP32_EMAC_DEFAULT_CONFIG: GPIO 5, 6 and 8 to 19); this one is the board's */
#define PIN_RESET 7
#define LOOK_MS   500                       /* how often the link is looked at */
#define MORE_MS   2500                      /* after the driver's own 4 s for the two ends to agree: a gigabit link can take longer */

static const char *TAG = "ethernet";
static wire_cb_t s_cb;
static SemaphoreHandle_t s_in;

static void on_eth(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    static bool in;                         /* an address is said to be lost only minutes after the cable went */
    uint32_t ip = 0;
    if (base == ETH_EVENT && id == ETHERNET_EVENT_CONNECTED) in = true;
    else if (base == ETH_EVENT && (id == ETHERNET_EVENT_DISCONNECTED || id == ETHERNET_EVENT_STOP)) in = false;
    else if (base == IP_EVENT && id == IP_EVENT_ETH_GOT_IP) ip = ((const ip_event_got_ip_t *)data)->ip_info.ip.addr;
    else if (base != IP_EVENT || id != IP_EVENT_ETH_LOST_IP) return;
    s_cb(in, in ? ip : 0);
    if (in) xSemaphoreGive(s_in);
}

static esp_err_t ext(esp_eth_handle_t h, uint32_t reg, uint32_t clear, uint32_t set)       /* one of the YT8531's extended registers */
{
    uint32_t v = reg;
    esp_eth_phy_reg_rw_data_t at = { .reg_addr = 0x1E, .reg_value_p = &v }, val = { .reg_addr = 0x1F, .reg_value_p = &v };
    ESP_RETURN_ON_ERROR(esp_eth_ioctl(h, ETH_CMD_WRITE_PHY_REG, &at), TAG, "register %x", (unsigned)reg);
    ESP_RETURN_ON_ERROR(esp_eth_ioctl(h, ETH_CMD_READ_PHY_REG, &val), TAG, "register %x", (unsigned)reg);
    v = (v & ~clear) | set;
    return esp_eth_ioctl(h, ETH_CMD_WRITE_PHY_REG, &val);
}
/* What the general driver doesn't know about this one, as in ESP-IDF's examples/ethernet/basic: a reset leaves it not agreeing on a
 * speed with the other end, and RGMII wants its clocks 2 ns late, both ways */
static esp_err_t yt8531(esp_eth_handle_t h)
{
    bool agree = true;
    ESP_RETURN_ON_ERROR(esp_eth_ioctl(h, ETH_CMD_S_AUTONEGO, &agree), TAG, "negotiation");
    ESP_RETURN_ON_ERROR(ext(h, 0xA001, 0, 1u << 8), TAG, "receive clock");
    return ext(h, 0xA003, 0xFF, 13u << 4 | 13u);                            /* 13 steps of 150 ps, for gigabit and for the slower ones */
}

static esp_err_t start(void)
{
    const size_t before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    eth_mac_config_t mc = ETH_MAC_DEFAULT_CONFIG();
    eth_phy_config_t pc = ETH_PHY_DEFAULT_CONFIG();
    eth_esp32_emac_config_t ec = ETH_ESP32_EMAC_DEFAULT_CONFIG();
    pc.phy_addr = ESP_ETH_PHY_ADDR_AUTO;
    pc.reset_gpio_num = PIN_RESET;
    esp_eth_mac_t *mac = esp_eth_mac_new_esp32(&ec, &mc);
    esp_eth_phy_t *phy = mac ? esp_eth_phy_new_generic(&pc) : NULL;
    esp_eth_handle_t h = NULL;
    esp_eth_netif_glue_handle_t glue = NULL;
    esp_netif_t *n = NULL;
    esp_err_t e = ESP_FAIL;                 /* the log has why */
    if (phy) {
        esp_eth_config_t c = ETH_DEFAULT_CONFIG(mac, phy);
        c.check_link_period_ms = LOOK_MS;
        e = esp_eth_driver_install(&c, &h);
    }
    if (e == ESP_OK) e = yt8531(h);
    if (e == ESP_OK) {
        const esp_netif_config_t nc = ESP_NETIF_DEFAULT_ETH();
        e = (n = esp_netif_new(&nc)) && (glue = esp_eth_new_netif_glue(h)) ? esp_netif_attach(n, glue) : ESP_ERR_NO_MEM;
    }
    if (e == ESP_OK) e = esp_event_handler_register(ETH_EVENT, ESP_EVENT_ANY_ID, on_eth, NULL);
    if (e == ESP_OK) e = esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, on_eth, NULL);
    const int kb = (int)(before - heap_caps_get_free_size(MALLOC_CAP_INTERNAL)) / 1024;       /* now: the next step takes seconds, and others come up meanwhile */
    if (e == ESP_OK && (e = esp_eth_start(h)) == ESP_OK) { ESP_LOGI(TAG, "on: takes %d KB of internal memory", kb); return ESP_OK; }
    /* its memory is the chip's own, and there is none to waste: all of it goes back */
    esp_event_handler_unregister(ETH_EVENT, ESP_EVENT_ANY_ID, on_eth);
    esp_event_handler_unregister(IP_EVENT, ESP_EVENT_ANY_ID, on_eth);
    if (h) esp_eth_stop(h);
    if (glue) esp_eth_del_netif_glue(glue);
    if (n) esp_netif_destroy(n);
    if (h && esp_eth_driver_uninstall(h) != ESP_OK) return e;               /* still in use: better kept than freed */
    if (phy) phy->del(phy);
    if (mac) mac->del(mac);
    return e;
}

void net_wire_start(wire_cb_t cb)
{
    if (!(s_in = xSemaphoreCreateBinary())) return;
    s_cb = cb;
    const esp_err_t e = start();
    if (e != ESP_OK) { ESP_LOGE(TAG, "didn't start: %s", esp_err_to_name(e)); return; }
    const bool in = xSemaphoreTake(s_in, pdMS_TO_TICKS(MORE_MS)) == pdTRUE;
    ESP_LOGI(TAG, "%s", in ? "the cable is in" : "no cable");
}
#endif
