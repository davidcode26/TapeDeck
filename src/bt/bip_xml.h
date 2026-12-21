#pragma once
/*
 * AVRCP cover art (BIP) helpers. Portable C, host-tested.
 *
 * GetImageProperties returns XML such as
 *   <image-properties version="1.0" handle="1000001">
 *     <native encoding="JPEG" pixel="1280*1024" size="1048576"/>
 *     <variant encoding="JPEG" pixel="640*480"/>
 *     <variant encoding="GIF" pixel="80*60-640*480"/>
 *   </image-properties>
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Largest JPEG no bigger than max_px on either side. Ranges ("w1*h1-w2*h2")
 * are resolved to the biggest square that fits. false if none qualifies. */
bool   bip_pick_jpeg(const char *xml, size_t len, uint32_t max_px, uint32_t *w, uint32_t *h);
/* GetImage descriptor for a JPEG of w x h. Returns its length (0 if cap is too small). */
size_t bip_descriptor(char *out, size_t cap, uint32_t w, uint32_t h);
/* Pixel size from a JPEG's SOF marker. false if it isn't a readable JPEG. */
bool   jpeg_size(const uint8_t *jpg, size_t len, uint16_t *w, uint16_t *h);
