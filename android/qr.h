#pragma once
/* Reads a QR code in a camera's picture: those that a Tape Deck shows of its group are small (versions 1 to 10 here, 17 + 4 x version squares wide). */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
/* gray: w x h, a byte each, `stride` bytes from line to line. work: w x h bytes, and sums: (w + 1) x (h + 1) numbers, for it to use.
 * out: the text. false: there is none, or it can't be read */
bool qr_read(const uint8_t *gray, int w, int h, int stride, uint8_t *work, uint32_t *sums, char *out, size_t cap);
