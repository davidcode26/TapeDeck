#pragma once
#include "fake.h"
typedef uint8_t esp_bd_addr_t[6];
enum { ESP_BT_STATUS_SUCCESS, ESP_BT_STATUS_FAIL };
typedef enum { ESP_BT_NON_CONNECTABLE, ESP_BT_CONNECTABLE } esp_bt_connection_mode_t;
typedef enum { ESP_BT_NON_DISCOVERABLE, ESP_BT_LIMITED_DISCOVERABLE, ESP_BT_GENERAL_DISCOVERABLE } esp_bt_discovery_mode_t;
typedef enum { ESP_BT_GAP_DISC_RES_EVT, ESP_BT_GAP_DISC_STATE_CHANGED_EVT, ESP_BT_GAP_AUTH_CMPL_EVT, ESP_BT_GAP_READ_REMOTE_NAME_EVT, ESP_BT_GAP_RMT_SRVCS_EVT } esp_bt_gap_cb_event_t;
enum { ESP_BT_GAP_DISCOVERY_STOPPED, ESP_BT_GAP_DISCOVERY_STARTED, ESP_BT_INQ_MODE_GENERAL_INQUIRY = 0, ESP_BT_SET_COD_ALL = 0 };
enum { ESP_BT_GAP_DEV_PROP_BDNAME = 1, ESP_BT_GAP_DEV_PROP_COD, ESP_BT_GAP_DEV_PROP_RSSI, ESP_BT_GAP_DEV_PROP_EIR };
enum { ESP_BT_EIR_TYPE_SHORT_LOCAL_NAME = 8, ESP_BT_EIR_TYPE_CMPL_LOCAL_NAME };
enum { ESP_BT_COD_SRVC_RENDERING = 0x20, ESP_BT_COD_SRVC_CAPTURING = 0x40, ESP_BT_COD_SRVC_AUDIO = 0x100, ESP_BT_COD_MAJOR_DEV_AV = 4 };
typedef struct { uint32_t minor, major, service; } esp_bt_cod_t;
typedef struct { int type, len; void *val; } esp_bt_gap_dev_prop_t;
typedef struct { uint16_t len; union { uint16_t uuid16; uint32_t uuid32; uint8_t uuid128[16]; } uuid; } esp_bt_uuid_t;
#define ESP_UUID_LEN_16 2
typedef union {
    struct { esp_bd_addr_t bda; int num_prop; esp_bt_gap_dev_prop_t *prop; } disc_res;
    struct { int state; } disc_st_chg;
    struct { esp_bd_addr_t bda; int stat; } auth_cmpl;
    struct { esp_bd_addr_t bda; int stat; uint8_t rmt_name[249]; } read_rmt_name;
    struct { esp_bd_addr_t bda; int stat; int num_uuids; esp_bt_uuid_t *uuid_list; } rmt_srvcs;
} esp_bt_gap_cb_param_t;
esp_err_t esp_bt_gap_register_callback(void (*cb)(esp_bt_gap_cb_event_t, esp_bt_gap_cb_param_t *));
esp_err_t esp_bt_gap_set_scan_mode(esp_bt_connection_mode_t c, esp_bt_discovery_mode_t d);
esp_err_t esp_bt_gap_read_remote_name(esp_bd_addr_t a);
esp_err_t esp_bt_gap_get_remote_services(esp_bd_addr_t a);
esp_err_t esp_bt_gap_remove_bond_device(esp_bd_addr_t a);
#define esp_bt_gap_set_device_name(n) ((void)(n))
#define esp_bt_gap_set_cod(c, m) ((void)(c))
#define esp_bt_gap_cancel_discovery() 0
#define esp_bt_gap_start_discovery(m, l, n) ((void)(l), 0)
#define esp_bt_gap_get_cod_srvc(c) ((c) >> 13)
#define esp_bt_gap_get_cod_major_dev(c) (((c) >> 8) & 31)
#define esp_bt_gap_resolve_eir_data(d, t, l) ((uint8_t *)NULL)
