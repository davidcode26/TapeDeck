#include "audiofiles/pcm_conv.h"
#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

/* A half-band filter: every other coefficient is zero, the middle one is 1/2. Kaiser window for
 * 80 dB; at 96 kHz it is flat to 20 kHz and has closed by 28 kHz. */
#define HALF  16                         /* non-zero coefficients on each side */
#define TAPS  (4 * HALF - 1)
#define CHUNK 256

typedef float hist_t[TAPS - 1 + CHUNK]; /* what came before, then the new block */

struct pconv {
    wav_fmt_t in;
    uint8_t   first, nch, nstage;
    size_t    frame, bytes;
    size_t    phase[2];                  /* of each stage. 0: the next sample in is one to put out */
    hist_t   *hist;                      /* [stage * nch + channel] */
    float     x[CHUNK];
};

static float s_h[HALF];
static atomic_bool s_designed;               /* two may begin at once: both work out the same */

static float bessel0(float x)
{
    float s = 1, t = 1;
    for (int k = 1; k < 30; k++) { t *= (x / (2 * k)) * (x / (2 * k)); s += t; }
    return s;
}

static void design(void)
{
    if (s_designed) return;
    const float beta = 7.86f, mid = TAPS / 2;
    float h[HALF], sum = 0;
    for (int i = 0; i < HALF; i++) {
        float n = (float)(2 * i + 1);                          /* distance from the middle: 1, 3, 5, … */
        float w = bessel0(beta * sqrtf(1 - (n / (mid + 1)) * (n / (mid + 1)))) / bessel0(beta);
        h[i] = sinf((float)M_PI * n / 2) / ((float)M_PI * n) * w;
        sum += 2 * h[i];
    }
    for (int i = HALF - 1; i >= 0; i--) s_h[i] = h[i] * 0.5f / sum;
    s_designed = true;
}

static size_t halve(float *b, size_t phase, float *x, size_t n)
{
    size_t out = 0;
    memcpy(b + TAPS - 1, x, n * sizeof(float));
    for (size_t i = phase; i < n; i += 2) {
        const float *m = b + i + TAPS / 2;
        float y = 0.5f * m[0];
        for (int k = 0; k < HALF; k++) y += s_h[k] * (m[2 * k + 1] + m[-2 * k - 1]);
        x[out++] = y;
    }
    memmove(b, b + n, (TAPS - 1) * sizeof(float));
    return out;
}

uint32_t pconv_div(const wav_fmt_t *in) { return in->rate > 96000 ? 4 : in->rate > 48000 ? 2 : 1; }

pconv_t *pconv_new(const wav_fmt_t *in, uint8_t first_ch, uint8_t nch)
{
    if (!nch || first_ch + nch > in->channels || in->rate > 192000) return NULL;
    pconv_t *p = calloc(1, sizeof *p);
    if (!p) return NULL;
    design();
    p->in = *in;
    p->first = first_ch;
    p->nch = nch;
    p->frame = wav_frame_bytes(in);
    p->bytes = in->bits / 8;
    p->nstage = pconv_div(in) == 4 ? 2 : pconv_div(in) == 2 ? 1 : 0;
    if (p->nstage && !(p->hist = calloc((size_t)p->nstage * nch, sizeof *p->hist))) { free(p); return NULL; }
    return p;
}

uint32_t pconv_rate(const pconv_t *p) { return p->in.rate / pconv_div(&p->in); }

float pcm_f(const uint8_t *s, uint8_t bits, bool is_float)
{
    if (is_float) { float f; memcpy(&f, s, 4); return isfinite(f) ? f : 0.0f; }
    if (bits == 16) return (float)(int16_t)(s[0] | s[1] << 8) / 32768.0f;
    int32_t v = bits == 24 ? (int32_t)((uint32_t)s[0] << 8 | (uint32_t)s[1] << 16 | (uint32_t)s[2] << 24)
                           : (int32_t)(s[0] | (uint32_t)s[1] << 8 | (uint32_t)s[2] << 16 | (uint32_t)s[3] << 24);
    return (float)v / 2147483648.0f;
}

static int16_t to16(float f)
{
    f *= 32768.0f;
    return f >= 32767.0f ? 32767 : f <= -32768.0f ? -32768 : (int16_t)lrintf(f);
}

size_t pconv_run(pconv_t *p, const void *in, size_t frames, int16_t *out)
{
    const uint8_t *s = (const uint8_t *)in + p->first * p->bytes;
    size_t total = 0;
    if (p->in.bits == 16 && !p->nstage) {                      /* the usual case, bit for bit */
        for (size_t i = 0; i < frames; i++, s += p->frame) memcpy(out + i * p->nch, s, p->nch * 2u);
        return frames;
    }
    while (frames) {
        size_t n = frames < CHUNK ? frames : CHUNK;
        size_t m = n;
        for (uint8_t c = 0; c < p->nch; c++) {
            const uint8_t *q = s + c * p->bytes;
            for (size_t i = 0; i < n; i++, q += p->frame) p->x[i] = pcm_f(q, p->in.bits, p->in.is_float);
            m = n;
            for (uint8_t k = 0; k < p->nstage; k++) m = halve(p->hist[k * p->nch + c], p->phase[k], p->x, m);
            for (size_t i = 0; i < m; i++) out[(total + i) * p->nch + c] = to16(p->x[i]);
        }
        /* the second stage gets what the first puts out */
        m = n;
        for (uint8_t k = 0; k < p->nstage; k++) { size_t o = (m + 1 - p->phase[k]) / 2; p->phase[k] = (p->phase[k] + m) & 1; m = o; }
        s += n * p->frame;
        frames -= n;
        total += m;
    }
    return total;
}

void pconv_reset(pconv_t *p)
{
    p->phase[0] = p->phase[1] = 0;
    if (p->hist) memset(p->hist, 0, (size_t)p->nstage * p->nch * sizeof *p->hist);
}

void pconv_free(pconv_t *p) { if (p) free(p->hist); free(p); }
