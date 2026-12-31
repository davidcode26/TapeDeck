#pragma once
/* A picture as a baseline JPEG, by what the machine has for it: the S31's JPEG hardware, or macOS, iOS and Android. For a cover that another
 * device gets (lib/extras). From 16 x 16 on; its sides are trimmed to a multiple of 16, as the hardware goes by such blocks. */
#include <stddef.h>
#include <stdint.h>
uint8_t *jpeg_write(const uint16_t *rgb565, uint32_t w, uint32_t h, int quality, size_t *len);      /* 1 to 100; malloc'd, NULL: it can't */
