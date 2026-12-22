#pragma once
/*
 * A cover as the deck shows it: large for the case, small for the photo on the cassette's label, and the label's
 * stripes. Baseline JPEG only, like everywhere on the deck.
 */
#include "lib/stripes.h"
#include <stddef.h>
#include <stdint.h>

#define ART_L 388                    /* pixels at most, either way: larger covers are made smaller, small ones stay as they are */
#define ART_S 80

typedef struct {
    uint16_t  w, h;
    uint16_t *px;                    /* RGB565, w x h */
    uint16_t  sw, sh;
    uint16_t  small[ART_S * ART_S];  /* sw x sh: the longer side is ART_S */
    stripes_t stripes;
} artwork_t;

artwork_t *artwork_make(const uint8_t *jpeg, size_t len);     /* NULL: can't be decoded */
void       artwork_free(artwork_t *a);
