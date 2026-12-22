#pragma once
/*
 * How loud each speaker is, remembered for the last few of them: what suits a small speaker is too much
 * in headphones. Called from the event loop only.
 */
#include <stdint.h>

typedef enum { VOL_NONE, VOL_BOARD, VOL_USB, VOL_BT } vol_kind_t;
typedef struct { uint8_t kind, id[6]; } vol_of_t;       /* id: the Bluetooth address, or vendor and product number */

uint8_t volume_get(const vol_of_t *of);                 /* 0..127; one never set starts at a sensible level */
void    volume_set(const vol_of_t *of, uint8_t v);      /* kept in memory until … */
void    volume_save(void);                              /* … this writes it down, if anything changed */
