#include "audioprints/tones.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#define ALLOC(n) heap_caps_calloc_prefer(1, n, 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#else
#define ALLOC(n) calloc(1, n)
#endif

#define N     2048                          /* 256 ms */
#define H     (N / 2)                       /* a real transform of N is a complex one of half of it */
#define BANDS 108                           /* three octaves, from 440 Hz to 3520 Hz */
#define PI_F  3.14159265f
#define CUT   3300.0f
#define WEIGHTS 2600

typedef struct { float x1, x2, y1, y2; } mem_t;

struct tones {
    tones_cb_t cb;
    void      *arg;
    int        ch;
    uint32_t   rate, frac, frames, out;
    float      b0, a1[3], a2[3], last;
    mem_t      m[3];
    int        fill;
    float      in[N];
    float      re[H], im[H];
    float      cosn[H + 1], sinn[H + 1];    /* of a whole turn in N parts, half of it */
    float      hist[TONES_STEP][BANDS];
    uint16_t   lo[BANDS], n[BANDS];
    float      weight[WEIGHTS];             /* of the bins of each band, one band after the other */
};

static void fft(tones_t *t)
{
    float *re = t->re, *im = t->im;
    for (int i = 1, j = 0; i < H; i++) {
        int bit = H >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) { float x = re[i]; re[i] = re[j]; re[j] = x; x = im[i]; im[i] = im[j]; im[j] = x; }
    }
    for (int len = 2; len <= H; len <<= 1) {
        const int half = len / 2, step = N / len;
        for (int k = 0; k < half; k++) {
            const float c = t->cosn[k * step], s = -t->sinn[k * step];
            for (int i = k; i < H; i += len) {
                const int j = i + half;
                const float x = re[j] * c - im[j] * s, y = re[j] * s + im[j] * c;
                re[j] = re[i] - x; im[j] = im[i] - y;
                re[i] += x; im[i] += y;
            }
        }
    }
}

static float centre(int b) { return 440.0f * powf(2.0f, (float)(b - 1) / TONES); }

static void look(tones_t *t)
{
    for (int i = 0; i < H; i++) {
        const int e = 2 * i, o = e + 1;
        t->re[i] = t->in[e] * (0.5f - 0.5f * (e < H ? t->cosn[e] : -t->cosn[e - H]));
        t->im[i] = t->in[o] * (0.5f - 0.5f * (o < H ? t->cosn[o] : -t->cosn[o - H]));
    }
    fft(t);
    float *band = t->hist[t->frames % TONES_STEP];
    const float *w = t->weight;
    for (int b = 0; b < BANDS; b++) {
        float sum = 0;
        for (int i = t->lo[b], e = i + t->n[b]; i < e; i++) {
            const int j = H - i;
            const float er = 0.5f * (t->re[i] + t->re[j]), ei = 0.5f * (t->im[i] - t->im[j]);
            const float or = 0.5f * (t->im[i] + t->im[j]), oi = -0.5f * (t->re[i] - t->re[j]);
            const float x = er + or * t->cosn[i] + oi * t->sinn[i], y = ei + oi * t->cosn[i] - or * t->sinn[i];
            sum += (x * x + y * y) * *w++;
        }
        band[b] = logf(sum + 1e-3f);
    }
    if (++t->frames < TONES_STEP) return;
    float v[TONES] = { 0 }, mean = 0, all = 0.05f;
    for (int b = 0; b < BANDS; b++) {
        float s = 0;
        for (int k = 0; k < TONES_STEP; k++) s += t->hist[k][b];
        v[b % TONES] += expf(0.5f / TONES_STEP * s);
    }
    for (int i = 0; i < TONES; i++) { v[i] = logf(v[i] + 1e-9f); mean += v[i] / TONES; }
    for (int i = 0; i < TONES; i++) { v[i] -= mean; all += v[i] * v[i]; }
    all = 1.0f / sqrtf(all);
    for (int i = 0; i < TONES; i++) v[i] *= all;
    t->cb(t->arg, t->out++, v);
}

tones_t *tones_create(uint32_t rate, int channels, tones_cb_t cb, void *arg)
{
    if (rate < TONES_RATE || rate > 192000 || channels < 1 || channels > 2 || !cb) return NULL;
    tones_t *t = ALLOC(sizeof *t);
    if (!t) return NULL;
    t->cb = cb; t->arg = arg; t->ch = channels; t->rate = rate;
    for (int i = 0; i <= H; i++) { t->cosn[i] = cosf(2 * PI_F * (float)i / N); t->sinn[i] = sinf(2 * PI_F * (float)i / N); }
    int all = 0;
    for (int b = 0; b < BANDS; b++) {
        const float c = centre(b) * N / TONES_RATE;
        for (int i = (int)(c * 0.97f); i < (int)(c * 1.03f) + 2 && all < WEIGHTS; i++) {
            const float d = TONES * log2f((float)i / c);
            if (fabsf(d) >= 1.5f) continue;
            if (!t->n[b]++) t->lo[b] = (uint16_t)i;
            t->weight[all++] = 0.5f + 0.5f * cosf(PI_F * d / 1.5f);
        }
    }
    /* what 8 kHz can't hold is taken away first: Butterworth, 6th order */
    const float w = tanf(PI_F * CUT / (float)rate);
    t->b0 = 1;
    for (int k = 0; k < 3; k++) {
        const float q = 2 * sinf(PI_F * (float)(2 * k + 1) / 12), n = 1 / (1 + q * w + w * w);
        t->b0 *= w * w * n;
        t->a1[k] = 2 * (w * w - 1) * n;
        t->a2[k] = (1 - q * w + w * w) * n;
    }
    return t;
}

static void put(tones_t *t, float x)
{
    t->in[t->fill++] = x;
    if (t->fill < N) return;
    look(t);
    memmove(t->in, t->in + TONES_HOP, (N - TONES_HOP) * sizeof *t->in);
    t->fill = N - TONES_HOP;
}

void tones_feed(tones_t *t, const int16_t *pcm, size_t frames)
{
    for (; frames; frames--, pcm += t->ch) {
        float x = t->ch == 2 ? 0.5f * ((float)pcm[0] + (float)pcm[1]) : (float)pcm[0];
        if (t->rate > TONES_RATE) {
            x = x * t->b0 + 1e-15f;
            for (int k = 0; k < 3; k++) {
                mem_t *m = &t->m[k];
                const float y = x + 2 * m->x1 + m->x2 - t->a1[k] * m->y1 - t->a2[k] * m->y2;
                m->x2 = m->x1; m->x1 = x; m->y2 = m->y1; m->y1 = y;
                x = y;
            }
        }
        /* from one rate to the other, in a straight line between two samples: frac counts in rate-ths */
        t->frac += TONES_RATE;
        if (t->frac >= t->rate) {
            t->frac -= t->rate;
            put(t, x + (t->last - x) * (float)t->frac / TONES_RATE);
        }
        t->last = x;
    }
}

void tones_destroy(tones_t *t) { free(t); }

/* The squares of the covariances against the square of their trace: 1 if one thing moves, less the more there are. The line is that of noise,
 * which has more the longer one looks, and a little above. Tried with noise, fans and hum, and 1,085 songs in eight kinds of rooms: noise
 * stays below it, and no more songs are missed than without it */
bool tones_worth(const float (*v)[TONES], uint32_t size, uint32_t from, int n)
{
    if (n < TONES_WORTH) return false;
    float mean[TONES] = { 0 }, trace = 1e-9f, all = 0;
    for (int k = 0; k < n; k++) for (int i = 0; i < TONES; i++) mean[i] += v[(from + (uint32_t)k) % size][i] / (float)n;
    for (int i = 0; i < TONES; i++) {
        float row[TONES] = { 0 };
        for (int k = 0; k < n; k++) {
            const float *x = v[(from + (uint32_t)k) % size], y = x[i] - mean[i];
            for (int j = 0; j <= i; j++) row[j] += y * (x[j] - mean[j]);
        }
        for (int j = 0; j < i; j++) all += 2 * row[j] * row[j];
        all += row[i] * row[i];
        trace += row[i];
    }
    return all / (trace * trace) * (float)n > 4.2f + 0.0447f * (float)n;
}
