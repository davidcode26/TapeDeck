#pragma once
/* What cover art over Bluetooth (AVRCP, BIP) needs to know of a JPEG. Portable C, host-tested. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Pixel size from a JPEG's SOF marker. false if it isn't a readable JPEG. */
bool   jpeg_size(const uint8_t *jpg, size_t len, uint16_t *w, uint16_t *h);
