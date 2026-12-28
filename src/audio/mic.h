#pragma once
/*
 * The two on-board microphones, or one on USB (audio/usb_mic) or in a Bluetooth headset (bt/bt_mic): 48 kHz stereo to the level meters, and to
 * the recorder while it runs (16 kHz mono with noise reduction on). Between mic_start and mic_stop the deck sounds are silent (they would be recorded) and
 * the speaker amplifier is off.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "audiofiles/wav_file.h"

#define MIC_LEVELS 12                       /* 0..11: 3.5 dB to 36.5 dB of preamp gain, 3 dB apart */

typedef enum { MIC_BOARD, MIC_USB, MIC_HEADSET } mic_src_t;
/* raw_max_rate (USB only): nothing is done to the sound, and the recorder gets it as mic_raw_format says,
 * at the highest rate up to this one. 0: the usual 48 kHz stereo. */
esp_err_t mic_start(mic_src_t src, uint32_t raw_max_rate);
wav_fmt_t mic_raw_format(void);
void      mic_stop(void);
/* The on-board microphones for audio/ear: 48 kHz stereo to tap, from the microphones' task, and nothing to the meters or the recorder.
 * Not while they are used, and mic_start takes them away, as the speaker does with mic_ear(NULL). NULL: no more */
typedef void (*mic_tap_t)(const int16_t *pcm, size_t frames);
esp_err_t mic_ear(mic_tap_t tap);
bool      mic_ear_on(void);
uint32_t  mic_late_ms(void);                /* so long after it was in the room the ear is given a sound, about */
/* automatic: the codec chip (others: audio/usb_pcm) rides the gain. Otherwise it stays at `level`. Works while running. */
void      mic_set_level(bool automatic, int level);
/* Noise reduction for speech (soundkit/denoise): the recorder then gets 16 kHz mono. Not while a tape runs. */
void      mic_set_voice(bool on);
bool      mic_clipped(void);                /* true once after the input hit full scale */
