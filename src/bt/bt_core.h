#pragma once
#include "esp_err.h"
/* Brings up the dual-mode controller + Bluedroid once; sink/source share it. */
esp_err_t bt_core_init(void);
