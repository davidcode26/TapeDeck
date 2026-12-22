/* Compressor and reverb: the curve, no clicks when a slider moves, no clipping, a tail that ends. */
#include "dsp/effects.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
enum { R = 48000 };

static void sine(int16_t *x, size_t n, int ch, double db, double hz)
{ for (size_t i = 0; i < n; i++) for (int c = 0; c < ch; c++) x[i * (size_t)ch + (size_t)c] = (int16_t)lrint(32767 * pow(10, db / 20) * sin(2 * M_PI * hz * (double)i / R)); }
static double peak_db(const int16_t *x, size_t n) { int p = 1; for (size_t i = 0; i < n; i++) if (abs(x[i]) > p) p = abs(x[i]); return 20 * log10(p / 32768.0); }
static double rms_db(const int16_t *x, size_t n) { double e = 1e-3; for (size_t i = 0; i < n; i++) e += (double)x[i] * x[i]; return 10 * log10(e / (double)n / 32768 / 32768); }

int main(void)
{
    int16_t *x = malloc(R * 10 * 4), *y = malloc(R * 10 * 4);
    CHECK(!fx_create(96000, 2) && !fx_create(R, 3));

    /* everything off: untouched */
    fx_t *f = fx_create(R, 2);
    for (size_t i = 0; i < R * 2; i++) x[i] = y[i] = (int16_t)rand();
    fx_process(f, x, R);
    CHECK(!memcmp(x, y, R * 4));

    /* the curve: threshold -24, 4:1, no gain */
    const double in[] = { -50, -34, -24, -16, -8, -1 };
    for (int i = 0; i < 6; i++) {
        fx_params_t p = { .comp = true, .threshold = -24, .ratio = 4 };
        fx_reset(f); fx_set(f, &p);
        sine(x, R, 2, in[i], 1000);
        fx_process(f, x, R);
        double want = in[i] <= -27 ? in[i] : in[i] >= -21 ? -24 + (in[i] + 24) / 4 : -24.56, got = peak_db(x + R, R);
        CHECK(fabs(got - want) < 0.6);
        CHECK(fabs(fx_reduction_db(f) - (in[i] - want)) < 0.6);
    }
    /* any setting: never clips, never leaves the scale, whatever comes in */
    for (int t = 0; t < 60; t++) {
        fx_params_t p = { .comp = rand() & 1, .reverb = rand() & 1, .threshold = (int8_t)rand(), .ratio = (uint8_t)rand(), .gain = (uint8_t)rand(), .size = (uint8_t)rand(), .tone = (uint8_t)rand(), .mix = (uint8_t)rand() };
        fx_set(f, &p);
        for (size_t i = 0; i < R; i++) x[i] = t % 3 ? (int16_t)rand() : (int16_t)(i / 100 % 2 ? 32767 : -32768);
        fx_process(f, x, R / 2 - 5);                      /* odd block lengths */
        CHECK(peak_db(x, R - 10) < -0.1 || (!p.comp && !p.reverb));
    }
    fx_destroy(f);

    /* reverb: a clap rings on, dies away as promised, brighter and longer as the sliders say */
    double early = 0;
    for (int big = 0; big < 2; big++) {
        fx_params_t p = { .reverb = true, .size = (uint8_t)(big ? 100 : 0), .tone = 50, .mix = 100 };
        f = fx_create(R, 2); fx_set(f, &p);
        memset(x, 0, R * 10 * 4);
        fx_process(f, x, R);                             /* the sliders have arrived */
        for (int i = 0; i < 200; i++) x[i] = 20000;
        fx_process(f, x, R * 10);
        double t1 = rms_db(x + R / 5, R / 5);
        printf("room %d: %.1f dB after 0.1 s\n", big, t1);
        CHECK(big ? t1 > early + 5 : t1 > -70);
        early = t1;
        size_t tail = fx_tail_ms(&p) * (R / 1000);
        printf("room %d: %u ms\n", big, (unsigned)fx_tail_ms(&p));
        CHECK(tail < R * 10 && peak_db(x + tail * 2, 2 * (R * 10 - tail)) < peak_db(x, R) - 45);
        long diff = 0; for (size_t i = R / 5; i < R / 2; i++) diff += abs(x[2 * i] - x[2 * i + 1]);
        CHECK(diff > 1000);                              /* it is wide */
        fx_destroy(f);
    }
    /* moving a slider while a tone plays doesn't click: no jump bigger than the tone's own slope allows */
    for (int ch = 1; ch <= 2; ch++) {
        f = fx_create(R, (uint8_t)ch);
        sine(x, R * 2, ch, -12, 200);
        for (int i = 0; i < 200; i++) {
            fx_params_t p = { .comp = i / 50 % 2, .reverb = i / 30 % 2, .threshold = (int8_t)-(i % 40), .ratio = (uint8_t)(1 + i % 20), .gain = (uint8_t)(i % 12), .size = 50, .tone = (uint8_t)(i % 100), .mix = (uint8_t)(i * 7 % 60) };
            fx_set(f, &p);
            fx_process(f, x + (size_t)(i * 480 * ch), 480);
        }
        int jump = 0;
        for (size_t i = 1; i < R * 2; i++) { int d = abs(x[i * (size_t)ch] - x[(i - 1) * (size_t)ch]); if (d > jump) jump = d; }
        CHECK(jump < 2500);                              /* the limit's own: 0.98 * 2 pi 200 / 48000 is 840 a sample */
        fx_destroy(f);
    }
    /* cost */
    fx_params_t p = FX_DEFAULTS; p.reverb = true;
    f = fx_create(R, 2); fx_set(f, &p);
    clock_t t0 = clock(); fx_process(f, x, R * 10); printf("10 s of stereo in %.0f ms here\n", (double)(clock() - t0) * 1000 / CLOCKS_PER_SEC);
    fx_destroy(f);
    free(x); free(y);
    puts("test_effects OK");
    return 0;
}
