#include "bt/bt_core.h"
#include "esp_bt.h"
#include "esp_bt_main.h"
#include "esp_gap_bt_api.h"
#include "esp_log.h"

#if !CONFIG_BTDM_CTRL_MODE_BTDM || !CONFIG_BT_CTRL_BR_EDR_MAX_SYNC_CONN
#error "The Bluetooth controller must run in dual mode with a call channel: see sdkconfig.defaults, delete sdkconfig.<board> to apply it"
#endif

static const char *TAG = "bt_core";
static bool s_up;

esp_err_t bt_core_init(void)
{
    if (s_up) return ESP_OK;
    esp_bt_controller_config_t cfg = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
    esp_err_t err = esp_bt_controller_init(&cfg);
    if (err != ESP_OK) { ESP_LOGE(TAG, "controller init: %s", esp_err_to_name(err)); return err; }
    /* Dual mode: BR/EDR for A2DP/AVRCP, BLE for LE Audio (LC3) capture. */
    if ((err = esp_bt_controller_enable(ESP_BT_MODE_BTDM)) != ESP_OK) return err;
    if ((err = esp_bluedroid_init()) != ESP_OK) return err;
    if ((err = esp_bluedroid_enable()) != ESP_OK) return err;

    /* Secure Simple Pairing, "just works" — the deck has no keypad. */
    esp_bt_sp_param_t param = ESP_BT_SP_IOCAP_MODE;
    esp_bt_io_cap_t iocap = ESP_BT_IO_CAP_NONE;
    esp_bt_gap_set_security_param(param, &iocap, sizeof(iocap));

    s_up = true;
    ESP_LOGI(TAG, "Bluetooth dual-mode up");
    return ESP_OK;
}
