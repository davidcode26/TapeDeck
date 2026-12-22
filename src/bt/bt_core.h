#pragma once
#include "esp_err.h"
#include <stdbool.h>
/* Brings up the dual-mode controller + Bluedroid once; sink/source share it. */
esp_err_t bt_core_init(void);
bool      bt_core_up(void);
void      bt_core_down(void);         /* neither role may be on; the next bt_core_init starts it again */
