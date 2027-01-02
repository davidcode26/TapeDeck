#pragma once
/*
 * Which speaker the board's own sound comes from, where it has an MA12070P as well (TD_AMP_MA12070P): the internal one, both channels mixed,
 * or the external ones on the amplifier, in stereo. To the rest of the deck both are OUT_BOARD. Changed while music plays: between two writes.
 * If the amplifier doesn't answer, or stops doing so, the internal one plays. It is asked again when it is picked again, and when the next playing begins.
 */
#ifdef TD_AMP_MA12070P
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* for the deck, from any task */
void amp_pick(bool external);
bool amp_external(void);                    /* as picked */
bool amp_missing(void);                     /* external is picked, and the internal one plays: TD_EVT_AMP when this changes */

/* for the board, from whoever has the codec open */
void amp_opened(void);                      /* the codec was opened or closed: nothing is on until the first write */
bool amp_write(int16_t *pcm, size_t bytes, uint32_t rate, void (*internal)(bool on));      /* stereo. False: it is for the internal one, and mono now */
#endif
