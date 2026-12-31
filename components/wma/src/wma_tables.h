/* What wmadata.h needs. Part of the WMA decoder: LGPL 2.1 or later, see ../COPYING.LGPLv2.1 */
#pragma once
#include <stdint.h>
#define NB_LSP_COEFS 10
typedef struct CoefVLCTable {
    int n;                      ///< total number of codes
    int max_level;
    const uint32_t *huffcodes;  ///< VLC bit values
    const uint8_t *huffbits;    ///< VLC bit size
    const uint16_t *levels;     ///< table to build run/level tables
} CoefVLCTable;
