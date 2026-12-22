#include "resample.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define TAPS  56           /* per phase */
#define LMAX  640          /* 11.025 -> 48 kHz */
#define RATIOS 16          /* every rate pair there is: 7 low rates x 2, and 44.1 <-> 48 */
#define QBITS 14           /* coefficient scale; keeps the int32 sum clear of overflow */

/* [L][TAPS] per rate pair, shared by all instances and never freed */
static struct { uint32_t in, out; int16_t *coef; } s_tab[RATIOS];

static double bessel_i0(double x)
{
    double sum = 1, term = 1;
    for (int k = 1; k < 40; k++) {
        term *= (x / (2 * k)) * (x / (2 * k));
        sum += term;
        if (term < sum * 1e-13) break;
    }
    return sum;
}

/* fc_hz: cutoff; in_hz: input rate. Upsampled rate = in_hz * L. */
static int16_t *build_coefs(int L, double fc_hz, double in_hz)
{
    int16_t *c = malloc(sizeof(int16_t) * L * TAPS);
    if (!c) return NULL;
    const int n = L * TAPS;
    const double center = (n - 1) / 2.0;
    const double fc = fc_hz / (in_hz * L);          /* cutoff, cycles per upsampled sample */
    const double beta = 8.0;                        /* ~80 dB stopband */
    const double i0b = bessel_i0(beta);
    for (int p = 0; p < L; p++) {
        double h[TAPS], sum = 0;
        for (int k = 0; k < TAPS; k++) {
            double t = p + (double)k * L - center;
            double sinc = t == 0 ? 2 * fc : sin(2 * M_PI * fc * t) / (M_PI * t);
            double r = (p + (double)k * L - center) / center;
            double win = bessel_i0(beta * sqrt(fmax(0.0, 1 - r * r))) / i0b;
            h[k] = L * sinc * win;
            sum += h[k];
        }
        /* normalise each phase to unity DC gain so there is no phase-dependent ripple */
        for (int k = 0; k < TAPS; k++) c[p * TAPS + k] = (int16_t)lrint(h[k] / sum * (1 << QBITS));
    }
    return c;
}

struct rs {
    uint8_t  ch;
    uint32_t L, M;
    const int16_t *coef;
    int16_t *buf;          /* history (TAPS-1 frames) + current input, interleaved */
    size_t   cap;          /* frames */
    uint32_t pos;          /* phase accumulator in 1/L input samples, relative to buf frame TAPS-1 */
};

rs_t *rs_create_rate(uint8_t channels, uint32_t in_rate, uint32_t out_rate)
{
    if (channels < 1 || channels > 2) return NULL;
    if (in_rate < 8000 || in_rate > 48000 || out_rate < 44100 || out_rate > 48000 || in_rate == out_rate) return NULL;
    uint32_t a = in_rate, b = out_rate;
    while (b) { uint32_t t = a % b; a = b; b = t; }
    const uint32_t L = out_rate / a, M = in_rate / a;
    if (L > LMAX) return NULL;
    int i = 0;
    while (i < RATIOS && s_tab[i].coef && (s_tab[i].in != in_rate || s_tab[i].out != out_rate)) i++;
    if (i == RATIOS) return NULL;
    if (!s_tab[i].coef) {
        /* up: images above the input's band go; down: must stop before half the output rate */
        double fc = out_rate > in_rate ? in_rate * (22000.0 / 44100.0) : out_rate * (20500.0 / 44100.0);
        s_tab[i].coef = build_coefs((int)L, fc, in_rate);
        s_tab[i].in = in_rate;
        s_tab[i].out = out_rate;
    }
    const int16_t *coef = s_tab[i].coef;
    if (!coef) return NULL;
    rs_t *r = calloc(1, sizeof *r);
    if (!r) return NULL;
    r->ch = channels;
    r->L = L;
    r->M = M;
    r->coef = coef;
    rs_reset(r);
    return r;
}

rs_t *rs_create(uint8_t channels) { return rs_create_rate(channels, 44100, 48000); }

void rs_reset(rs_t *r)
{
    if (r->buf) memset(r->buf, 0, sizeof(int16_t) * r->ch * (TAPS - 1));
    r->pos = 0;
}

size_t rs_max_out(size_t in_frames) { return in_frames * 160 / 147 + 2; }
size_t rs_max_out_of(const rs_t *r, size_t in_frames) { return in_frames * r->L / r->M + 2; }

static int16_t clip(int32_t v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)v; }

size_t rs_process(rs_t *r, const int16_t *in, size_t in_frames, int16_t *out, size_t out_cap)
{
    const size_t hist = TAPS - 1, ch = r->ch;
    if (hist + in_frames > r->cap) {
        size_t cap = hist + in_frames;
        int16_t *nb = realloc(r->buf, sizeof(int16_t) * ch * cap);
        if (!nb) return 0;
        if (!r->buf) memset(nb, 0, sizeof(int16_t) * ch * hist);
        r->buf = nb;
        r->cap = cap;
    }
    memcpy(r->buf + hist * ch, in, sizeof(int16_t) * ch * in_frames);

    size_t n = 0;
    /* output at input position idx + phase/L needs frames idx-TAPS+1 .. idx */
    while (n < out_cap) {
        size_t idx = r->pos / r->L;
        if (idx >= in_frames) break;
        const int16_t *h = r->coef + (r->pos % r->L) * TAPS;
        const int16_t *x = r->buf + (hist + idx) * ch;
        if (ch == 2) {
            int32_t a = 0, b = 0;
            for (int k = 0; k < TAPS; k++) {
                a += h[k] * x[-2 * k];
                b += h[k] * x[-2 * k + 1];
            }
            out[2 * n] = clip((a + (1 << (QBITS - 1))) >> QBITS);
            out[2 * n + 1] = clip((b + (1 << (QBITS - 1))) >> QBITS);
        } else {
            int32_t a = 0;
            for (int k = 0; k < TAPS; k++) a += h[k] * x[-k];
            out[n] = clip((a + (1 << (QBITS - 1))) >> QBITS);
        }
        n++;
        r->pos += r->M;
    }
    /* keep the last TAPS-1 frames as history and rebase the accumulator */
    memmove(r->buf, r->buf + in_frames * ch, sizeof(int16_t) * ch * hist);
    uint32_t consumed = (uint32_t)(in_frames * r->L);
    r->pos = r->pos >= consumed ? r->pos - consumed : 0;   /* < only if out_cap was too small */
    return n;
}

void rs_destroy(rs_t *r)
{
    if (!r) return;
    free(r->buf);
    free(r);
}

uint8_t rs_channels(const rs_t *r) { return r ? r->ch : 0; }
