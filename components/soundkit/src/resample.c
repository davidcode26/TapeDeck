#include "soundkit/resample.h"
#include <math.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#define TAPS    56         /* per phase going up; going down, as many more as the ratio */
#define PHASES  640        /* 11.025 -> 48 kHz. Pairs that need more get these many, and what lies between them */
#define TABLES  12         /* kept for the next time; one that is in use is never thrown out */
#define RATE_LO 8000
#define RATE_HI 192000

/* A filter for a pair of rates, worked out when first asked for and shared by all that use it. */
typedef struct {
    uint32_t in, out;
    uint32_t phases;
    int      taps, qbits;  /* qbits: the scale. A narrow filter has small coefficients: they get more bits, and the sum 64 */
    bool     between;      /* there are phases + 1, to go from one to the next */
    int      users;
    uint32_t used;         /* when last */
    int16_t *coef;         /* [phases][taps] */
} table_t;

static table_t s_tab[TABLES];
static uint32_t s_clock;
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;      /* the player, a job and the monitor may ask at once */

static float bessel_i0(float x)
{
    float sum = 1, term = 1;
    for (int k = 1; k < 40 && term > sum * 1e-8f; k++) {
        term *= (x / (2 * (float)k)) * (x / (2 * (float)k));
        sum += term;
    }
    return sum;
}

/* A windowed sinc. fc: cutoff as a part of the input rate. */
static bool build(table_t *t, double fc)
{
    const int P = (int)t->phases, rows = P + t->between, taps = t->taps;
    int16_t *c = malloc(sizeof(int16_t) * (size_t)rows * (size_t)taps);
    float *h = malloc(sizeof(float) * (size_t)taps);
    if (!c || !h) { free(c); free(h); return false; }
    const float center = (float)(P * taps - 1) / 2, beta = 8.0f;        /* ~80 dB stopband */
    const float i0b = bessel_i0(beta), w = 2 * (float)M_PI * (float)(fc / P);
    for (int p = 0; p < rows; p++) {
        float sum = 0;
        for (int k = 0; k < taps; k++) {
            const float x = (float)(p + k * P) - center, r = x / center;
            const float sinc = fabsf(x) < 1e-3f ? w : sinf(w * x) / x;
            h[k] = sinc * bessel_i0(beta * sqrtf(fmaxf(0, 1 - r * r))) / i0b;
            sum += h[k];
        }
        /* normalise each phase to unity DC gain so there is no phase-dependent ripple */
        for (int k = 0; k < taps; k++) c[p * taps + k] = (int16_t)lrintf(h[k] / sum * (float)(1 << t->qbits));
    }
    free(h);
    t->coef = c;
    return true;
}

static table_t *table_get(uint32_t in, uint32_t out, uint32_t L)
{
    table_t *t = NULL;
    pthread_mutex_lock(&s_lock);
    for (int i = 0; i < TABLES && !t; i++) if (s_tab[i].coef && s_tab[i].in == in && s_tab[i].out == out) t = &s_tab[i];
    if (!t) {
        for (int i = 0; i < TABLES; i++) {
            table_t *x = &s_tab[i];
            if (!x->users && (!t || !x->coef || (t->coef && x->used < t->used))) t = x;
        }
        if (t) {
            free(t->coef);
            const double down = (double)in / out;
            *t = (table_t){ .in = in, .out = out, .phases = L, .taps = TAPS, .qbits = 14 };     /* 14: keeps the int32 sum clear of overflow */
            if (down > 1.1) t->taps = ((int)ceil(TAPS * down) + 1) & ~1;
            for (double d = down; d >= 2 && t->qbits < 18; d /= 2) t->qbits++;
            if (L > PHASES) {
                t->between = true;
                t->phases = PHASES * TAPS / (uint32_t)t->taps;          /* the lower the cutoff, the closer they are alike */
                if (t->phases < 32) t->phases = 32;
            }
            /* up: images above the input's band go; down: must stop before half the output rate */
            if (!build(t, down < 1 ? 22000.0 / 44100.0 : 20500.0 / 44100.0 / down)) t = NULL;
        }
    }
    if (t) { t->users++; t->used = ++s_clock; }
    pthread_mutex_unlock(&s_lock);
    return t;
}

struct rs {
    uint8_t  ch;
    uint32_t L, M;
    table_t *tab;
    int16_t *mid;          /* coefficients between two phases, if that is needed */
    int16_t *buf;          /* history (taps-1 frames) + current input, interleaved */
    size_t   cap;          /* frames */
    uint32_t pos, phase;   /* the next output is phase/L after input frame pos of the next block */
};

rs_t *rs_create_rate(uint8_t channels, uint32_t in_rate, uint32_t out_rate)
{
    if (channels < 1 || channels > 32 || in_rate == out_rate) return NULL;
    if (in_rate < RATE_LO || in_rate > RATE_HI || out_rate < RATE_LO || out_rate > RATE_HI) return NULL;
    uint32_t a = in_rate, b = out_rate;
    while (b) { uint32_t t = a % b; a = b; b = t; }
    rs_t *r = calloc(1, sizeof *r);
    if (!r) return NULL;
    r->ch = channels;
    r->L = out_rate / a;
    r->M = in_rate / a;
    r->tab = table_get(in_rate, out_rate, r->L);
    if (r->tab && r->tab->between) r->mid = malloc(sizeof(int16_t) * (size_t)r->tab->taps);
    if (!r->tab || (r->tab->between && !r->mid)) { rs_destroy(r); return NULL; }
    return r;
}

rs_t *rs_create(uint8_t channels) { return rs_create_rate(channels, 44100, 48000); }

void rs_reset(rs_t *r)
{
    if (r->buf) memset(r->buf, 0, sizeof(int16_t) * r->ch * (size_t)(r->tab->taps - 1));
    r->pos = r->phase = 0;
}

size_t rs_max_out(size_t in_frames) { return in_frames * 160 / 147 + 2; }
size_t rs_max_out_of(const rs_t *r, size_t in_frames) { return (size_t)((uint64_t)in_frames * r->L / r->M) + 2; }

static int16_t clip(int32_t v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)v; }

/* one output frame; x: the newest input it needs */
static void fir(const int16_t *h, int taps, int q, const int16_t *x, size_t ch, int16_t *out)
{
    if (q > 14) {
        const int64_t half = 1 << (q - 1);
        for (size_t c = 0; c < ch; c++) {
            const int16_t *y = x + c;
            int64_t a = half;
            for (int k = 0; k < taps; k++, y -= ch) a += h[k] * *y;
            a >>= q;
            out[c] = a > 32767 ? 32767 : a < -32768 ? -32768 : (int16_t)a;
        }
    } else if (ch == 2) {
        int32_t a = 1 << (q - 1), b = a;
        for (int k = 0; k < taps; k++) {
            a += h[k] * x[-2 * k];
            b += h[k] * x[-2 * k + 1];
        }
        out[0] = clip(a >> q);
        out[1] = clip(b >> q);
    } else {
        for (size_t c = 0; c < ch; c++) {
            const int16_t *y = x + c;
            int32_t a = 1 << (q - 1);
            for (int k = 0; k < taps; k++, y -= ch) a += h[k] * *y;
            out[c] = clip(a >> q);
        }
    }
}

size_t rs_process(rs_t *r, const int16_t *in, size_t in_frames, int16_t *out, size_t out_cap)
{
    const table_t *t = r->tab;
    const int taps = t->taps;
    const size_t hist = (size_t)taps - 1, ch = r->ch;
    if (hist + in_frames > r->cap) {
        size_t cap = hist + in_frames;
        int16_t *nb = realloc(r->buf, sizeof(int16_t) * ch * cap);
        if (!nb) return 0;
        if (!r->buf) memset(nb, 0, sizeof(int16_t) * ch * hist);
        r->buf = nb;
        r->cap = cap;
    }
    memcpy(r->buf + hist * ch, in, sizeof(int16_t) * ch * in_frames);

    const uint32_t whole = r->M / r->L, part = r->M % r->L;
    size_t n = 0;
    /* output at input position pos + phase/L needs frames pos-taps+1 .. pos */
    while (n < out_cap && r->pos < in_frames) {
        const int16_t *h;
        if (t->between) {
            const float at = (float)r->phase / (float)r->L * (float)t->phases;
            const uint32_t p = (uint32_t)at < t->phases ? (uint32_t)at : t->phases - 1;
            const int32_t f = (int32_t)((at - (float)p) * 32768);
            const int16_t *a = t->coef + p * (uint32_t)taps, *b = a + taps;
            for (int k = 0; k < taps; k++) r->mid[k] = (int16_t)(a[k] + (((b[k] - a[k]) * f + 16384) >> 15));
            h = r->mid;
        } else h = t->coef + r->phase * (uint32_t)taps;
        fir(h, taps, t->qbits, r->buf + (hist + r->pos) * ch, ch, out + n * ch);
        n++;
        r->pos += whole;
        if ((r->phase += part) >= r->L) { r->phase -= r->L; r->pos++; }
    }
    /* keep the last taps-1 frames as history and rebase */
    memmove(r->buf, r->buf + in_frames * ch, sizeof(int16_t) * ch * hist);
    r->pos = r->pos >= in_frames ? r->pos - (uint32_t)in_frames : 0;       /* < only if out_cap was too small */
    return n;
}

void rs_destroy(rs_t *r)
{
    if (!r) return;
    if (r->tab) {
        pthread_mutex_lock(&s_lock);
        r->tab->users--;                        /* the filter stays for the next one */
        pthread_mutex_unlock(&s_lock);
    }
    free(r->mid);
    free(r->buf);
    free(r);
}

uint8_t rs_channels(const rs_t *r) { return r ? r->ch : 0; }
