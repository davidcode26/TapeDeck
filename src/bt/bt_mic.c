#include "bt/bt_mic.h"
#include "bt/bt_core.h"
#include "bt/bt_source.h"
#include "app/app_events.h"
#include "audio/hfp_pcm.h"
#include "encoder/impl/esp_sbc_enc.h"
#include "esp_gap_bt_api.h"
#include "esp_hf_ag_api.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <string.h>

static const char *TAG = "bt_mic";

#define MSBC_LEN 57

/* The profile comes and goes with the source, and both take a while: s_want is what we'd like,
 * s_prof how far the stack is. Start and stop come from the app, events from the Bluetooth task; s_lock
 * keeps them apart. Events of a call already stopped can still arrive: they count only while P_ON. */
static SemaphoreHandle_t s_lock;
static _Atomic enum { P_OFF, P_STARTING, P_ON, P_STOPPING } s_prof;
static _Atomic bool s_want, s_ready, s_told;
static bool    s_slc;
static uint8_t s_bda[6];
static hp_t   *s_hp;                        /* made once and kept: the Bluetooth task may still be using it */
static uint8_t s_silence[MSBC_LEN];
static bool    s_wide;

static void tell(td_bt_mic_t what)
{
    if (!s_want || s_told) return;
    if (what != TD_BT_MIC_READY) s_told = true;             /* one goodbye is enough */
    td_post(TD_EVT_BT_MIC, &what, sizeof what);
}

/* sound from the headset; it gets as much silence back, which keeps the call alive */
static void data_cb(esp_hf_sync_conn_hdl_t call, esp_hf_audio_buff_t *b, bool bad)
{
    if (s_ready) {
        hp_put(s_hp, b->data, b->data_len, bad);
        uint16_t n = s_wide ? MSBC_LEN : b->data_len;
        esp_hf_audio_buff_t *o = n ? esp_hf_ag_audio_buff_alloc(n) : NULL;
        if (o) {
            if (s_wide) memcpy(o->data, s_silence, n); else memset(o->data, 0, n);
            o->data_len = n;
            if (esp_hf_ag_audio_data_send(call, o) != ESP_OK) esp_hf_ag_audio_buff_free(o);
        }
    }
    esp_hf_ag_audio_buff_free(b);
}

static void on_event(esp_hf_cb_event_t ev, esp_hf_cb_param_t *p)
{
    switch (ev) {
    case ESP_HF_PROF_STATE_EVT:
        if (p->prof_stat.state == ESP_HF_INIT_SUCCESS || p->prof_stat.state == ESP_HF_INIT_ALREADY) {
            s_prof = P_ON;
            if (s_want) { esp_hf_ag_register_audio_data_callback(data_cb); esp_hf_ag_slc_connect(s_bda); }
            else { s_prof = P_STOPPING; esp_hf_ag_deinit(); }
        } else {
            bool failed = s_prof == P_STARTING;
            s_prof = P_OFF;
            if (failed) tell(TD_BT_MIC_FAILED);
            else if (s_want) { s_prof = P_STARTING; esp_hf_ag_init(); }     /* asked for again meanwhile */
        }
        break;
    case ESP_HF_CONNECTION_STATE_EVT:
        if (s_prof != P_ON) break;
        if (memcmp(p->conn_stat.remote_bda, s_bda, 6)) {                     /* another one that has paired once */
            if (p->conn_stat.state == ESP_HF_CONNECTION_STATE_SLC_CONNECTED) esp_hf_ag_slc_disconnect(p->conn_stat.remote_bda);
            break;
        }
        if (p->conn_stat.state == ESP_HF_CONNECTION_STATE_SLC_CONNECTED) {
            s_slc = true;
            if (s_want) esp_hf_ag_audio_connect(s_bda);
        } else if (p->conn_stat.state == ESP_HF_CONNECTION_STATE_DISCONNECTED) {
            bool was = s_ready;
            s_slc = s_ready = false;
            tell(was ? TD_BT_MIC_LOST : TD_BT_MIC_FAILED);
        }
        break;
    case ESP_HF_AUDIO_STATE_EVT:
        if (s_prof != P_ON || !s_want || memcmp(p->audio_stat.remote_addr, s_bda, 6)) break;
        if (p->audio_stat.state == ESP_HF_AUDIO_STATE_CONNECTED || p->audio_stat.state == ESP_HF_AUDIO_STATE_CONNECTED_MSBC) {
            s_wide = p->audio_stat.state == ESP_HF_AUDIO_STATE_CONNECTED_MSBC;
            ESP_LOGI(TAG, "headset microphone on, %s", s_wide ? "mSBC 16 kHz" : "8 kHz");
            hp_begin(s_hp, s_wide);
            s_ready = true;
            tell(TD_BT_MIC_READY);
        } else if (p->audio_stat.state == ESP_HF_AUDIO_STATE_DISCONNECTED) {
            bool was = s_ready;
            s_ready = false;
            tell(was ? TD_BT_MIC_LOST : TD_BT_MIC_FAILED);
        }
        break;
    /* things a headset asks a phone: there is a network, and no call */
    case ESP_HF_CIND_RESPONSE_EVT:
        esp_hf_ag_cind_response(p->cind_rep.remote_addr, ESP_HF_CALL_STATUS_NO_CALLS, ESP_HF_CALL_SETUP_STATUS_IDLE,
                                ESP_HF_NETWORK_STATE_AVAILABLE, 4, ESP_HF_ROAMING_STATUS_INACTIVE, 5, ESP_HF_CALL_HELD_STATUS_NONE);
        break;
    case ESP_HF_COPS_RESPONSE_EVT:
        esp_hf_ag_cops_response(p->cops_rep.remote_addr, "Tape Deck");
        break;
    case ESP_HF_CLCC_RESPONSE_EVT:          /* index 0: the end of an empty list */
        esp_hf_ag_clcc_response(p->clcc_rep.remote_addr, 0, 0, 0, 0, 0, NULL, ESP_HF_CALL_ADDR_TYPE_UNKNOWN);
        break;
    case ESP_HF_UNAT_RESPONSE_EVT:
        esp_hf_ag_unknown_at_send(p->unat_rep.remote_addr, NULL);           /* ERROR */
        break;
    case ESP_HF_DIAL_EVT:
        esp_hf_ag_cmee_send(p->out_call.remote_addr, ESP_HF_AT_RESPONSE_CODE_ERR, ESP_HF_CME_AG_FAILURE);
        break;
    default:
        break;
    }
}

static void hf_cb(esp_hf_cb_event_t ev, esp_hf_cb_param_t *p)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    on_event(ev, p);
    xSemaphoreGive(s_lock);
}

static bool make_silence(void)
{
    static bool done;
    if (done) return true;
    esp_sbc_enc_config_t c = ESP_SBC_MSBC_ENC_CONFIG_DEFAULT();
    void *e = NULL;
    static int16_t pcm[120];
    if (esp_sbc_enc_open(&c, sizeof c, &e) != ESP_AUDIO_ERR_OK) return false;
    esp_audio_enc_in_frame_t in = { .buffer = (uint8_t *)pcm, .len = sizeof pcm };
    esp_audio_enc_out_frame_t out = { .buffer = s_silence, .len = sizeof s_silence };
    done = esp_sbc_enc_process(e, &in, &out) == ESP_AUDIO_ERR_OK && out.encoded_bytes == MSBC_LEN;
    esp_sbc_enc_close(e);
    return done;
}

bool bt_mic_known(void) { uint8_t b[6]; return bt_source_headset(b, NULL, 0); }

esp_err_t bt_mic_start(void)
{
    if (s_want) return ESP_OK;
    if (!bt_source_headset(s_bda, NULL, 0) || bt_core_init() != ESP_OK) return ESP_ERR_NOT_FOUND;
    if (!s_hp && !(s_hp = hp_create())) return ESP_ERR_NO_MEM;
    if (!make_silence()) return ESP_FAIL;
    if (!s_lock && !(s_lock = xSemaphoreCreateMutex())) return ESP_ERR_NO_MEM;
    esp_err_t err = ESP_OK;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_ready = s_told = false;
    s_want = true;
    /* still stopping from last time: its last event starts it again */
    if (s_prof == P_OFF) {
        s_prof = P_STARTING;
        esp_hf_ag_register_callback(hf_cb);
        if (esp_hf_ag_init() != ESP_OK) { s_prof = P_OFF; s_want = false; err = ESP_FAIL; }
    }
    xSemaphoreGive(s_lock);
    return err;
}

void bt_mic_stop(void)
{
    if (!s_want) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_want = false;
    bool call = s_ready;
    s_ready = false;
    if (s_prof == P_ON) {                   /* still starting: the init event sees s_want and turns back */
        if (call) esp_hf_ag_audio_disconnect(s_bda);
        if (s_slc) esp_hf_ag_slc_disconnect(s_bda);
        s_slc = false;
        s_prof = P_STOPPING;
        esp_hf_ag_deinit();
    }
    xSemaphoreGive(s_lock);
}

bool bt_mic_ready(void) { return s_ready; }

void bt_mic_set_level(bool automatic, int level)
{
    if (s_hp || (s_hp = hp_create())) hp_set_level(s_hp, automatic, level);
}

esp_err_t bt_mic_read(int16_t *out, size_t frames, bool *clipped)
{
    if (!s_ready) { vTaskDelay(pdMS_TO_TICKS(20)); return ESP_ERR_NOT_FINISHED; }
    return hp_read(s_hp, out, frames, clipped);
}
