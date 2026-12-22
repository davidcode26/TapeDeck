#pragma once
/* The parts of Espressif's hands-free gateway that src/bt/bt_mic.c uses; test_bt_mic.c plays the headset. */
#include "esp_gap_bt_api.h"
typedef uint16_t esp_hf_sync_conn_hdl_t;
typedef struct { uint16_t buff_size, data_len; uint8_t *data; } esp_hf_audio_buff_t;
typedef enum { ESP_HF_CONNECTION_STATE_EVT, ESP_HF_AUDIO_STATE_EVT, ESP_HF_UNAT_RESPONSE_EVT, ESP_HF_CIND_RESPONSE_EVT,
    ESP_HF_COPS_RESPONSE_EVT, ESP_HF_CLCC_RESPONSE_EVT, ESP_HF_DIAL_EVT, ESP_HF_PROF_STATE_EVT } esp_hf_cb_event_t;
enum { ESP_HF_INIT_SUCCESS, ESP_HF_INIT_ALREADY, ESP_HF_INIT_FAIL, ESP_HF_DEINIT_SUCCESS };
enum { ESP_HF_CONNECTION_STATE_DISCONNECTED, ESP_HF_CONNECTION_STATE_CONNECTING, ESP_HF_CONNECTION_STATE_CONNECTED, ESP_HF_CONNECTION_STATE_SLC_CONNECTED };
enum { ESP_HF_AUDIO_STATE_DISCONNECTED, ESP_HF_AUDIO_STATE_CONNECTING, ESP_HF_AUDIO_STATE_CONNECTED, ESP_HF_AUDIO_STATE_CONNECTED_MSBC };
enum { ESP_HF_CALL_STATUS_NO_CALLS, ESP_HF_CALL_SETUP_STATUS_IDLE = 0, ESP_HF_NETWORK_STATE_AVAILABLE = 1, ESP_HF_ROAMING_STATUS_INACTIVE = 0,
    ESP_HF_CALL_HELD_STATUS_NONE = 0, ESP_HF_CALL_ADDR_TYPE_UNKNOWN = 129, ESP_HF_AT_RESPONSE_CODE_ERR = 1, ESP_HF_CME_AG_FAILURE = 0 };
typedef union {
    struct { int state; } prof_stat;
    struct { esp_bd_addr_t remote_bda; int state; } conn_stat;
    struct { esp_bd_addr_t remote_addr; int state; } audio_stat;
    struct { esp_bd_addr_t remote_addr; } cind_rep, cops_rep, clcc_rep, unat_rep, out_call;
} esp_hf_cb_param_t;
esp_err_t esp_hf_ag_register_callback(void (*cb)(esp_hf_cb_event_t, esp_hf_cb_param_t *));
esp_err_t esp_hf_ag_register_audio_data_callback(void (*cb)(esp_hf_sync_conn_hdl_t, esp_hf_audio_buff_t *, bool));
esp_err_t esp_hf_ag_init(void);
esp_err_t esp_hf_ag_deinit(void);
esp_err_t esp_hf_ag_slc_connect(esp_bd_addr_t a);
esp_err_t esp_hf_ag_slc_disconnect(esp_bd_addr_t a);
esp_err_t esp_hf_ag_audio_connect(esp_bd_addr_t a);
esp_err_t esp_hf_ag_audio_disconnect(esp_bd_addr_t a);
esp_hf_audio_buff_t *esp_hf_ag_audio_buff_alloc(uint16_t n);
void esp_hf_ag_audio_buff_free(esp_hf_audio_buff_t *b);
esp_err_t esp_hf_ag_audio_data_send(esp_hf_sync_conn_hdl_t h, esp_hf_audio_buff_t *b);
#define esp_hf_ag_cind_response(...) 0
#define esp_hf_ag_cops_response(...) 0
#define esp_hf_ag_clcc_response(...) 0
#define esp_hf_ag_unknown_at_send(...) 0
#define esp_hf_ag_cmee_send(...) 0
