#include "bip_xml.h"

bool jpeg_size(const uint8_t *p, size_t len, uint16_t *w, uint16_t *h)
{
    if (len < 4 || p[0] != 0xFF || p[1] != 0xD8) return false;
    size_t i = 2;
    while (i + 4 <= len) {
        if (p[i] != 0xFF) return false;
        uint8_t m = p[i + 1];
        if (m == 0xFF) { i++; continue; }                         /* fill byte */
        if (m == 0xD8 || m == 0x01 || (m >= 0xD0 && m <= 0xD7)) { i += 2; continue; }
        if (m == 0xD9 || m == 0xDA) return false;                 /* no SOF before the scan */
        size_t seg = (size_t)p[i + 2] << 8 | p[i + 3];
        bool sof = m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC;
        if (sof) {
            if (i + 9 > len) return false;
            *h = (uint16_t)(p[i + 5] << 8 | p[i + 6]);
            *w = (uint16_t)(p[i + 7] << 8 | p[i + 8]);
            return *w && *h;
        }
        i += 2 + seg;
    }
    return false;
}
