#include "bt/bt_core.h"
#include "board/board.h"
#include "net/net_wifi.h"
#include "esp_bt.h"
#include "esp_bt_main.h"
#include "esp_gap_bt_api.h"
#include "esp_td_pairing.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include <string.h>

#if !CONFIG_BTDM_CTRL_MODE_BTDM || !CONFIG_BT_CTRL_BR_EDR_MAX_SYNC_CONN
#error "The Bluetooth controller must run in dual mode with a call channel: see sdkconfig.defaults, delete sdkconfig.<board> to apply it"
#endif

#define BT_NEEDS (92 * 1024)                  /* free inside the chip. Measured on the Function-CoreBoard-1: it takes 76 KB. With a song on (an MP3 on the deck's own speaker) about 104 are free, and a speaker picked then has to work */
#define BT_PIECE (32 * 1024)

static const char *TAG = "bt_core";
static _Atomic bool s_up;
static uint32_t s_starts;

esp_err_t bt_core_init(void);

/* every pairing key the stack keeps, also of one that never got as far as the deck's own list */
int bt_core_forget_all(void)
{
    if (bt_core_init() != ESP_OK) return -1;
    esp_bd_addr_t list[15];
    int n = 15;
    if (esp_bt_gap_get_bond_device_list(&n, list) != ESP_OK) return -1;
    for (int i = 0; i < n; i++) esp_bt_gap_remove_bond_device(list[i]);
    return n;
}

/* While a phone is recorded the radio doesn't doze between its packets: to see whether that is what loses an iPad 5 to 40 s after it begins to
 * play. What the deck has to send back doesn't get out then. Espressif's example, which never dozes, held the same iPad for 4 minutes, and with
 * Wi-Fi on for 90 s (tools/bt_sink_demo). The controller is told when it starts, so if it is on the other way it is switched off here. Not by
 * leaving out CONFIG_BT_CTRL_SLEEP_ENABLE, without which the start stops the deck; tools/bt_patch has ESP-IDF start it that way. Awake, it keeps the processor from sleeping as well */
#ifdef CONFIG_BT_CTRL_SLEEP_ENABLE
extern uint16_t BTM_GetNumAclLinks(void);
static bool s_may_doze = true, s_dozes = true;
bool bt_core_dozes(void) { return !s_up || s_dozes; }
void bt_core_doze(bool may)
{
    s_may_doze = may;
    if (!s_up || s_dozes == may) return;
    /* its links first: the controller hung when one closed while something else began */
    for (int i = 0; BTM_GetNumAclLinks(); i++) {
        if (i == 60) { ESP_LOGW(TAG, "a link is still open: the radio goes on %s", s_dozes ? "dozing" : "without dozing"); return; }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    bt_core_down();
}
#else
bool bt_core_dozes(void) { return true; }
void bt_core_doze(bool may) { (void)may; }
#endif

esp_err_t bt_core_init(void)
{
    if (s_up) return ESP_OK;
    /* The controller takes its memory inside the chip, and where it finds too little, its own way out reads what was never
     * there (a crash in its library, seen with 54 KB free, 25 KB in one piece): it isn't started then */
    const size_t free0 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL), piece0 = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
    if (free0 < BT_NEEDS || piece0 < BT_PIECE) {
        ESP_LOGW(TAG, "no Bluetooth: %u KB of internal memory free, %u KB in one piece", (unsigned)(free0 / 1024), (unsigned)(piece0 / 1024));
        return ESP_ERR_NO_MEM;
    }
    esp_bt_controller_config_t cfg = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
#ifdef CONFIG_BT_CTRL_SLEEP_ENABLE
    cfg.btdm.sleep_en = cfg.ble.sleep_en = s_may_doze;
    s_dozes = s_may_doze;
    ESP_LOGI(TAG, "between its packets the radio %s", s_dozes ? "dozes" : "stays awake");
#endif
    net_beside_bt(true);
    esp_err_t err = esp_bt_controller_init(&cfg);
    if (err != ESP_OK) { ESP_LOGE(TAG, "controller init: %s", esp_err_to_name(err)); net_beside_bt(false); return err; }
    /* Dual mode: BR/EDR for A2DP/AVRCP, BLE for LE Audio (LC3) capture. */
    if ((err = esp_bt_controller_enable(ESP_BT_MODE_BTDM)) != ESP_OK) {
        ESP_LOGE(TAG, "controller on: %s", esp_err_to_name(err));
        esp_bt_controller_deinit();                   /* or it keeps all it took */
        net_beside_bt(false);
        return err;
    }
    if ((err = esp_bluedroid_init()) != ESP_OK) return err;
    if ((err = esp_bluedroid_enable()) != ESP_OK) return err;

    /* Secure Simple Pairing, "just works" — the deck has no keypad. */
    esp_bt_sp_param_t param = ESP_BT_SP_IOCAP_MODE;
    esp_bt_io_cap_t iocap = ESP_BT_IO_CAP_NONE;
    esp_bt_gap_set_security_param(param, &iocap, sizeof(iocap));

    esp_td_pairing(false, NULL);                      /* nobody new, until the user says so */
#ifdef TAPEDECK_BOARD_COREBOARD1
    /* Not on the ESP32-S31: once its controller is told a least key length, it never answers "encrypt this
     * link" (no result, no error, no timeout), with a stored key or a new one, and no speaker connects.
     * Seen with a soundcore Boom 2 Plus on 2026-12-30; without the demand the link encrypts in 15 ms.
     * The gap this leaves: a link can be talked down to a short key by someone within radio range. */
    ESP_LOGW(TAG, "no least key length is asked for on this board");
#else
    if (esp_bt_gap_set_min_enc_key_size(16) != ESP_OK) ESP_LOGW(TAG, "short keys stay allowed");
#endif

    s_up = true;
    s_starts++;
    ESP_LOGI(TAG, "Bluetooth dual-mode up: took %d KB of internal memory, %u KB left", (int)(free0 - heap_caps_get_free_size(MALLOC_CAP_INTERNAL)) / 1024,
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
    return ESP_OK;
}

void bt_core_forget(const uint8_t bda[6])
{
    esp_bd_addr_t a;
    memcpy(a, bda, 6);
    if (bt_core_init() == ESP_OK) esp_bt_gap_remove_bond_device(a);       /* hangs up too */
}

bool bt_core_up(void) { return s_up; }
uint32_t bt_core_starts(void) { return s_starts; }

void bt_core_down(void)
{
    if (!s_up) return;
    s_up = false;
    esp_err_t e = esp_bluedroid_disable();
    if (e == ESP_OK) e = esp_bluedroid_deinit();
    if (e == ESP_OK) e = esp_bt_controller_disable();
    if (e == ESP_OK) e = esp_bt_controller_deinit();
    if (e == ESP_OK) net_beside_bt(false);
    ESP_LOGI(TAG, "Bluetooth off: %s, %u KB of internal memory free", esp_err_to_name(e), (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
}
