#pragma once
/* The parts of Espressif's A2DP that src/bt/bt_sink.c and bt_source.c use; test_bt_link.c plays the phones and speakers. */
#include "esp_gap_bt_api.h"
typedef uint16_t esp_a2d_conn_hdl_t;
typedef enum { ESP_A2D_AUDIO_CFG_EVT, ESP_A2D_AUDIO_STATE_EVT, ESP_A2D_CONNECTION_STATE_EVT, ESP_A2D_MEDIA_CTRL_ACK_EVT, ESP_A2D_PROF_STATE_EVT, ESP_A2D_REPORT_SNK_ALL_CODEC_CAPS_EVT, ESP_A2D_REPORT_SNK_CODEC_CAPS_EVT, ESP_A2D_REPORT_SNK_DELAY_VALUE_EVT } esp_a2d_cb_event_t;
typedef enum { ESP_A2D_CONNECTION_STATE_DISCONNECTED, ESP_A2D_CONNECTION_STATE_CONNECTING, ESP_A2D_CONNECTION_STATE_CONNECTED } esp_a2d_connection_state_t;
typedef enum { ESP_A2D_DISC_RSN_NORMAL, ESP_A2D_DISC_RSN_ABNORMAL } esp_a2d_disc_rsn_t;
enum { ESP_A2D_AUDIO_STATE_SUSPEND, ESP_A2D_AUDIO_STATE_STARTED };
enum { ESP_A2D_MCT_SBC = 0, ESP_A2D_MCT_M12 = 1, ESP_A2D_MCT_M24 = 2, ESP_A2D_MCT_ATRAC = 4, ESP_A2D_MCT_NON_A2DP = 0xff };
typedef enum { ESP_A2D_MEDIA_CTRL_NONE, ESP_A2D_MEDIA_CTRL_CHECK_SRC_RDY, ESP_A2D_MEDIA_CTRL_START, ESP_A2D_MEDIA_CTRL_SUSPEND } esp_a2d_media_ctrl_t;
enum { ESP_A2D_MEDIA_CTRL_ACK_SUCCESS };
enum { ESP_A2D_DEINIT_SUCCESS, ESP_A2D_INIT_SUCCESS };
#define ESP_A2D_M24_CIE_BR1_MSK 0x7F
#define ESP_A2D_M24_CIE_CH_1 0x08
#define ESP_A2D_M24_CIE_CH_2 0x04
#define ESP_A2D_M24_CIE_OBJ_TYPE_2_AAC_LC 0x40
#define ESP_A2D_M24_CIE_OBJ_TYPE_4_AAC_LC 0x20
#define ESP_A2D_M24_CIE_SF1_44K 0x01
#define ESP_A2D_M24_CIE_SF2_48K 0x08
#define ESP_A2D_M24_CIE_VBR_SUPPORT 0x1
#define ESP_A2D_MAX_SEPS CONFIG_BT_A2DP_SEP_NUM_MAX
#define ESP_A2D_SBC_CIE_ALLOC_MTHD_LOUDNESS 0x1
#define ESP_A2D_SBC_CIE_ALLOC_MTHD_SNR 0x2
#define ESP_A2D_SBC_CIE_BLOCK_LEN_12 0x2
#define ESP_A2D_SBC_CIE_BLOCK_LEN_16 0x1
#define ESP_A2D_SBC_CIE_BLOCK_LEN_4 0x8
#define ESP_A2D_SBC_CIE_BLOCK_LEN_8 0x4
#define ESP_A2D_SBC_CIE_CH_MODE_DUAL_CHANNEL 0x4
#define ESP_A2D_SBC_CIE_CH_MODE_JOINT_STEREO 0x1
#define ESP_A2D_SBC_CIE_CH_MODE_MONO 0x8
#define ESP_A2D_SBC_CIE_CH_MODE_STEREO 0x2
#define ESP_A2D_SBC_CIE_NUM_SUBBANDS_4 0x2
#define ESP_A2D_SBC_CIE_NUM_SUBBANDS_8 0x1
#define ESP_A2D_SBC_CIE_SF_32K 0x4
#define ESP_A2D_SBC_CIE_SF_44K 0x2
#define ESP_A2D_SBC_CIE_SF_48K 0x1
typedef struct { uint8_t samp_freq, ch_mode, block_len, num_subbands, alloc_mthd, min_bitpool, max_bitpool; } esp_a2d_cie_sbc_t;
typedef struct { uint8_t drc, obj_type, samp_freq1, samp_freq2, ch, vbr, br1, br2, br3; } esp_a2d_cie_m24_t;
typedef struct { uint8_t type; union { esp_a2d_cie_sbc_t sbc_info; esp_a2d_cie_m24_t m24_info; } cie; } esp_a2d_mcc_t;
typedef struct { uint16_t number_frame, data_len; uint32_t timestamp; uint8_t *data; } esp_a2d_audio_buff_t;
typedef union {
    struct { esp_a2d_connection_state_t state; esp_bd_addr_t remote_bda; esp_a2d_conn_hdl_t conn_hdl; uint16_t audio_mtu; esp_a2d_disc_rsn_t disc_rsn; } conn_stat;
    struct { int state; } audio_stat;
    struct { esp_a2d_mcc_t mcc; } audio_cfg;
    struct { int init_state; } a2d_prof_stat;
    struct { esp_a2d_media_ctrl_t cmd; int status; } media_ctrl_stat;
    struct { int sep_num; struct { esp_a2d_mcc_t mcc; } sep_mcc[4]; } a2d_report_snk_all_codec_caps_stat;
    struct { esp_a2d_conn_hdl_t conn_hdl; esp_a2d_mcc_t mcc; } a2d_report_snk_codec_caps_stat;
    struct a2d_report_delay_stat_param { uint16_t delay_value; } a2d_report_delay_value_stat;
} esp_a2d_cb_param_t;
typedef void (*esp_a2d_cb_t)(esp_a2d_cb_event_t, esp_a2d_cb_param_t *);
typedef void (*esp_a2d_data_cb_t)(esp_a2d_conn_hdl_t, esp_a2d_audio_buff_t *);
esp_err_t esp_a2d_register_callback(esp_a2d_cb_t cb);
esp_err_t esp_a2d_sink_register_audio_data_callback(esp_a2d_data_cb_t cb);
esp_err_t esp_a2d_sink_init(void);
esp_err_t esp_a2d_sink_deinit(void);
esp_err_t esp_a2d_source_init(void);
esp_err_t esp_a2d_source_deinit(void);
esp_err_t esp_a2d_sink_disconnect(esp_bd_addr_t a);
esp_err_t esp_a2d_sink_connect(esp_bd_addr_t a);      /* the deck calling a phone it knows */
esp_err_t esp_a2d_source_connect(esp_bd_addr_t a);
esp_err_t esp_a2d_source_disconnect(esp_bd_addr_t a);
#define esp_a2d_sink_register_stream_endpoint(n, m) ((void)(m), 0)
#define esp_a2d_source_register_stream_endpoint(n, m) ((void)(m), 0)
#define esp_a2d_source_set_pref_mcc(h, m) ((void)(h), (void)(m), 0)
#define esp_a2d_media_ctrl(c) ((void)(c), 0)
#define esp_a2d_audio_buff_alloc(n) ((esp_a2d_audio_buff_t *)NULL)
#define esp_a2d_audio_buff_free(b) ((void)(b))
#define esp_a2d_source_audio_data_send(h, b) ((void)(b), ESP_FAIL)
