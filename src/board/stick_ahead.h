#pragma once
/*
 * The memory stick is always read 64 KB at a time: whoever wants a sector gets it from the 64 KB around it, at a multiple of 64 KB, and the last few
 * of those are kept. In its slow spells a stick takes as long over a request for one sector as over one for many (docs/BRINGUP.md), so what counts
 * is how few there are. What is written goes to the stick at once, and into what is kept of it.
 * One caller at a time: FatFs's lock of the volume sees to that.
 */
#include "esp_err.h"
#include <stdint.h>

typedef esp_err_t (*ahead_read_t)(void *dev, uint8_t *to, uint32_t sector, uint32_t n, uint32_t size);      /* these ask the stick */
typedef esp_err_t (*ahead_write_t)(void *dev, const uint8_t *from, uint32_t sector, uint32_t n, uint32_t size);

void      ahead_start(uint32_t sectors, uint32_t size);      /* another stick: so many sectors of this size. Nothing of the one before is left */
void      ahead_stop(void);
esp_err_t ahead_read(ahead_read_t ask, void *dev, uint8_t *to, uint32_t sector, uint32_t n, uint32_t size);
esp_err_t ahead_write(ahead_write_t tell, void *dev, const uint8_t *from, uint32_t sector, uint32_t n, uint32_t size);
void      ahead_sum(uint32_t *reads, uint32_t *asked);       /* so many reads were wanted, and so many requests it took */
