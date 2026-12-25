/* test_denoise speech.wav babble.wav out_dir: the voice filter against known noise. The speech (48 kHz mono, 16 bit)
 * starts and ends with silence. Writes noisy and filtered files to listen to. */
#include "soundkit/denoise.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

static void wav(const char *path, const int16_t *p, size_t n, uint32_t rate, uint16_t ch)
{
    FILE *f = fopen(path, "wb");
    CHECK(f);
    uint32_t bytes = (uint32_t)(n * ch * 2), riff = bytes + 36, sixteen = 16, bps = rate * ch * 2;
    uint16_t one = 1, align = (uint16_t)(ch * 2), bits = 16;
    fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&sixteen, 4, 1, f);
    fwrite(&one, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&rate, 4, 1, f); fwrite(&bps, 4, 1, f); fwrite(&align, 2, 1, f);
    fwrite(&bits, 2, 1, f); fwrite("data", 1, 4, f); fwrite(&bytes, 4, 1, f); fwrite(p, 2, n * ch, f);
    fclose(f);
}
static uint32_t s_seed = 1;
static float noise(void) { s_seed = s_seed * 1664525 + 1013904223; return (float)(int32_t)s_seed / 2147483648.0f; }
static double power(const int16_t *p, size_t n) { double s = 0; for (size_t i = 0; i < n; i++) s += (double)p[i] * p[i]; return s / (double)n + 1e-9; }
static double db(double r) { return 10 * log10(r); }

/* speech + noise in, 16 kHz out; blocks of 20 ms as on the device */
static int16_t *run(const int16_t *st, size_t n)
{
    dn_t *d = dn_create();
    CHECK(d);
    int16_t *out = calloc(n / 3 + 1, 2);
    for (size_t i = 0; i + 960 <= n; i += 960) CHECK(dn_process(d, st + 2 * i, 960, out + i / 3) == 320);
    dn_destroy(d);
    return out;
}
/* plain 16 kHz mono, without the filter */
static void plain(const int16_t *l, const int16_t *r, size_t step, size_t n, int16_t *out)
{
    static float h[193];
    float sum = 0;
    for (int i = 0; i < 193; i++) {
        float x = (float)i - 96, fc = 7000.0f / 48000, pi = 3.14159265f;
        h[i] = (i == 96 ? 2 * fc : sinf(2 * pi * fc * x) / (pi * x)) * (0.5f + 0.5f * cosf(pi * x / 97));
        sum += h[i];
    }
    for (size_t i = 0; i < n / 3; i++) {
        float s = 0;
        for (int k = 0; k < 193; k++) {
            long j = (long)(i * 3) + k - 96;
            if (j >= 0 && j < (long)n) s += h[k] / sum * ((float)l[(size_t)j * step] + (float)r[(size_t)j * step]) / 2;
        }
        out[i] = (int16_t)lrintf(s);
    }
}
/* signal-to-noise of `x` against the clean 16 kHz reference, best gain and delay removed */
static double snr(const int16_t *x, const int16_t *ref, size_t n)
{
    double best = -99;
    for (int lag = 140; lag <= 180; lag++) {
        double xy = 0, xx = 0, yy = 0;
        for (size_t i = 0; i + 200 < n; i++) { double a = x[i + (size_t)lag], b = ref[i]; xy += a * b; xx += a * a; yy += b * b; }
        double r2 = xy * xy / (xx * yy + 1e-9), s = db(r2 / (1 - r2 + 1e-12));
        if (s > best) best = s;
    }
    return best;
}

static int16_t *load(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    CHECK(f);
    uint32_t box[2];
    fseek(f, 12, SEEK_SET);
    while (fread(box, 4, 2, f) == 2 && memcmp(box, "data", 4)) fseek(f, (long)box[1], SEEK_CUR);
    *n = box[1] / 2 / 960 * 960;
    int16_t *p = malloc(*n * 2);
    CHECK(fread(p, 2, *n, f) == *n);
    fclose(f);
    return p;
}

int main(int argc, char **argv)
{
    CHECK(argc == 4);
    size_t n, nb;
    int16_t *sp = load(argv[1], &n), *people = load(argv[2], &nb), *st = malloc(n * 4);
    CHECK(nb >= n);
    const size_t quiet = 48000 * 2;                  /* silence at both ends */
    double ps = power(sp + quiet, n - 2 * quiet);

    int16_t *ref = calloc(n / 3 + 1, 2);
    plain(sp, sp, 1, n, ref);

    /* no noise: speech must come through as it was */
    for (size_t i = 0; i < n; i++) st[2 * i] = st[2 * i + 1] = sp[i];
    int16_t *out = run(st, n);
    double clean = snr(out, ref, n / 3), level = db(power(out + quiet / 3, (n - 2 * quiet) / 3) / power(ref + quiet / 3, (n - 2 * quiet) / 3));
    printf("clean speech: %.1f dB of change, level %+.1f dB\n", -clean, level);
    CHECK(clean > 15 && fabs(level) < 1);
    free(out);

    const char *name[] = { "hiss", "fan", "fan_hum", "people" };
    for (int kind = 0; kind < 4; kind++) {
        for (int at = 5; at <= 15; at += 10) {       /* the speech is this many dB louder than the noise */
            float *nl = malloc(n * 4), *nr = malloc(n * 4), l = 0, r = 0;
            double pn = 0;
            for (size_t i = 0; i < n; i++) {
                float a = noise(), b = noise();
                if (kind == 3) l = r = people[i];
                else if (kind) { l = 0.97f * l + a; r = 0.97f * r + b; } else { l = a; r = b; }
                float hum = kind == 2 ? 6 * sinf(2 * 3.14159265f * 120 * (float)(i % 48000) / 48000) : 0;
                nl[i] = l + hum; nr[i] = r + hum;
                pn += (double)nl[i] * nl[i];
            }
            float g = (float)sqrt(ps / (pn / (double)n) / pow(10, at / 10.0));
            for (size_t i = 0; i < n; i++) { st[2 * i] = (int16_t)fmaxf(-32768, fminf(32767, sp[i] + g * nl[i])); st[2 * i + 1] = (int16_t)fmaxf(-32768, fminf(32767, sp[i] + g * nr[i])); }
            /* what plain 16 kHz mono without the filter would have been */
            int16_t *raw = calloc(n / 3 + 200, 2);
            plain(st, st + 1, 2, n, raw + 160);
            out = run(st, n);
            double before = snr(raw, ref, n / 3), after = snr(out, ref, n / 3);
            double hush = db(power(raw + 16000, 14000) / power(out + 16000, 14000));
            printf("%-7s %2d dB: speech/noise %5.1f -> %5.1f dB, background in the pauses %.1f dB quieter\n", name[kind], at, before, after, hush);
            /* loud noise: speech must stand out more. Soft noise: the pauses get quiet, and what the filter
             * does to the speech stays small. Other people talking: nothing is promised but no harm. */
            if (kind < 3) CHECK(hush > 12 && (at == 5 ? after > before + 2 : after > before - 3));
            else CHECK(after > before - 3);
            char p[300];
            snprintf(p, sizeof p, "%s/%s%d_before.wav", argv[3], name[kind], at); wav(p, st, n, 48000, 2);
            snprintf(p, sizeof p, "%s/%s%d_after.wav", argv[3], name[kind], at); wav(p, out, n / 3, DN_RATE, 1);
            free(nl); free(nr); free(raw); free(out);
        }
    }

    /* full scale, digital silence and garbage must not upset it */
    for (size_t i = 0; i < 96000; i++) st[2 * i] = st[2 * i + 1] = i < 48000 ? 0 : (i / 40 % 2 ? 32767 : -32768);
    out = run(st, 96000);
    CHECK(power(out, 15000) < 1);
    free(out); free(sp); free(people); free(st); free(ref);
    printf("test_denoise OK\n");
    return 0;
}
