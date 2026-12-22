#pragma once
/*
 * The workbench's sound tools: a compressor (evens out loud and quiet) and a reverb (a room around it),
 * in that order, then a limiter so nothing clips. 16-bit PCM, mono or stereo, in place.
 * Portable C. The memory is taken once, at fx_create.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    bool    comp, reverb;
    int8_t  threshold;       /* dB, -50..0: sound above this is held back */
    uint8_t ratio;           /* 1..20 : 1 */
    uint8_t gain;            /* dB, 0..24: added afterwards */
    uint8_t size, tone, mix; /* 0..100: small to large room, dark to bright, dry to wet */
} fx_params_t;
#define FX_DEFAULTS { .comp = true, .threshold = -24, .ratio = 4, .gain = 8, .size = 50, .tone = 50, .mix = 25 }

typedef struct fx fx_t;
fx_t *fx_create(uint32_t rate, uint8_t channels);      /* NULL: no memory. Starts with everything off */
void  fx_destroy(fx_t *f);
void  fx_set(fx_t *f, const fx_params_t *p);           /* any time between blocks: changes glide */
void  fx_reset(fx_t *f);                               /* silence in the room */
void  fx_process(fx_t *f, int16_t *pcm, size_t frames);
uint32_t fx_tail_ms(const fx_params_t *p);             /* how long the room goes on after the sound */
float fx_reduction_db(const fx_t *f);                  /* what the compressor is taking off right now */
