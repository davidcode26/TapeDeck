#include "play/aac_room.h"
#include <math.h>

#if defined(ESP_PLATFORM) && !defined(__APPLE__)
/* Two tasks may decode at once, each a sound of its own */
static __thread int s_low = 32;             /* the bands that were split; those above were made by the decoder */
static __thread bool s_half;

void aac_room_begin(void) { s_half = false; }
bool aac_room_half(void) { return s_half; }

#define BACK 320                            /* the step looks at so many samples before x */
static const int16_t *halved(const int16_t *x, int16_t w[BACK + 1]) { for (int i = 0; i <= BACK; i++) w[i] = x[i - BACK] >> 1; return w + BACK; }
static void upper(const int32_t *in, int32_t out[64]) { for (int i = 0; i < 64; i++) out[i] = i < s_low ? in[i] : in[i] >> 1; }

/* re, im: a number for every band; x, out: samples; v: what the step keeps */
void __real_calc_sbr_anafilterbank(int32_t *re, int32_t *im, const int16_t *x, int32_t *work, int32_t bands);
void __real_calc_sbr_synfilterbank(int32_t *re, int32_t *im, int16_t *out, int16_t *v, bool down);

void __wrap_calc_sbr_anafilterbank(int32_t *re, int32_t *im, const int16_t *x, int32_t *work, int32_t bands);
void __wrap_calc_sbr_anafilterbank(int32_t *re, int32_t *im, const int16_t *x, int32_t *work, int32_t bands)
{
    int16_t w[BACK + 1] __attribute__((aligned(16)));
    s_low = (int)bands;
    __real_calc_sbr_anafilterbank(re, im, halved(x, w), work, bands);
}
void __wrap_calc_sbr_synfilterbank(int32_t *re, int32_t *im, int16_t *out, int16_t *v, bool down);
void __wrap_calc_sbr_synfilterbank(int32_t *re, int32_t *im, int16_t *out, int16_t *v, bool down)
{
    int32_t a[64] __attribute__((aligned(16))), b[64] __attribute__((aligned(16)));
    upper(re, a);
    upper(im, b);
    s_half = true;
    __real_calc_sbr_synfilterbank(a, b, out, v, down);
}
#endif

#define PART  64                            /* 1.3 ms at 48 kHz */
#define MOST  32000.0f
#define BACK_UP 0.004f                      /* a part: from half its level to all of it in 170 ms */

static float fits(const int16_t *p, size_t n)                /* how loud these can be, 0..1 of what they were */
{
    int top = 0;
    for (size_t i = 0; i < n; i++) { const int v = p[i] < 0 ? -p[i] : p[i]; if (v > top) top = v; }
    return top * 2 > MOST ? MOST / (float)(top * 2) : 1;
}
void aac_room_fill(int16_t *pcm, size_t frames, int ch, float *gain)
{
    float g = *gain;
    for (size_t at = 0, n; at < frames; at += n) {
        n = frames - at < PART ? frames - at : PART;
        int16_t *p = pcm + at * (size_t)ch;
        const size_t after = at + n, m = frames - after < PART ? frames - after : PART;
        const float here = fits(p, n * (size_t)ch), next = m ? fits(pcm + after * (size_t)ch, m * (size_t)ch) : 1;
        float to = fminf(fminf(here, next), g + BACK_UP);     /* down before the loud part begins, up slowly */
        if (g >= 1 && to >= 1) {
            for (size_t i = 0; i < n * (size_t)ch; i++) p[i] = (int16_t)(p[i] * 2);
            continue;
        }
        const float step = (to - g) / (float)n;
        for (size_t i = 0; i < n; i++) {
            g += step;
            for (int c = 0; c < ch; c++, p++) {
                const float v = (float)*p * 2 * g;            /* over only where a block begins loud: what comes next isn't known */
                *p = v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)lrintf(v);
            }
        }
        g = to;
    }
    *gain = g;
}
