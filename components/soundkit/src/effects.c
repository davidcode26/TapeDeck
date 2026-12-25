/*
 * Equalizer: a low shelf, three bells and a high shelf (Robert Bristow-Johnson's biquads). A knob glides there.
 * Compressor: one gain for both channels, from the louder one, so the picture doesn't wander; a soft
 * knee 6 dB wide; 5 ms attack, 150 ms release. The gain is worked out every 16 samples and glides.
 * Reverb: Jezar's public-domain "Freeverb" layout: eight damped combs side by side and four allpasses
 * in a row per channel, the right channel's 23 samples longer.
 */
#include "soundkit/effects.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define STEP   16
#define COMBS  8
#define ALLS   4
#define SPREAD 23
#define KNEE   6.0f
#define BANDS  FX_BANDS

static const uint16_t k_comb[COMBS] = { 1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617 };   /* at 44.1 kHz */
static const uint16_t k_all[ALLS]   = { 556, 441, 341, 225 };

typedef struct { float *b; uint32_t n, i; float lp; } line_t;
typedef struct { float oct, q, db, b0, b1, b2, a1, a2, z[2][2]; } band_t;     /* oct (log2 of Hz), q, db: where they are on their way */

struct fx {
    uint32_t rate;
    uint8_t  ch;
    fx_params_t p;
    band_t   eq[BANDS];
    struct { float oct, q; } want[BANDS];
    float    env_db, gain, att, rel;              /* compressor */
    float    lim, lim_rel;                        /* limiter */
    float    wet, dry, feed, damp;                /* reverb, gliding to what p asks for */
    line_t   comb[2][COMBS], all[2][ALLS];
    float   *mem;
    size_t   nmem;
};

fx_t *fx_create(uint32_t rate, uint8_t ch)
{
    if (!ch || ch > 2 || rate < 8000 || rate > 48000) return NULL;
    fx_t *f = calloc(1, sizeof *f);
    if (!f) return NULL;
    f->rate = rate;
    f->ch = ch;
    size_t n = 0;
    for (int c = 0; c < ch; c++) {
        for (int i = 0; i < COMBS; i++) n += f->comb[c][i].n = (uint32_t)((uint64_t)(k_comb[i] + c * SPREAD) * rate / 44100);
        for (int i = 0; i < ALLS; i++) n += f->all[c][i].n = (uint32_t)((uint64_t)(k_all[i] + c * SPREAD) * rate / 44100);
    }
    f->mem = malloc(n * sizeof(float));
    if (!f->mem) { free(f); return NULL; }
    f->nmem = n;
    float *m = f->mem;
    for (int c = 0; c < ch; c++) {
        for (int i = 0; i < COMBS; i++) { f->comb[c][i].b = m; m += f->comb[c][i].n; }
        for (int i = 0; i < ALLS; i++) { f->all[c][i].b = m; m += f->all[c][i].n; }
    }
    f->att = 1 - expf(-(float)STEP / (0.005f * (float)rate));
    f->rel = 1 - expf(-(float)STEP / (0.150f * (float)rate));
    f->lim_rel = 1 - expf(-1.0f / (0.100f * (float)rate));
    fx_reset(f);
    return f;
}

void fx_destroy(fx_t *f)
{
    if (!f) return;
    free(f->mem);
    free(f);
}

void fx_reset(fx_t *f)
{
    memset(f->mem, 0, f->nmem * sizeof(float));
    for (int c = 0; c < f->ch; c++) for (int i = 0; i < COMBS; i++) f->comb[c][i].lp = 0;
    for (int i = 0; i < BANDS; i++) { f->eq[i].db = 0; memset(f->eq[i].z, 0, sizeof f->eq[i].z); }
    f->env_db = 0;
    f->gain = f->lim = f->dry = 1;
    f->wet = 0;
    f->feed = 0.7f;
}

static int lim(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static fx_band_t band_ok(const fx_band_t *b, int i)
{
    const bool end = i == 0 || i == BANDS - 1;
    return (fx_band_t){ (uint16_t)lim(b->hz, 20, 20000), (int8_t)lim(b->gain, -12, 12), (uint8_t)lim(b->width, 3, end ? 14 : 100) };
}

void fx_set(fx_t *f, const fx_params_t *p)
{
    f->p = *p;
    f->p.threshold = (int8_t)lim(p->threshold, -50, 0);
    f->p.ratio = (uint8_t)lim(p->ratio, 1, 20);
    f->p.gain = (uint8_t)lim(p->gain, 0, 24);
    f->p.size = (uint8_t)lim(p->size, 0, 100);
    f->p.tone = (uint8_t)lim(p->tone, 0, 100);
    f->p.mix = (uint8_t)lim(p->mix, 0, 100);
    for (int i = 0; i < BANDS; i++) {
        f->p.band[i] = band_ok(&p->band[i], i);
        f->want[i].oct = log2f(f->p.band[i].hz);
        f->want[i].q = f->p.band[i].width / 10.0f;
    }
}

static float feed_of(const fx_params_t *p) { return 0.70f + 0.27f * (float)p->size / 100; }

uint32_t fx_tail_ms(const fx_params_t *p)
{
    if (!p->reverb || !p->mix) return 0;
    /* to -60 dB in the longest comb: 37 ms a round */
    return (uint32_t)(37.0f * 6.908f / -logf(feed_of(p)));
}

float fx_reduction_db(const fx_t *f) { return f->p.comp ? -f->env_db : 0; }

/* dB the compressor wants to change a sound of level l by */
static float curve(const fx_params_t *p, float l)
{
    float over = l - (float)p->threshold, slope = 1.0f / (float)p->ratio - 1;
    if (over <= -KNEE / 2) return 0;
    if (over >= KNEE / 2) return slope * over;
    over += KNEE / 2;
    return slope * over * over / (2 * KNEE);
}

static void shape(band_t *b, int i, uint32_t rate)
{
    const float w = 2 * 3.14159265f * fminf(exp2f(b->oct) / (float)rate, 0.45f);
    const float A = powf(10, b->db / 40), c = cosf(w), al = sinf(w) / (2 * b->q);
    float b0, b1, b2, a0, a1, a2;
    if (i > 0 && i < BANDS - 1) {
        b0 = 1 + al * A; b1 = -2 * c; b2 = 1 - al * A;
        a0 = 1 + al / A; a1 = -2 * c; a2 = 1 - al / A;
    } else {
        const float s = i ? -1 : 1, r = 2 * sqrtf(A) * al;       /* the high shelf is the low one mirrored */
        b0 = A * ((A + 1) - s * (A - 1) * c + r);
        b1 = s * 2 * A * ((A - 1) - s * (A + 1) * c);
        b2 = A * ((A + 1) - s * (A - 1) * c - r);
        a0 = (A + 1) + s * (A - 1) * c + r;
        a1 = -s * 2 * ((A - 1) + s * (A + 1) * c);
        a2 = (A + 1) + s * (A - 1) * c - r;
    }
    b->b0 = b0 / a0; b->b1 = b1 / a0; b->b2 = b2 / a0; b->a1 = a1 / a0; b->a2 = a2 / a0;
}

/* a bit of the way to where it should be; there when it is close */
static bool glide(float *v, float to, float close)
{
    if (*v == to) return false;
    *v += 0.02f * (to - *v);
    if (fabsf(*v - to) < close) *v = to;
    return true;
}

static void equalize(fx_t *f, float *x, size_t n)
{
    for (int k = 0; k < BANDS; k++) {
        band_t *b = &f->eq[k];
        const fx_band_t *p = &f->p.band[k];
        const float to = f->p.eq ? p->gain : 0;
        const float oct = to == 0 ? b->oct : f->want[k].oct, q = to == 0 ? b->q : f->want[k].q;     /* one that fades out stays where it is */
        if (b->db == 0) { if (to == 0) continue; b->oct = oct; b->q = q; }          /* silent: it can start in the right place */
        const bool g = glide(&b->db, to, 0.01f), o = glide(&b->oct, oct, 0.001f), w = glide(&b->q, q, 0.005f);
        if (g || o || w) shape(b, k, f->rate);
        if (b->db == 0) { memset(b->z, 0, sizeof b->z); continue; }
        for (int c = 0; c < f->ch; c++) {
            float z1 = b->z[c][0], z2 = b->z[c][1];
            for (size_t i = 0; i < n; i++) {
                const float in = x[i * f->ch + (size_t)c] + 1e-18f, y = b->b0 * in + z1;
                z1 = b->b1 * in - b->a1 * y + z2;
                z2 = b->b2 * in - b->a2 * y;
                x[i * f->ch + (size_t)c] = y;
            }
            b->z[c][0] = z1; b->z[c][1] = z2;
        }
    }
}

static bool level(const fx_t *f)
{
    for (int k = 0; k < BANDS; k++) if (f->eq[k].db != 0 || (f->p.eq && f->p.band[k].gain)) return false;
    return true;
}

float fx_eq_db(const fx_params_t *p, uint32_t rate, float hz)
{
    const float w = 2 * 3.14159265f * hz / (float)rate, c1 = cosf(w), s1 = sinf(w), c2 = cosf(2 * w), s2 = sinf(2 * w);
    float db = 0;
    for (int i = 0; i < BANDS; i++) {
        const fx_band_t v = band_ok(&p->band[i], i);
        if (!v.gain) continue;
        band_t b = { .oct = log2f(v.hz), .q = v.width / 10.0f, .db = v.gain };
        shape(&b, i, rate);
        const float nr = b.b0 + b.b1 * c1 + b.b2 * c2, ni = b.b1 * s1 + b.b2 * s2, dr = 1 + b.a1 * c1 + b.a2 * c2, di = b.a1 * s1 + b.a2 * s2;
        db += 10 * log10f((nr * nr + ni * ni) / (dr * dr + di * di));
    }
    return db;
}

static void compress(fx_t *f, float *x, size_t n)
{
    float pk = 0, want = 1;
    for (size_t i = 0; i < n * f->ch; i++) if (fabsf(x[i]) > pk) pk = fabsf(x[i]);
    if (f->p.comp) {
        float d = curve(&f->p, pk > 1e-6f ? 20 * log10f(pk) : -120) - f->env_db;
        f->env_db += d * (d < 0 ? f->att : f->rel);
        want = powf(10, (f->env_db + (float)f->p.gain) / 20);
    } else {
        f->env_db = 0;
    }
    if (want == 1 && f->gain == 1) return;
    float g = f->gain, step = (want - g) / STEP;
    for (size_t i = 0; i < n; i++) {
        g += step;
        for (int c = 0; c < f->ch; c++) x[i * f->ch + (size_t)c] *= g;
    }
    f->gain = n == STEP ? want : g;
    if (fabsf(f->gain - 1) < 1e-6f) f->gain = 1;
}

static void reverb(fx_t *f, float *x, size_t n)
{
    float wet = f->p.reverb ? (float)f->p.mix / 100 : 0;
    if (wet == 0 && f->wet < 1e-4f) { f->wet = 0; f->dry = 1; return; }
    const float k = 0.01f;                        /* a knob takes some 30 ms to arrive */
    f->wet += k * (wet - f->wet);
    f->dry += k * (1 - 0.6f * wet - f->dry);
    f->feed += k * (feed_of(&f->p) - f->feed);
    f->damp += k * (0.7f - 0.65f * (float)f->p.tone / 100 - f->damp);
    const float feed = f->feed, damp = f->damp;
    for (size_t i = 0; i < n; i++) {
        float *s = x + i * f->ch;
        float in = (f->ch == 2 ? s[0] + s[1] : 2 * s[0]) * 0.02f + 1e-18f;      /* never quite zero: denormals are slow */
        for (int c = 0; c < f->ch; c++) {
            float out = 0;
            for (int k2 = 0; k2 < COMBS; k2++) {
                line_t *l = &f->comb[c][k2];
                float y = l->b[l->i];
                l->lp = y + damp * (l->lp - y);
                l->b[l->i] = in + feed * l->lp;
                if (++l->i == l->n) l->i = 0;
                out += y;
            }
            for (int k2 = 0; k2 < ALLS; k2++) {
                line_t *l = &f->all[c][k2];
                float y = l->b[l->i];
                l->b[l->i] = out + 0.5f * y;
                if (++l->i == l->n) l->i = 0;
                out = y - out;
            }
            s[c] = f->dry * s[c] + 2 * f->wet * out;
        }
    }
}

void fx_process(fx_t *f, int16_t *pcm, size_t frames)
{
    if (level(f) && !f->p.comp && !f->p.reverb && f->wet == 0 && f->gain == 1 && f->lim > 0.9999f) return;      /* bit for bit */
    float x[STEP * 2];
    const uint8_t ch = f->ch;
    while (frames) {
        size_t n = frames < STEP ? frames : STEP;
        for (size_t i = 0; i < n * ch; i++) x[i] = (float)pcm[i] / 32768;
        equalize(f, x, n);
        compress(f, x, n);
        reverb(f, x, n);
        for (size_t i = 0; i < n; i++) {
            float a = fabsf(x[i * ch]), b = ch == 2 ? fabsf(x[i * 2 + 1]) : 0;
            if (b > a) a = b;
            f->lim += f->lim_rel * (1 - f->lim);
            if (a * f->lim > 0.98f) f->lim = 0.98f / a;
            for (int c = 0; c < ch; c++) pcm[i * ch + (size_t)c] = (int16_t)lrintf(x[i * ch + (size_t)c] * f->lim * 32768);
        }
        pcm += n * ch;
        frames -= n;
    }
}
