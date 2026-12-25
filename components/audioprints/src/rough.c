#include "audioprints/rough.h"

#include <math.h>
#include <stdbool.h>
#include <string.h>

#define SIGNS 24
#define SAME  0.8f                          /* as in print.c: what is always there says little */

static float s_wave[SIGNS][TONES];
static _Atomic bool s_ready;

static void begin(void)                     /* twice at the same time does no harm: it writes the same */
{
    if (s_ready) return;
    for (int w = 0; w < SIGNS; w++)
        for (int i = 0; i < TONES; i++) {
            const float a = 6.2831853f * (float)((w / 2 + 1) * i % TONES) / TONES;
            s_wave[w][i] = w & 1 ? sinf(a) : cosf(a);
        }
    s_ready = true;
}

static uint32_t signs(const float v[TONES])
{
    uint32_t bits = 0;
    for (int w = 0; w < SIGNS; w++) {
        float s = 0;
        for (int i = 0; i < TONES; i++) s += s_wave[w][i] * v[i];
        bits |= (uint32_t)(s > 0) << w;
    }
    return bits;
}

static float tone(const uint8_t *step, int i) { return (float)(step[i / 2] >> (i & 1) * 4 & 15); }

void rough_make(const uint8_t *print, int n, uint8_t *out)
{
    begin();
    float mean[TONES] = { 0 };
    for (int t = 0; t < n; t++) for (int i = 0; i < TONES; i++) mean[i] += tone(print + t * PRINT_STEP, i);
    /* 7.5 is nothing of a tone */
    for (int i = 0; i < TONES; i++) mean[i] = 7.5f + SAME * (mean[i] / (float)(n ? n : 1) - 7.5f);
    for (int t = 0; t + 1 < n; t += 2, print += 2 * PRINT_STEP, out += ROUGH_STEP) {
        float v[TONES];
        for (int i = 0; i < TONES; i++) v[i] = 0.5f * (tone(print, i) + tone(print + PRINT_STEP, i)) - mean[i];
        const uint32_t b = signs(v);
        out[0] = (uint8_t)b;
        out[1] = (uint8_t)(b >> 8);
        out[2] = (uint8_t)(b >> 16);
    }
}

static void waves(const float v[TONES], int from, int n, float *out)
{
    for (int w = 0; w < n; w++) {
        out[w] = 0;
        for (int i = 0; i < TONES; i++) out[w] += s_wave[from + w][i] * v[i];
    }
}

/* the tones of a step that ended `at` values ago, without what is always there */
static void step(const float (*v)[TONES], uint32_t size, uint32_t end, int at, const float mean[TONES], float x[TONES])
{
    const float *a = v[(end - (uint32_t)at) % size], *b = v[(end - (uint32_t)(at + TONES_STEP)) % size];
    for (int i = 0; i < TONES; i++) x[i] = 0.5f * (a[i] + b[i]) - mean[i];
}
static void mean_of(const float (*v)[TONES], uint32_t size, uint32_t end, int n, float mean[TONES])
{
    memset(mean, 0, TONES * sizeof *mean);
    for (int k = 1; k <= n; k++) for (int i = 0; i < TONES; i++) mean[i] += SAME * v[(end - (uint32_t)k) % size][i] / (float)n;
}
#define FIRST(p) (1 + (p) * 2 * TONES_STEP / ROUGH_PHASES)

void rough_heard(rough_t *r, const float (*v)[TONES], uint32_t size, uint32_t end, int n)
{
    begin();
    float mean[TONES], x[TONES];
    mean_of(v, size, end, n, mean);
    for (int p = 0; p < ROUGH_PHASES; p++) {
        int t = 0;
        for (int at = FIRST(p); t < ROUGH_LONG && at + TONES_STEP <= n; t++, at += 2 * TONES_STEP) {
            step(v, size, end, at, mean, x);
            r->bits[p][t] = signs(x);
        }
        r->n[p] = t;
    }
}

void rough_thin_heard(rough_thin_t *r, const float (*v)[TONES], uint32_t size, uint32_t end, int n)
{
    begin();
    float mean[TONES], x[TONES], w[ROUGH_LONG][8];
    mean_of(v, size, end, n, mean);
    for (int p = 0; p < ROUGH_PHASES / 2; p++) {
        int t = 0;
        float most = 1e-9f, sum = 0;
        for (int at = FIRST(p * 2); t < ROUGH_LONG && at + TONES_STEP <= n; t++, at += 2 * TONES_STEP) {
            step(v, size, end, at, mean, x);
            waves(x, 0, 8, w[t]);
            float all = 0;
            for (int k = 0; k < 8; k++) all += fabsf(w[t][k]);
            if (all > most) most = all;
        }
        r->n[p] = t;
        for (int i = 0; i < t; i++) {
            float one[8];
            for (int k = 0; k < 8; k++) { one[k] = w[i][k] * 127 / most; sum += one[k] * one[k]; }
            for (int c = 0; c < 256; c++) {
                float is = 0;
                for (int k = 0; k < 8; k++) is += c >> k & 1 ? one[k] : -one[k];
                r->is[p][i][c] = (int8_t)lrintf(is);
            }
            r->by[p][i + 1] = 1 / sqrtf(sum + 1e-6f);
        }
    }
}

float rough_fit(const rough_t *r, const uint8_t *song, int n)
{
    /* Of the newest sound, as nobody knows since when this song is on. The longer it fits the more that says */
    static const uint8_t cut[] = { 6, 10, 16, 22, ROUGH_LONG };
    static const int8_t least[] = { 2, 9, 14, -99, -99 };
    float by[sizeof cut], best = -9;
    uint32_t back[2 * ROUGH_LONG];                           /* the song's steps, twice: so those before one are always in a row */
    for (size_t c = 0; c < sizeof cut; c++) by[c] = 1 / sqrtf((float)cut[c] * SIGNS / 4);
    n /= 2;
    for (int e = 0; e < n; e++, song += ROUGH_STEP) {
        const int k = e % ROUGH_LONG;
        back[k] = back[k + ROUGH_LONG] = song[0] | (uint32_t)song[1] << 8 | (uint32_t)song[2] << 16;
        for (int p = 0; p < ROUGH_PHASES; p++) {
            const int len = r->n[p] < e + 1 ? r->n[p] : e + 1;
            if (len < cut[0]) continue;
            const uint32_t *a = r->bits[p], *b = back + k + ROUGH_LONG;
            /* Most places are nowhere near and end here, which makes it several times as fast */
            int other = __builtin_popcount(a[0] ^ b[0]) + __builtin_popcount(a[1] ^ b[-1]) + __builtin_popcount(a[2] ^ b[-2])
                      + __builtin_popcount(a[3] ^ b[-3]) + __builtin_popcount(a[4] ^ b[-4]) + __builtin_popcount(a[5] ^ b[-5]);
            for (int c = 0, t = cut[0]; ; ) {
                const int same = t * (SIGNS / 2) - other;
                if (t == cut[c] && same < least[c]) break;
                const float fit = (float)same * (t == cut[c] ? by[c] : 1 / sqrtf((float)t * SIGNS / 4));
                if (fit > best) best = fit;
                if (t == len || ++c == sizeof cut) break;
                for (const int to = cut[c] < len ? cut[c] : len; t < to; t++) other += __builtin_popcount(a[t] ^ b[-t]);
            }
        }
    }
    return best;
}

float rough_fit_thin(const rough_thin_t *r, const uint8_t *song, int n)
{
    static const uint8_t cut[] = { 6, 10, 16, 22, ROUGH_LONG };
    static const float least[] = { 0.3f, 0.9f, 1.2f, -99, -99 };
    float best = -9;
    n /= 2;
    for (int e = cut[0] - 1; e < n; e++)
        for (int p = 0; p < ROUGH_PHASES / 2; p++) {
            const int len = r->n[p] < e + 1 ? r->n[p] : e + 1;
            if (len < cut[0]) continue;
            const int8_t (*is)[256] = r->is[p];
            const uint8_t *b = song + e;
            int sum = is[0][b[0]] + is[1][b[-1]] + is[2][b[-2]] + is[3][b[-3]] + is[4][b[-4]] + is[5][b[-5]];
            for (int c = 0, t = cut[0]; ; ) {
                const float fit = (float)sum * r->by[p][t];
                if (t == cut[c] && fit < least[c]) break;
                if (fit > best) best = fit;
                if (t == len || ++c == sizeof cut) break;
                for (const int to = cut[c] < len ? cut[c] : len; t < to; t++) sum += is[t][b[-t]];
            }
        }
    return best;
}
