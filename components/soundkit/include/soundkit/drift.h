#pragma once
/*
 * A queue of stereo sound between two clocks that are never quite the same: it is read a hair faster or
 * slower than it is filled (0.5 % at most) to stay at the length asked for. One thread pushes, another takes. Portable C.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct drift drift_t;

drift_t *drift_new(void);                                           /* 0.68 s at 48 kHz */
void     drift_free(drift_t *d);
void     drift_reset(drift_t *d, uint32_t aim);                     /* while neither thread is at it. aim: frames, at most 10000 */
void     drift_push(drift_t *d, const int16_t *stereo, size_t n);   /* what doesn't fit is lost */
bool     drift_take(drift_t *d, int16_t *stereo, size_t n);         /* always n frames; false: silence, there wasn't enough */
