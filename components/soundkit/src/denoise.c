#include "soundkit/denoise.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PI_F    3.14159265f
#define HOP     160                         /* 10 ms */
#define WIN     320
#define FFT     512
#define BINS    (FFT / 2 + 1)
#define TAPS    96                          /* 48 -> 16 kHz low-pass */
#define FLOOR   0.1f                        /* -20 dB: some room left sounds better than holes */
#define RUMBLE  2                           /* bins 0..2, below 80 Hz: no speech there */
#define LEARN   10                          /* the first 100 ms set the starting noise level */

struct dn {
    float fir[TAPS], in[TAPS + 3 * HOP];    /* in: the last TAPS mono samples, then the new ones */
    float win[WIN], cosn[FFT / 2], sinn[FFT / 2];
    float hist[WIN], tail[HOP];             /* last 20 ms in, second half of the last output window */
    float re[FFT], im[FFT];
    float noise[BINS], speech[BINS], prob[BINS];    /* power of the noise and of the last clean frame; speech likelihood */
    int   learned;
};

static float bessel0(float x)
{
    float s = 1, t = 1;
    for (int k = 1; k < 25; k++) { t *= (x / 2 / (float)k) * (x / 2 / (float)k); s += t; }
    return s;
}

dn_t *dn_create(void)
{
    dn_t *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    float sum = 0;
    for (int i = 0; i < TAPS; i++) {
        float x = (float)i - (TAPS - 1) / 2.0f, r = 2.0f * (float)i / (TAPS - 1) - 1;
        const float fc = 7000.0f / 48000.0f;
        d->fir[i] = sinf(2 * PI_F * fc * x) / (PI_F * x) * bessel0(7 * sqrtf(1 - r * r)) / bessel0(7);
        sum += d->fir[i];
    }
    for (int i = 0; i < TAPS; i++) d->fir[i] /= sum;
    for (int i = 0; i < WIN; i++) d->win[i] = sinf(PI_F * ((float)i + 0.5f) / WIN);      /* squared, halves overlap to 1 */
    for (int i = 0; i < FFT / 2; i++) { d->cosn[i] = cosf(2 * PI_F * (float)i / FFT); d->sinn[i] = sinf(2 * PI_F * (float)i / FFT); }
    return d;
}

void dn_destroy(dn_t *d) { free(d); }

static void fft(const dn_t *d, float *re, float *im)
{
    for (int i = 1, j = 0; i < FFT; i++) {
        int bit = FFT >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) { float t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
    }
    for (int len = 2; len <= FFT; len <<= 1) {
        int half = len / 2, step = FFT / len;
        for (int i = 0; i < FFT; i += len) {
            for (int k = 0; k < half; k++) {
                float wr = d->cosn[k * step], wi = -d->sinn[k * step];
                float *ar = re + i + k, *ai = im + i + k, *br = ar + half, *bi = ai + half;
                float tr = *br * wr - *bi * wi, ti = *br * wi + *bi * wr;
                *br = *ar - tr; *bi = *ai - ti;
                *ar += tr; *ai += ti;
            }
        }
    }
}

/* exp(E1(v) / 2), E1 = the exponential integral (Loizou's fit) */
static float half_exp_e1(float v)
{
    float e = v < 0.1f ? -2.31f * log10f(v) - 0.6f : v <= 1 ? -1.544f * log10f(v) + 0.166f : powf(10, -0.52f * v - 0.26f);
    return expf(e / 2);
}

static float gain(dn_t *d, int k, float pow)
{
    if (d->learned < LEARN) {
        d->noise[k] += pow / LEARN;
        return FLOOR;
    }
    /* how likely is speech here? 31.6 = the 15 dB speech is assumed to stand out by */
    float post = pow / d->noise[k];
    float p = 1 / (1 + 32.6f * expf(-fminf(post * (31.6f / 32.6f), 80)));
    d->prob[k] = 0.9f * d->prob[k] + 0.1f * p;
    if (d->prob[k] > 0.99f && p > 0.99f) p = 0.99f;          /* a louder room, not endless speech */
    d->noise[k] = 0.8f * d->noise[k] + 0.2f * ((1 - p) * pow + p * d->noise[k]) + 1e-3f;

    post = fminf(pow / d->noise[k], 1000);
    float prior = 0.98f * d->speech[k] / d->noise[k] + 0.02f * fmaxf(post - 1, 0);
    prior = fmaxf(prior, 0.003f);
    float w = prior / (1 + prior), g = w * half_exp_e1(fmaxf(w * post, 1e-4f));
    g = fminf(g, 1);
    d->speech[k] = g * g * pow;
    return k <= RUMBLE ? FLOOR : fmaxf(g, FLOOR);
}

static void hop(dn_t *d, const float *in, int16_t *out)
{
    memmove(d->hist, d->hist + HOP, (WIN - HOP) * sizeof(float));
    memcpy(d->hist + WIN - HOP, in, HOP * sizeof(float));
    memset(d->re, 0, sizeof d->re);
    memset(d->im, 0, sizeof d->im);
    for (int i = 0; i < WIN; i++) d->re[i] = d->hist[i] * d->win[i];
    fft(d, d->re, d->im);
    for (int k = 0; k < BINS; k++) {
        float g = gain(d, k, d->re[k] * d->re[k] + d->im[k] * d->im[k]);
        /* conjugate, so that the same transform goes back */
        d->re[k] *= g; d->im[k] *= -g;
        if (k && k < FFT / 2) { d->re[FFT - k] = d->re[k]; d->im[FFT - k] = -d->im[k]; }
    }
    if (d->learned < LEARN) d->learned++;
    fft(d, d->re, d->im);
    for (int i = 0; i < HOP; i++) {
        float v = d->tail[i] + d->re[i] / FFT * d->win[i];
        d->tail[i] = d->re[i + HOP] / FFT * d->win[i + HOP];
        out[i] = (int16_t)lrintf(fmaxf(-32768, fminf(32767, v)));
    }
}

size_t dn_process(dn_t *d, const int16_t *pcm, size_t frames, int16_t *out)
{
    size_t done = 0;
    for (; frames >= 3 * HOP; frames -= 3 * HOP, pcm += 6 * HOP, done += HOP) {
        float low[HOP];
        for (int i = 0; i < 3 * HOP; i++) d->in[TAPS + i] = ((float)pcm[2 * i] + (float)pcm[2 * i + 1]) / 2;
        for (int i = 0; i < HOP; i++) {
            const float *x = d->in + 3 * (i + 1);
            float s = 0;
            for (int t = 0; t < TAPS; t++) s += x[t] * d->fir[t];
            low[i] = s;
        }
        memmove(d->in, d->in + 3 * HOP, TAPS * sizeof(float));
        hop(d, low, out + done);
    }
    return done;
}
