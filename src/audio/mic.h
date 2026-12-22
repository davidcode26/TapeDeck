#pragma once
/*
 * The two on-board microphones: 48 kHz stereo to the level meters, and to the recorder while it
 * runs. Between mic_start and mic_stop the deck sounds are silent (they would be recorded) and
 * the speaker amplifier is off.
 */
#include <stdbool.h>
#include "esp_err.h"

#define MIC_LEVELS 12                       /* 0..11: 3.5 dB to 36.5 dB of preamp gain, 3 dB apart */

esp_err_t mic_start(void);
void      mic_stop(void);
/* automatic: the codec chip rides the gain. Otherwise it stays at `level`. Works while running. */
void      mic_set_level(bool automatic, int level);
bool      mic_clipped(void);                /* true once after the input hit full scale */
