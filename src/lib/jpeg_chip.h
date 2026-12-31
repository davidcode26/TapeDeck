#pragma once
/*
 * The chip's own JPEG decoder and its scaler (ESP32-S31), for covers: a large one is decoded and made small in a
 * fraction of the time the decoder in software takes. The decoder reads baseline JPEG and leaves the colours as the
 * file has them; the scaler turns them into red, green and blue over the full range, which the decoder itself can't,
 * and makes the picture smaller in sixteenths. Left to the decoder in software: pictures in gray, those whose
 * colours are stored for every point (the scaler takes those in the narrow range only), and what needs more memory
 * than there is. Everywhere else (the apps, the tests, a chip without one) both answer false.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* rows of the picture as it is handed over, w x h: each row w pixels of 3 bytes, blue, green, red. From the top, 16 rows at
 * a time at most. The picture may be smaller than the file's: the chip makes it so, down to no less than was asked for */
typedef void (*jpeg_rows_fn)(void *ctx, const uint8_t *bgr, uint32_t w, uint32_t h, uint32_t top, uint32_t rows);

#if defined(ESP_PLATFORM) && !defined(__APPLE__)
bool jpeg_chip_size(const uint8_t *jpeg, size_t len, uint32_t *w, uint32_t *h);     /* false: not one for it */
/* least: the shorter side stays that long at least, or as long as it is. false: nothing was handed over */
bool jpeg_chip_rows(const uint8_t *jpeg, size_t len, uint32_t least, jpeg_rows_fn fn, void *ctx);
#else                                           /* no file to add to the builds of the apps and the tests */
static inline bool jpeg_chip_size(const uint8_t *jpeg, size_t len, uint32_t *w, uint32_t *h) { (void)jpeg; (void)len; (void)w; (void)h; return false; }
static inline bool jpeg_chip_rows(const uint8_t *jpeg, size_t len, uint32_t least, jpeg_rows_fn fn, void *ctx) { (void)jpeg; (void)len; (void)least; (void)fn; (void)ctx; return false; }
#endif
