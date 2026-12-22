#pragma once
/*
 * The input strips of an audio interface: a gain and a meter for each input, and the choice of which
 * ones go on to the recorder. Works on the samples as they come over the wire. Portable C.
 */
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define IS_MAX 32
#define IS_UNITY 65536                          /* 16.16 */

typedef struct {                                /* set from any task, while is_run runs in another */
    _Atomic uint32_t gain[IS_MAX];              /* 16.16, up to +50 dB */
    _Atomic uint16_t peak[IS_MAX];              /* since last taken, after the gain: 0..32767 */
    _Atomic uint32_t clipped;                   /* a bit for each input */
    /* is_run's own */
    uint32_t now[IS_MAX];                       /* where the gain has got to: it glides over a block */
    uint8_t  channels, bytes, n, pick[IS_MAX];
} in_strip_t;

/* bytes 2, 3 or 4 a sample, little-endian. mask: the inputs that go on; none of them there: all do. */
void     is_begin(in_strip_t *s, uint8_t channels, uint8_t bytes, uint32_t mask);
/* In place: frames of all inputs become frames of the picked ones. Returns the bytes left. */
size_t   is_run(in_strip_t *s, uint8_t *buf, size_t frames);
uint32_t is_gain(int centi_db);                 /* hundredths of a dB to 16.16 */
uint16_t is_take(in_strip_t *s, int ch, bool *clipped);
