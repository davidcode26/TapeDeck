#include "lib/stripes.h"
#include <math.h>
#include <stdbool.h>

const stripes_t STRIPES_PLAIN = { { { 0xE0, 0x53, 0x3D }, { 0xF2, 0x9A, 0x3A } } };

typedef struct { float L, a, b; } lab_t;

#define BINS     36                  /* 10 degrees of hue each */
#define RAD(d)   ((d) * 0.01745329f)
#define L_MIN    0.32f               /* the paper is 0.93 */
#define L_MAX    0.74f
#define C_COLOUR 0.055f              /* below it a pixel counts as grey: JPEGs of grey pictures are never quite grey */
#define C_PALE   0.025f              /* but pastels are pale by nature */
#define C_MIN    0.08f               /* paler ones are strengthened to this: they looked like dirt on the paper */
#define C_MAX    0.25f
#define VIVID    1.15f               /* a thin stripe looks paler than the same colour on a whole cover */

static float to_linear(float v) { return v <= 0.04045f ? v / 12.92f : powf((v + 0.055f) / 1.055f, 2.4f); }
static float to_srgb(float v)   { return v <= 0.0031308f ? v * 12.92f : 1.055f * powf(v, 1 / 2.4f) - 0.055f; }

static lab_t lab_of(float r, float g, float b)          /* linear */
{
    const float l = cbrtf(0.41222147f * r + 0.53633254f * g + 0.05144599f * b);
    const float m = cbrtf(0.21190350f * r + 0.68069955f * g + 0.10739696f * b);
    const float s = cbrtf(0.08830246f * r + 0.28171884f * g + 0.62997870f * b);
    return (lab_t){ 0.21045426f * l + 0.79361779f * m - 0.00407205f * s,
                    1.97799850f * l - 2.42859221f * m + 0.45059371f * s,
                    0.02590404f * l + 0.78277177f * m - 0.80867577f * s };
}

static bool rgb_of(lab_t c, float *rgb)                 /* false: no screen can show it */
{
    float l = c.L + 0.39633778f * c.a + 0.21580376f * c.b;
    float m = c.L - 0.10556135f * c.a - 0.06385417f * c.b;
    float s = c.L - 0.08948418f * c.a - 1.29148555f * c.b;
    l *= l * l; m *= m * m; s *= s * s;
    rgb[0] =  4.07674166f * l - 3.30771159f * m + 0.23096993f * s;
    rgb[1] = -1.26843800f * l + 2.60975740f * m - 0.34131940f * s;
    rgb[2] = -0.00419609f * l - 0.70341861f * m + 1.70761470f * s;
    for (int i = 0; i < 3; i++) if (rgb[i] < -0.001f || rgb[i] > 1.001f) return false;
    return true;
}

static void put(lab_t c, uint8_t *out)
{
    float rgb[3];
    for (int i = 0; i < 40 && !rgb_of(c, rgb); i++) { c.a *= 0.95f; c.b *= 0.95f; }      /* paler, not another hue */
    for (int i = 0; i < 3; i++) {
        const float v = rgb[i] < 0 ? 0 : rgb[i] > 1 ? 1 : rgb[i];
        out[i] = (uint8_t)(to_srgb(v) * 255 + 0.5f);
    }
}

static float chroma(lab_t c) { return sqrtf(c.a * c.a + c.b * c.b); }
static float clamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

static float hue(lab_t c) { const float h = atan2f(c.b, c.a) / RAD(1); return h < 0 ? h + 360 : h; }
static bool yellow(lab_t c) { const float h = hue(c); return h > 80 && h < 118; }
static float lightest(lab_t c) { return yellow(c) ? 0.82f : L_MAX; }       /* yellow stands out by its colour */

static lab_t on_paper(lab_t c)
{
    const float C = chroma(c), k = C > 0.001f ? clamp(C * VIVID, C_MIN, C_MAX) / C : 0;
    return (lab_t){ clamp(c.L, L_MIN, lightest(c)), c.a * k, c.b * k };
}

/* The same colour, lighter or darker. Yellow darkened as it is turns to olive: painters shade it with orange. */
static lab_t shade(lab_t c, float L)
{
    if (yellow(c) && L < 0.80f) {
        const float C = chroma(c), h = RAD(hue(c) - (hue(c) - 62) * clamp((0.80f - L) / 0.25f, 0, 1));
        c.a = C * cosf(h);
        c.b = C * sinf(h);
    }
    c.L = L;
    return c;
}

/* degrees between two hues, 0 to 180 */
static float apart(lab_t x, lab_t y)
{
    const float c = chroma(x) * chroma(y);
    return c < 1e-6f ? 0 : acosf(clamp((x.a * y.a + x.b * y.b) / c, -1, 1)) / RAD(1);
}

static void pair(lab_t x, lab_t y, stripes_t *out)
{
    put(x.L <= y.L ? x : y, out->rgb[0]);
    put(x.L <= y.L ? y : x, out->rgb[1]);
}

typedef struct { float w, L, a, b, C, strong; } bin_t;

/* The mean colour of the hues around a bin. Averaging makes colours dull, so how strong it is comes from the strongest. */
static lab_t mean_near(const bin_t *bin, int at, float *weight)
{
    bin_t m = { 0 };
    for (int d = -2; d <= 2; d++) {
        const bin_t *q = &bin[(at + d + BINS) % BINS];
        m.w += q->w; m.L += q->L; m.a += q->a; m.b += q->b; m.C += q->C; m.strong += q->strong;
    }
    *weight = m.w;
    if (m.w <= 0) return (lab_t){ 0 };
    const float len = sqrtf(m.a * m.a + m.b * m.b), C = m.C / m.strong;
    return (lab_t){ m.L / m.w, m.a / len * C, m.b / len * C };
}

void stripes_from(const uint16_t *px, uint32_t pixels, stripes_t *out)
{
    float lin5[32], lin6[64];
    for (int i = 0; i < 32; i++) lin5[i] = to_linear((float)i / 31);
    for (int i = 0; i < 64; i++) lin6[i] = to_linear((float)i / 63);
    bin_t bin[BINS] = { 0 };
    lab_t all = { 0 };
    uint32_t coloured = 0;
    for (uint32_t i = 0; i < pixels; i++) {
        const lab_t c = lab_of(lin5[px[i] >> 11], lin6[px[i] >> 5 & 63], lin5[px[i] & 31]);
        const float C = chroma(c);
        if (c.L < 0.20f) continue;                      /* what is nearly black has no colour to the eye */
        all.a += c.a; all.b += c.b;
        if (C < (c.L > 0.80f ? C_PALE : C_COLOUR)) continue;
        coloured++;
        int b = (int)((atan2f(c.b, c.a) / RAD(1) + 360) / (360 / BINS)) % BINS;
        const float k = C * C;                          /* a little of a strong colour is what one remembers */
        bin[b].w += k; bin[b].L += c.L * k; bin[b].a += c.a * k; bin[b].b += c.b * k;
        bin[b].C += C * k * k; bin[b].strong += k * k;
    }
    if (!pixels) { *out = STRIPES_PLAIN; return; }
    all.a /= (float)pixels; all.b /= (float)pixels;

    int first = 0;
    float most = -1, n;
    for (int i = 0; i < BINS; i++) { mean_near(bin, i, &n); if (n > most) { most = n; first = i; } }
    const lab_t found = mean_near(bin, first, &most);
    if (coloured * 40 < pixels || (coloured * 8 < pixels && chroma(found) < 0.09f)) {                       /* black and white, sepia: dark to light grey, with what tint there is */
        const float C = chroma(all), k = C < 0.012f ? 0 : clamp(C, 0, 0.04f) / C;
        pair((lab_t){ 0.27f, all.a * k, all.b * k }, (lab_t){ 0.68f, all.a * k, all.b * k }, out);
        return;
    }
    lab_t x = on_paper(found);

    int second = -1;
    float next = most * 0.10f;                          /* less is a detail, not one of its colours */
    for (int i = 0; i < BINS; i++) {
        int d = (i - first + BINS) % BINS;
        if (d > BINS / 2) d = BINS - d;
        if (d < 4) continue;
        const lab_t m = mean_near(bin, i, &n);
        if (n > next && apart(m, found) >= 35) { next = n; second = i; }
    }
    if (second >= 0) {
        lab_t y = on_paper(mean_near(bin, second, &n));
        if (fabsf(x.L - y.L) < 0.10f) {                 /* as light as each other they shimmer: draw them apart */
            const float mid = clamp((x.L + y.L) / 2, L_MIN + 0.06f, L_MAX - 0.06f), up = x.L > y.L ? 0.06f : -0.06f;
            x = shade(x, mid + up);
            y = shade(y, mid - up);
        }
        pair(x, y, out);
    } else if (coloured * 8 < pixels) {                 /* one accent on a grey cover: that, and black */
        x = shade(x, clamp(x.L, 0.5f, lightest(x)));
        pair((lab_t){ 0.27f, 0, 0 }, x, out);
    } else {                                            /* shades of one colour: a dark and a light one */
        const float d = clamp(x.L - 0.12f, L_MIN, lightest(x) - 0.24f);
        pair(shade(x, d), shade(x, d + 0.24f), out);
    }
}
