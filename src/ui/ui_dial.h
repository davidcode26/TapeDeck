#pragma once
/* A radio's tuning dial over the band that both Bluetooth and Wi-Fi are in: whatever is found gets a station, and
 * a needle sweeps while it looks around. In MHz. Call under the display lock. */
#include "lvgl.h"
#include <stddef.h>
#include <stdint.h>

#define DIAL_H  78
#define DIAL_LO 2400
#define DIAL_HI 2485

typedef struct { lv_obj_t *box, *needle; int32_t w; uint16_t lo, hi; } ui_dial_t;

void      ui_dial_build(ui_dial_t *d, lv_obj_t *p, int x, int y, int w, const char *name);
void      ui_dial_build_fm(ui_dial_t *d, lv_obj_t *p, int x, int y, int w);       /* for broadcast radio: 939 is 93.9 MHz */
uint16_t  ui_dial_station(const void *id, size_t n);          /* a Bluetooth channel, the same every time: 2402..2480. Made up: they hop over all of them */
lv_obj_t *ui_dial_mark(ui_dial_t *d, uint16_t mhz, lv_event_cb_t cb, void *arg);
void      ui_dial_sweep(ui_dial_t *d, bool on);
void      ui_dial_park(ui_dial_t *d, uint16_t mhz);           /* 0: at the end of the scale */
