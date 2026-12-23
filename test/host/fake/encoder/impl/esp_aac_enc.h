#pragma once
#include "fake.h"
/* for test_player.c, which plays the encoders too */
typedef struct { int sample_rate, channel, bits_per_sample, bitrate; bool adts_used; } esp_aac_enc_config_t;
#define ESP_AAC_ENC_CONFIG_DEFAULT() { 0 }
esp_audio_err_t esp_aac_enc_open(void *c, uint32_t n, void **h);
esp_audio_err_t esp_aac_enc_process(void *h, esp_audio_enc_in_frame_t *i, esp_audio_enc_out_frame_t *o);
esp_audio_err_t esp_aac_enc_get_frame_size(void *h, int *in, int *out);
void esp_aac_enc_close(void *h);
