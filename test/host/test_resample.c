/* Host test for src/rec/resample.c: sine fidelity, streaming == one-shot, output count. */
#include "rec/resample.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
#define IN_N 44100

/* SNR of out[] against the best-fitting sine at f (least squares on sin/cos), skipping edges */
static double snr_db(const int16_t *x, size_t n, int stride, double f)
{
    double ss = 0, sc = 0, cc = 0, xs = 0, xc = 0;
    size_t a = 2000, b = n - 2000;
    for (size_t i = a; i < b; i++) {
        double t = 2 * M_PI * f * i / 48000.0, s = sin(t), c = cos(t), v = x[i * stride];
        ss += s * s; cc += c * c; sc += s * c; xs += v * s; xc += v * c;
    }
    double det = ss * cc - sc * sc, A = (xs * cc - xc * sc) / det, B = (xc * ss - xs * sc) / det;
    double sig = 0, err = 0;
    for (size_t i = a; i < b; i++) {
        double t = 2 * M_PI * f * i / 48000.0, fit = A * sin(t) + B * cos(t), v = x[i * stride];
        sig += fit * fit; err += (v - fit) * (v - fit);
    }
    return 10 * log10(sig / err);
}

int main(void)
{
    static int16_t in[IN_N * 2], out1[50000 * 2], out2[50000 * 2];
    const double freqs[] = { 1000, 10000, 19000 };
    for (size_t fi = 0; fi < 3; fi++) {
        for (int i = 0; i < IN_N; i++) {
            in[2 * i] = (int16_t)lrint(16000 * sin(2 * M_PI * freqs[fi] * i / 44100.0));
            in[2 * i + 1] = (int16_t)(-in[2 * i]);
        }
        rs_t *r = rs_create(2);
        CHECK(r);
        size_t n1 = rs_process(r, in, IN_N, out1, rs_max_out(IN_N));
        rs_destroy(r);

        /* streaming in awkward block sizes must give identical samples */
        r = rs_create(2);
        size_t n2 = 0, pos = 0, blk = 1;
        while (pos < IN_N) {
            size_t b = blk < IN_N - pos ? blk : IN_N - pos;
            n2 += rs_process(r, in + 2 * pos, b, out2 + 2 * n2, rs_max_out(b));
            pos += b;
            blk = blk * 3 % 1031 + 1;
        }
        rs_destroy(r);
        CHECK(n1 == n2);
        CHECK(memcmp(out1, out2, n1 * 4) == 0);
        CHECK(n1 >= 47999 && n1 <= 48001);
        double l = snr_db(out1, n1, 2, freqs[fi]), rr = snr_db(out1 + 1, n1, 2, freqs[fi]);
        printf("resample %5.0f Hz: %zu frames out, SNR L %.1f dB R %.1f dB\n", freqs[fi], n1, l, rr);
        CHECK(l > 75 && rr > 75);
    }

    /* 48 -> 44.1 kHz */
    {
        static int16_t in48[48000 * 2], out44[46000 * 2];
        for (int i = 0; i < 48000; i++) in48[2 * i] = in48[2 * i + 1] = (int16_t)lrint(16000 * sin(2 * M_PI * 1000.0 * i / 48000.0));
        rs_t *d = rs_create_rate(2, 48000, 44100);
        CHECK(d);
        size_t n = rs_process(d, in48, 48000, out44, rs_max_out(48000));
        rs_destroy(d);
        CHECK(n >= 44099 && n <= 44101);
        /* fit at 44.1 kHz: reuse snr_db by rescaling the frequency */
        double snr = snr_db(out44, n, 2, 1000.0 * 48000.0 / 44100.0);
        printf("resample 48k->44.1k 1000 Hz: %zu frames, SNR %.1f dB\n", n, snr);
        CHECK(snr > 75);
        CHECK(rs_create_rate(2, 96000, 48000) == NULL);
    }

    /* the lower MP3 rates, to both link rates */
    {
        static const uint32_t lows[] = { 8000, 11025, 12000, 16000, 22050, 24000, 32000 };
        static int16_t lin[32000 * 2], lout[48100 * 2];
        for (size_t k = 0; k < 14; k++) {
            uint32_t ir = lows[k / 2], or_ = k & 1 ? 48000 : 44100;
            for (uint32_t i = 0; i < ir; i++) lin[2 * i] = lin[2 * i + 1] = (int16_t)lrint(16000 * sin(2 * M_PI * 1000.0 * i / ir));
            rs_t *d = rs_create_rate(2, ir, or_);
            CHECK(d && rs_max_out_of(d, ir) <= 48100);
            size_t n = rs_process(d, lin, ir, lout, rs_max_out_of(d, ir));
            rs_destroy(d);
            CHECK(n + 1 >= or_ && n <= or_ + 1);
            double snr = snr_db(lout, n, 2, 1000.0 * 48000.0 / or_);
            printf("resample %u -> %u: SNR %.1f dB\n", (unsigned)ir, (unsigned)or_, snr);
            CHECK(snr > 65);
        }
    }

    /* mono path */
    int16_t mono[4410], mout[4900];
    for (int i = 0; i < 4410; i++) mono[i] = (int16_t)lrint(8000 * sin(2 * M_PI * 440 * i / 44100.0));
    rs_t *m = rs_create(1);
    CHECK(rs_process(m, mono, 4410, mout, rs_max_out(4410)) >= 4799);
    rs_destroy(m);
    puts("test_resample OK");
    return 0;
}
