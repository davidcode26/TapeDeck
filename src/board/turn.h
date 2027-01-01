#pragma once
/*
 * Upright pictures (h wide, w high) for a panel that lies (w wide, h high), turned as LV_DISPLAY_ROTATION_90 is. LVGL draws only what has
 * changed, in stripes, and each is turned into the framebuffer that isn't shown. That one is a picture behind: what the last picture changed
 * and this one doesn't is copied from the one that is shown. So there is no third large buffer, and no whole picture is ever drawn for a clock.
 * The chip's 2D engine turns and copies, beside the processor and its cache, or, if it can't, the processor.
 * The framebuffers start at a multiple of 128. Only the task that draws calls these.
 */
#include "lvgl.h"

#define TURN_ROWS 40                            /* of a stripe as wide as the display: 38 KB, so that it fits into the processor's cache of 64 */

uint16_t *turn_stripe(int h, uint32_t *bytes);                                                          /* for lv_display_set_buffers, LV_DISPLAY_RENDER_MODE_PARTIAL. NULL: no memory */
void turn_put(const lv_area_t *a, const uint8_t *px, uint16_t *to, int w, int h);                       /* what LVGL flushes */
void turn_copy(const lv_area_t *a, const uint16_t *shown, uint16_t *to, int w, int h);                  /* what it wants to be synced */
