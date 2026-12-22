#include "dsp/in_strip.h"
#include <math.h>
#include <string.h>

uint32_t is_gain(int centi_db)
{
    if (!centi_db) return IS_UNITY;
    double g = pow(10, centi_db / 2000.0) * IS_UNITY;
    return g > 320.0 * IS_UNITY ? 320u * IS_UNITY : (uint32_t)(g + .5);
}

void is_begin(in_strip_t *s, uint8_t channels, uint8_t bytes, uint32_t mask)
{
    s->channels = channels > IS_MAX ? IS_MAX : channels;
    s->bytes = bytes;
    s->n = 0;
    for (int pass = 0; pass < 2 && !s->n; pass++)
        for (int c = 0; c < s->channels; c++) if (pass || mask >> c & 1) s->pick[s->n++] = (uint8_t)c;
    for (int c = 0; c < IS_MAX; c++) { s->now[c] = s->gain[c]; s->peak[c] = 0; }
    s->clipped = 0;
}

static inline int32_t load(const uint8_t *p, int bytes)          /* to the top of 32 bits */
{
    if (bytes == 2) return (int32_t)((uint32_t)p[0] << 16 | (uint32_t)p[1] << 24);
    if (bytes == 3) return (int32_t)((uint32_t)p[0] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 24);
    return (int32_t)(p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24);
}

static inline void store(uint8_t *p, int bytes, int32_t v)
{
    uint32_t u = (uint32_t)v >> (32 - 8 * bytes);
    for (int i = 0; i < bytes; i++, u >>= 8) p[i] = (uint8_t)u;
}

/* One input at a time, then the picked ones are moved together: always towards the front, so nothing is
 * overwritten before it has been read. */
size_t is_run(in_strip_t *s, uint8_t *buf, size_t frames)
{
    const int by = s->bytes, ch = s->channels;
    if (!frames) return 0;
    uint32_t clip = 0;
    for (int c = 0; c < ch; c++) {
        const uint32_t to = s->gain[c], from = s->now[c];
        const int64_t step = ((int64_t)to - from) / (int64_t)frames;
        int64_t g = from;
        int32_t top = 0;
        uint8_t *p = buf + c * by;
        for (size_t i = 0; i < frames; i++, p += ch * by) {
            int32_t v = load(p, by), hi = v >> 16;
            if (hi == 32767 || hi == -32768) clip |= 1u << c;               /* it came in too loud already */
            if (to != IS_UNITY || from != IS_UNITY) {
                int64_t x = (int64_t)v * (g += step) >> 16;
                if (x > INT32_MAX) { x = INT32_MAX; clip |= 1u << c; }
                if (x < INT32_MIN) { x = INT32_MIN; clip |= 1u << c; }
                v = (int32_t)x;
                store(p, by, v);
                hi = v >> 16;
            }
            if (hi < 0) hi = -(hi + 1);
            if (hi > top) top = hi;
        }
        s->now[c] = to;
        uint16_t was = s->peak[c];
        while (top > was && !atomic_compare_exchange_weak(&s->peak[c], &was, (uint16_t)top)) {}
    }
    if (clip) atomic_fetch_or(&s->clipped, clip);
    if (s->n < ch) {
        uint8_t *o = buf;
        for (size_t i = 0; i < frames; i++) {
            const uint8_t *f = buf + i * (size_t)(ch * by);
            for (int k = 0; k < s->n; k++, o += by) memmove(o, f + s->pick[k] * by, (size_t)by);
        }
    }
    return frames * s->n * (size_t)by;
}

uint16_t is_take(in_strip_t *s, int ch, bool *clipped)
{
    if (ch < 0 || ch >= IS_MAX) return 0;
    if (clipped) *clipped = atomic_fetch_and(&s->clipped, ~(1u << ch)) >> ch & 1;
    return atomic_exchange(&s->peak[ch], 0);
}
