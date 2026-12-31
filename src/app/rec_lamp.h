#pragma once
/* The board's WS2812 mirrors the deck's REC lamp (Settings › REC lamp on the RGB LED). */
#include <stdbool.h>
void rec_lamp_init(void);
void rec_lamp_blue(bool blue);      /* before rec_lamp_set: blue while it is Bluetooth that is waited for, else red */
void rec_lamp_set(bool on);          /* cheap to call repeatedly; only changes are sent */
