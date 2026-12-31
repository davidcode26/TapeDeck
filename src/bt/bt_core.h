#pragma once
#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>
/* Brings up the dual-mode controller + Bluedroid once; sink/source share it. */
esp_err_t bt_core_init(void);
int  bt_core_forget_all(void);              /* how many pairing keys were dropped; -1: Bluetooth didn't start */
void      bt_core_forget(const uint8_t bda[6]);     /* its pairing */
bool      bt_core_up(void);
uint32_t  bt_core_starts(void);       /* how often it came up: what others had set up in it is gone after each */
void      bt_core_down(void);         /* neither role may be on; the next bt_core_init starts it again */
