#pragma once
/*
 * IN_PSRAM after the name of a variable that is there for good puts it into PSRAM instead of internal memory:
 *     static lib_track_t t IN_PSRAM;        static struct { ... } s IN_PSRAM;
 * Internal memory is 504 KB in all, and what the Wi-Fi, Bluetooth and the drivers can't have elsewhere must fit into it. For a
 * variable that starts as zeros (one with other first values stays where it was), and not for one that an interrupt reads, that
 * is read while the flash is written, or that sound passes through on its way. Needs CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY
 * (sdkconfig.defaults); without it, and on a computer, it says nothing.
 */
#if defined(ESP_PLATFORM) && !defined(__APPLE__)           /* the apps build as a chip, on a computer */
#include "esp_attr.h"
#define IN_PSRAM EXT_RAM_BSS_ATTR
#else
#define IN_PSRAM
#endif
