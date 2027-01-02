#pragma once
/* The parts of Espressif's AVRCP controller that src/bt/bt_sink.c uses. */
#include "esp_gap_bt_api.h"
typedef enum { ESP_AVRC_CT_CHANGE_NOTIFY_EVT, ESP_AVRC_CT_CONNECTION_STATE_EVT, ESP_AVRC_CT_COVER_ART_DATA_EVT, ESP_AVRC_CT_COVER_ART_STATE_EVT, ESP_AVRC_CT_METADATA_RSP_EVT, ESP_AVRC_CT_REMOTE_FEATURES_EVT, ESP_AVRC_CT_PLAY_STATUS_RSP_EVT } esp_avrc_ct_cb_event_t;
enum { ESP_AVRC_MD_ATTR_ALBUM = 1 << 0, ESP_AVRC_MD_ATTR_ARTIST = 1 << 1, ESP_AVRC_MD_ATTR_COVER_ART = 1 << 2, ESP_AVRC_MD_ATTR_GENRE = 1 << 3, ESP_AVRC_MD_ATTR_NUM_TRACKS = 1 << 4, ESP_AVRC_MD_ATTR_PLAYING_TIME = 1 << 5, ESP_AVRC_MD_ATTR_TITLE = 1 << 6, ESP_AVRC_MD_ATTR_TRACK_NUM = 1 << 7 };
enum { ESP_AVRC_NONE, ESP_AVRC_CA_MTU_MAX, ESP_AVRC_COVER_ART_CONNECTED, ESP_AVRC_FEAT_FLAG_TG_COVER_ART, ESP_AVRC_PT_CMD_BACKWARD, ESP_AVRC_PT_CMD_FORWARD, ESP_AVRC_PT_CMD_PLAY, ESP_AVRC_PT_CMD_STATE_PRESSED, ESP_AVRC_PT_CMD_STATE_RELEASED, ESP_AVRC_RN_PLAY_POS_CHANGED, ESP_AVRC_RN_TRACK_CHANGE, ESP_AVRC_RN_PLAY_STATUS_CHANGE };
enum { ESP_AVRC_PLAYBACK_STOPPED, ESP_AVRC_PLAYBACK_PLAYING, ESP_AVRC_PLAYBACK_PAUSED };
typedef union {
    struct { bool connected; esp_bd_addr_t remote_bda; } conn_stat;
    struct { uint32_t tg_feat_flag; } rmt_feats;
    struct { int state; } cover_art_state;
    struct { int attr_id, attr_length; uint8_t *attr_text; } meta_rsp;
    struct { int event_id; union { uint32_t play_pos; int playback; } event_parameter; } change_ntf;
    struct { uint32_t song_length, song_position; int play_status; } play_status_rsp;
    struct { int status; bool final; uint16_t data_len; uint8_t *p_data; } cover_art_data;
} esp_avrc_ct_cb_param_t;
esp_err_t esp_avrc_ct_register_callback(void (*cb)(esp_avrc_ct_cb_event_t, esp_avrc_ct_cb_param_t *));
#define esp_avrc_ct_init() 0
#define esp_avrc_ct_deinit() 0
esp_err_t esp_avrc_ct_send_metadata_cmd(uint8_t tl, uint8_t mask);
esp_err_t esp_avrc_ct_send_get_play_status_cmd(uint8_t tl);
#define esp_avrc_ct_send_register_notification_cmd(t, e, p) ((void)(t))
#define esp_avrc_ct_send_passthrough_cmd(t, k, s) ((void)(t), (void)(k))
#define esp_avrc_ct_cover_art_connect(m) 0
#define esp_avrc_ct_cover_art_disconnect() 0
esp_err_t esp_avrc_ct_cover_art_get_linked_thumbnail(uint8_t *h);
esp_err_t esp_avrc_ct_cover_art_get_image_properties(uint8_t *h);
esp_err_t esp_avrc_ct_cover_art_get_image(uint8_t *h, uint8_t *d, uint16_t n);

/* and of its target, with which the deck offers a phone a volume control */
typedef enum { ESP_AVRC_TG_SET_ABSOLUTE_VOLUME_CMD_EVT = 3, ESP_AVRC_TG_REGISTER_NOTIFICATION_EVT = 4 } esp_avrc_tg_cb_event_t;
enum { ESP_AVRC_RN_VOLUME_CHANGE = 0x0d, ESP_AVRC_RN_RSP_INTERIM = 13, ESP_AVRC_RN_RSP_CHANGED = 15, ESP_AVRC_BIT_MASK_OP_SET = 1 };
typedef union { struct { uint8_t volume; } set_abs_vol; struct { uint8_t event_id; uint32_t event_parameter; } reg_ntf; } esp_avrc_tg_cb_param_t;
typedef union { uint8_t volume; } esp_avrc_rn_param_t;
typedef struct { uint16_t bits; } esp_avrc_rn_evt_cap_mask_t;
void esp_avrc_tg_register_callback(void (*cb)(esp_avrc_tg_cb_event_t, esp_avrc_tg_cb_param_t *));
#define esp_avrc_tg_init() 0
#define esp_avrc_tg_deinit() 0
#define esp_avrc_rn_evt_bit_mask_operation(op, evs, e) ((void)(evs))
#define esp_avrc_tg_set_rn_evt_cap(evs) ((void)(evs))
void esp_avrc_tg_send_rn_rsp(int event, int rsp, const esp_avrc_rn_param_t *p);
