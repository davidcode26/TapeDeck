#pragma once
/*
 * The two stripes of a cassette label, in colours taken from the album's cover. Flat, as they were printed.
 *
 * Everything is worked out in OKLab, where equal steps look equal:
 *  - The first colour is the hue the cover has most of, counting strong colours more than dull ones.
 *    The second is another hue it has plenty of, or a lighter shade of the first.
 *  - They are kept dark enough to stand out from the cream paper, and apart from each other. The darker one is on top,
 *    as red is over orange.
 *  - A black and white cover gives black over grey; a sepia one keeps its tint.
 */
#include <stdint.h>

typedef struct { uint8_t rgb[2][3]; } stripes_t;                               /* upper, lower */

extern const stripes_t STRIPES_PLAIN;                                          /* the deck's own: red over orange */
void stripes_from(const uint16_t *rgb565, uint32_t pixels, stripes_t *out);    /* a small picture does: 80 x 80 */
