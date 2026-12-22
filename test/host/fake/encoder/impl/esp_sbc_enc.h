#pragma once
#include "fake.h"
typedef struct { int msbc; } esp_sbc_enc_config_t;
#define ESP_SBC_MSBC_ENC_CONFIG_DEFAULT() { 1 }
esp_audio_err_t esp_sbc_enc_open(void *c, uint32_t n, void **h);
esp_audio_err_t esp_sbc_enc_process(void *h, esp_audio_enc_in_frame_t *i, esp_audio_enc_out_frame_t *o);
void esp_sbc_enc_close(void *h);
