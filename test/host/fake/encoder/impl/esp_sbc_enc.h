#pragma once
#include "fake.h"
typedef int esp_sbc_ch_mode_t, esp_sbc_allocation_method_t;
typedef struct { int msbc, ch_mode, allocation_method, sample_rate, bitpool, block_length, sub_bands_num; } esp_sbc_enc_config_t;
#define ESP_SBC_MSBC_ENC_CONFIG_DEFAULT() { .msbc = 1 }
#define ESP_SBC_STD_ENC_CONFIG_DEFAULT() { .msbc = 0 }
esp_audio_err_t esp_sbc_enc_open(void *c, uint32_t n, void **h);
esp_audio_err_t esp_sbc_enc_process(void *h, esp_audio_enc_in_frame_t *i, esp_audio_enc_out_frame_t *o);
esp_audio_err_t esp_sbc_enc_get_frame_size(void *h, int *in, int *out);
void esp_sbc_enc_close(void *h);
