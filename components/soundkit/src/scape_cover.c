/*
 * The cover of a soundscape, painted from what it says: the sky of its hour (at night the moon as it was), sand as wide as the tide leaves it,
 * waves as high and as even as they sound. Rain falls on what it is heard on: leaves, a metal roof, the ground. A brook comes down between trees, as wide as it runs. Flat shapes from the back to the front, then a baseline JPEG, the one kind the deck shows.
 */
#include "soundkit/scape.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define N 480
typedef struct { float r, g, b; } rgb_t;
static rgb_t hex(uint32_t c) { return (rgb_t){ (float)(c >> 16 & 255), (float)(c >> 8 & 255), (float)(c & 255) }; }
static rgb_t mix(rgb_t a, rgb_t b, float t) { return (rgb_t){ a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t }; }
static float lim(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static float edge(float d) { return lim(d * (N / 1.5f) + 0.5f, 0, 1); }         /* d: how far inside, in widths of the picture */
static float some(uint32_t s, uint32_t i) { uint32_t x = (s ^ i * 0x9e3779b9u) * 0x45d9f3bu; x = (x ^ x >> 15) * 0x2c1b3c6du; return (float)((x ^ x >> 13) >> 8) * (1.f / 16777216.f); }
static float wavy(float x, uint32_t s)                                            /* 0..1, smooth */
{
    const float f = floorf(x), t = x - f, u = t * t * (3 - 2 * t);
    return some(s, (uint32_t)(int32_t)f) * (1 - u) + some(s, (uint32_t)((int32_t)f + 1)) * u;
}

static void sea(const scape_t *sc, uint8_t *px)
{
    static const struct { float h; uint32_t top, low, sea; float light; } sky[] = {
        { 0, 0x0b1430, 0x24406b, 0x12304a, 0.42f }, { 5.2f, 0x141c40, 0x4a4a78, 0x1c3a55, 0.5f }, { 6.8f, 0x43629e, 0xf7b08c, 0x35687e, 0.85f }, { 8.6f, 0x3f86c8, 0xcfe6ee, 0x2a7f8e, 1 },
        { 15.5f, 0x3a80c4, 0xc9e3ec, 0x24798a, 1 }, { 17.6f, 0x4c6cab, 0xffb46b, 0x3a6a80, 0.92f }, { 18.8f, 0x4a3a74, 0xf0785a, 0x3a4a70, 0.75f }, { 20.4f, 0x10183a, 0x33456f, 0x152f4b, 0.45f }, { 24, 0x0b1430, 0x24406b, 0x12304a, 0.42f },
    };
    float v[SURF_CONTROLS] = { 0.55f, 12.5f, 5.f, 0.25f, 1.f, 1.f, 0.15f, 0.3f, 1.f, 1.f };
    for (int c = 0; c < SURF_CONTROLS; c++) if (sc->given >> c & 1) v[c] = 0.5f * (sc->from[c] + sc->to[c]);
    uint32_t s = sc->seed * 2654435761u + 17;
    for (const char *t = sc->title; *t; t++) s = s * 31 + (uint8_t)*t;
    const bool dated = sc->clock && !sc->now;
    const float hour = dated ? (float)fmod(fmod(sc->hour - 8, 24) + 24, 24) : 7.f + 11.3f * some(s, 1);
    const float tide = dated ? lim(surf_tide(sc->hour) / 1.3f, -1, 1) : 1.f - 2.f * v[SURF_FAR];
    int k = 0;
    while (sky[k + 1].h < hour) k++;
    const float t = (hour - sky[k].h) / (sky[k + 1].h - sky[k].h), light = sky[k].light + (sky[k + 1].light - sky[k].light) * t;
    const float grey = lim((v[SURF_SIZE] - 0.65f) * 2.f + (v[SURF_WIND] - 0.5f), 0, 0.75f);                 /* a storm takes the colour out */
    rgb_t top = mix(hex(sky[k].top), hex(sky[k + 1].top), t), low = mix(hex(sky[k].low), hex(sky[k + 1].low), t), sea = mix(hex(sky[k].sea), hex(sky[k + 1].sea), t);
    top = mix(top, (rgb_t){ 70 * light, 80 * light, 95 * light }, grey); low = mix(low, (rgb_t){ 150 * light, 158 * light, 165 * light }, grey); sea = mix(sea, (rgb_t){ 45 * light, 72 * light, 84 * light }, grey);
    const rgb_t white = mix(hex(0x8fa6c8), hex(0xfffaf0), lim((light - 0.4f) * 1.7f, 0, 1));
    const rgb_t sand = mix(mix(hex(0x39415c), hex(0xe2c799), lim((light - 0.4f) * 1.7f, 0, 1)), low, 0.12f), wet = mix(mix(sand, sea, 0.45f), low, 0.15f);
    const float yh = 0.43f, ys = 0.86f - 0.065f * (1.f - tide), side = 0.24f + 0.52f * some(s, 2);
    const bool day = hour > 6.f && hour < 19.f;
    const float up = day ? sinf(3.14159f * (hour - 6.f) / 13.f) : 0.75f, yd = yh + 0.03f - up * 0.32f, rd = day ? 0.105f - 0.03f * up : 0.062f;
    const float phase = (float)fmod((sc->hour / 24.0 + 9845.24) / 29.530588 + 1, 1);                      /* 2000-01-06.76 was new */
    const rgb_t disc = day ? mix(hex(0xfff3cf), hex(0xff8f5a), lim(1.2f - 2.2f * up, 0, 1)) : hex(0xf4efd8);
    enum { ROWS = 6 };
    float yr[ROWS], hr[ROWS], fr[ROWS], ph[ROWS];
    for (int i = 0; i < ROWS; i++) {
        const float u = (i + 0.7f) / ROWS;
        yr[i] = yh + (ys - yh - 0.02f) * powf(u, 1.45f);
        hr[i] = (0.010f + 0.075f * u * u) * (0.35f + 1.5f * v[SURF_SIZE]);
        fr[i] = (7.5f - 5.3f * u) * (0.75f + 0.5f * some(s, 10u + (uint32_t)i)) * (1.f - 0.45f * v[SURF_STRAIGHT]);
        ph[i] = some(s, 20u + (uint32_t)i) * 7.f;
    }
    for (int yi = 0; yi < N; yi++) for (int xi = 0; xi < N; xi++) {
        const float x = (xi + 0.5f) / N, y = (yi + 0.5f) / N;
        rgb_t c = mix(top, low, powf(lim(y / yh, 0, 1), 1.3f));
        const float dx = x - side, dy = y - yd, d = sqrtf(dx * dx + dy * dy);
        if (!day) for (uint32_t i = 0; i < 26; i++) {
            const float sx = some(s, 100 + i) - x, sy = some(s, 200 + i) * yh * 0.9f - y;
            if (d > rd * 1.6f) c = mix(c, white, edge(0.0022f * (0.5f + some(s, 300 + i)) - sqrtf(sx * sx + sy * sy)) * 0.8f * (1 - grey));
        }
        if (d < rd * 2.6f) c = mix(c, disc, (day ? 0.22f : 0.12f) * edge(rd * 1.75f - d) * (1 - grey));
        float in = edge(rd - d);
        if (!day) {                                                                /* lit from one side, as far as it was */
            const float half = sqrtf(fmaxf(rd * rd - dy * dy, 0)), lit = cosf(6.2832f * phase) * half;
            in *= 0.10f + 0.90f * (phase < 0.5f ? edge(dx - lit) : edge(-lit - dx));
        }
        c = mix(c, disc, in * (1.f - 0.8f * grey));
        for (uint32_t i = 0; i < 3; i++) {                                         /* long flat clouds; more of them with the wind */
            const float cy = yh * (0.35f + 0.2f * (float)i + 0.12f * some(s, 40 + i)), w = wavy(x * 3.2f + 9.f * some(s, 50 + i), s + i);
            c = mix(c, mix(low, white, 0.55f - 0.5f * grey), edge(0.030f * (w - 0.62f + 0.35f * v[SURF_WIND]) * (y < cy ? 1.f : 0.5f) - fabsf(y - cy) * (y < cy ? 0.55f : 1.6f)) * 0.75f);
        }
        if (y > yh - 0.004f) {
            c = mix(c, mix(sea, low, 0.42f), edge(y - yh));
            for (int i = 0; i < ROWS; i++) {
                const float u = (i + 0.7f) / ROWS, q = x * fr[i] + ph[i] + 0.35f * wavy(x * 3.f, s + 60 + (uint32_t)i);
                const float a = fabsf(sinf(3.14159f * q)), big = 0.55f + 0.45f * wavy(q * 0.9f, s + 70 + (uint32_t)i), crest = yr[i] - hr[i] * (1.f - powf(a, 0.75f)) * big;
                if (y < crest - 0.004f) continue;
                const float deep = 1.f - fabsf(u - 0.55f) * 1.1f;
                c = mix(c, mix(mix(low, sea, 0.45f + 0.55f * u), hex(0x06263a), 0.30f * deep * (1.2f - 0.4f * light)), edge(y - crest));
                const float foam = hr[i] * (0.16f + 0.5f * v[SURF_FOAM] * u * (0.35f + 0.65f * wavy(x * (30.f - 14.f * u) + ph[i], s + 80 + (uint32_t)i)));
                c = mix(c, white, edge(fminf(y - crest, crest + foam - y)));
                c = mix(c, mix(sea, white, 0.45f), 0.7f * edge(fminf(y - crest - foam * 1.5f, crest + foam * 1.9f - y)));
            }
            const float shore = ys + 0.018f * sinf(x * 5.f + ph[0]) + 0.03f * (wavy(x * 2.3f, s + 90) - 0.5f);
            c = mix(c, wet, edge(y - shore));
            c = mix(c, white, edge(0.0065f + 0.004f * wavy(x * 26.f, s + 91) - fabsf(y - shore)));
            c = mix(c, sand, edge(y - shore - 0.045f - 0.03f * (1.f - tide) - 0.014f * sinf(x * 3.4f + ph[1])));
        }
        *px++ = (uint8_t)lim(c.r + 0.5f, 0, 255); *px++ = (uint8_t)lim(c.g + 0.5f, 0, 255); *px++ = (uint8_t)lim(c.b + 0.5f, 0, 255);
    }
}

static void rain(const scape_t *sc, uint8_t *px)
{
    float v[RAIN_CONTROLS] = { 0.45f, 0.4f, 0.6f, 0.5f, 0, 0.1f, 1.f, 0.15f, 0, 4.f, 0.4f };
    for (int c = 0; c < RAIN_CONTROLS; c++) if (sc->given >> c & 1) v[c] = 0.5f * (sc->from[c] + sc->to[c]);
    uint32_t s = sc->seed * 2654435761u + 91;
    for (const char *t = sc->title; *t; t++) s = s * 31 + (uint8_t)*t;
    const float hour = sc->clock && !sc->now ? (float)fmod(fmod(sc->hour + sc->zone, 24) + 24, 24) : 8.f + 11.f * some(s, 1);
    const float day = lim(1.25f - fabsf(hour - 13.f) / 7.f, 0, 1), hard = v[RAIN_RAIN], slant = 0.06f + 0.42f * v[RAIN_WIND];
    const rgb_t top = mix(mix(hex(0x141a2e), hex(0x5d7186), day), hex(0x2a3040), 0.45f * hard + 0.3f * v[RAIN_THUNDER]), low = mix(mix(hex(0x33405c), hex(0xc3cfd2), day), hex(0x6d7884), 0.6f * hard);
    const rgb_t hill = mix(hex(0x1a2c38), hex(0x5c7a80), day), drop = mix(hex(0x9db4cc), hex(0xf1f7f8), day);
    const bool metal = v[RAIN_ROOF] > v[RAIN_LEAVES] && v[RAIN_ROOF] >= v[RAIN_GROUND], leafy = !metal && v[RAIN_LEAVES] >= v[RAIN_GROUND];
    const float lit = 0.45f + 0.55f * day;
    enum { FORKS = 9, LEAVES = 34, RINGS = 11 };
    float bx[FORKS + 1];
    bx[0] = 0.2f + 0.6f * some(s, 3);
    for (int i = 1; i <= FORKS; i++) bx[i] = bx[i - 1] + 0.13f * (some(s, 30u + (uint32_t)i) - 0.5f);
    for (int yi = 0; yi < N; yi++) for (int xi = 0; xi < N; xi++) {
        const float x = (xi + 0.5f) / N, y = (yi + 0.5f) / N;
        rgb_t c = mix(top, low, lim(y / 0.62f, 0, 1));
        for (uint32_t i = 0; i < 3; i++) {                                 /* clouds, heavy below */
            const float base = 0.10f + 0.085f * i + 0.06f * wavy(x * (2.5f + i) + 9 * some(s, 40 + i), s + i);
            c = mix(c, mix(top, hex(0x10141f), 0.12f + 0.10f * (2 - i)), 0.75f * edge((base - y) * 0.6f));
        }
        if (v[RAIN_THUNDER] > 0.02f && y > 0.16f && y < 0.66f) {
            const float q = (y - 0.16f) / 0.5f * FORKS; const int k = (int)lim(q, 0, FORKS - 1); const float d = fabsf(x - (bx[k] + (bx[k + 1] - bx[k]) * (q - k)));
            c = mix(c, hex(0xfff3c4), 0.30f * lim(1.f - d / 0.09f, 0, 1)); c = mix(c, hex(0xfffbe6), edge(0.0065f * (1.2f - q / FORKS) - d * 0.75f));
        }
        for (uint32_t i = 0; i < 2; i++) c = mix(c, mix(hill, low, 0.55f - 0.4f * i), edge(y - (0.60f + 0.07f * i - 0.13f * wavy(x * (2.2f + i) + 5 * some(s, 50 + i), s + 7 + i))));
        if (metal) {                                                        /* corrugated, seen from its lower edge */
            const float t = (y - 0.68f) / 0.32f, u = (x - 0.5f) / (0.55f + 0.75f * lim(t, 0, 1)), rib = 0.5f + 0.5f * cosf(u * 6.2832f * 11.f);
            c = mix(c, mix(mix(hex(0x3c4a55), hex(0x6d7f88), day), mix(hex(0x8094a0), hex(0xd4dfe1), day), rib * rib), edge(t * 0.32f));
            c = mix(c, drop, 0.8f * edge(0.0045f - fabsf(y - 0.68f)));
        } else c = mix(c, mix(mix(hex(0x1c2a2c), hex(0x5a6a58), day), low, v[RAIN_PUDDLES] * 0.5f), edge(y - 0.70f - 0.015f * wavy(x * 4, s + 20)));
        if (!metal && v[RAIN_GROUND] > 0.05f) for (uint32_t i = 0; i < RINGS; i++) {
            const float dx = x - some(s, 100 + i), dy = (y - 0.76f - 0.2f * some(s, 120 + i)) * 2.8f, d = sqrtf(dx * dx + dy * dy), rr = 0.018f + 0.045f * some(s, 140 + i);
            c = mix(c, drop, 0.55f * (edge(0.0035f - fabsf(d - rr)) + 0.5f * edge(0.003f - fabsf(d - rr * 0.5f))));
        }
        const float a = x + slant * y;                                      /* the rain itself, far and near */
        for (uint32_t i = 0; i < 3; i++) {
            const float w = 46.f - 13.f * i, k = floorf(a * w), len = 0.05f + 0.05f * i, r1 = some(s + i, 500u + (uint32_t)(int32_t)k), at = fmodf(y + r1 * 3.f, 0.30f);
            if (some(s + 9 + i, 900u + (uint32_t)(int32_t)k + 64u * (uint32_t)(int32_t)floorf((y + r1 * 3.f) / 0.30f)) < 0.25f + 0.7f * hard && at < len)
                c = mix(c, drop, (0.30f + 0.18f * i) * edge((0.10f + 0.03f * i) / w * (at / len) - fabsf(a * w - k - 0.5f) / w));
        }
        if (leafy) for (uint32_t i = 0; i < LEAVES; i++) {                     /* leaves close by, from the lower edge up */
            const float q = i / (float)LEAVES, cx = some(s, 200 + i) * 1.1f - 0.05f, cy = 0.70f + 0.34f * q + 0.05f * some(s, 240 + i), an = 2.2f * some(s, 280 + i) - 1.1f, ca = cosf(an), sa = sinf(an);
            const float dx = x - cx, dy = y - cy, l = (dx * ca + dy * sa) / (0.075f + 0.045f * q), m = (dy * ca - dx * sa) / (0.075f + 0.045f * q);
            if (fabsf(l) > 1.05f) continue;
            const float half = 0.36f * (1.f - l * l) * (1.f - 0.25f * l), in = half - fabsf(m);
            const rgb_t g = mix(mix(hex(0x12382c), hex(0x4f9a4a), some(s, 320 + i)), hex(0x0c1c20), 1.f - lit);
            c = mix(c, m < 0 ? mix(g, drop, 0.16f) : g, edge(in * 0.09f)); c = mix(c, mix(g, drop, 0.35f), edge(0.0022f - fabsf(m) * 0.09f) * (in > 0));
            const float ex = l - 0.3f, ey = m - 0.05f; c = mix(c, drop, 0.85f * edge((0.085f - sqrtf(ex * ex + ey * ey)) * 0.09f) * (some(s, 360 + i) < 0.6f));
        }
        *px++ = (uint8_t)lim(c.r + 0.5f, 0, 255); *px++ = (uint8_t)lim(c.g + 0.5f, 0, 255); *px++ = (uint8_t)lim(c.b + 0.5f, 0, 255);
    }
}

static void brook(const scape_t *sc, uint8_t *px)
{
    float v[BROOK_CONTROLS] = { 0.45f, 1.f, 0.4f, 0.4f, 0.f, 0.4f, 0.3f };
    for (int c = 0; c < BROOK_CONTROLS; c++) if (sc->given >> c & 1) v[c] = 0.5f * (sc->from[c] + sc->to[c]);
    uint32_t s = sc->seed * 2654435761u + 53;
    for (const char *t = sc->title; *t; t++) s = s * 31 + (uint8_t)*t;
    enum { TREES = 13, STONES = 15 };
    const float flow = v[BROOK_FLOW], deep = v[BROOK_DEEP], fall = v[BROOK_FALL], warm = some(s, 1), yh = 0.40f, lean = 0.5f * some(s, 2) - 0.25f, yf = 0.60f;
    const rgb_t far = mix(hex(0xd9ecc0), hex(0xf6dfa4), warm), leaf = mix(hex(0x3f8a56), hex(0x7f9440), warm), bank = mix(hex(0x2f6b45), hex(0x5f7434), warm);
    const rgb_t water = mix(hex(0x4fa9a8), hex(0x1f6476), deep), white = hex(0xf4fbf4), bark = hex(0x3a3630);
    for (int yi = 0; yi < N; yi++) for (int xi = 0; xi < N; xi++) {
        const float x = (xi + 0.5f) / N, y = (yi + 0.5f) / N;
        rgb_t c = mix(mix(leaf, far, 0.35f), far, lim(y / yh, 0, 1));
        for (uint32_t i = 0; i < TREES; i++) {                             /* trunks, the near ones thick and dark */
            const float q = i / (float)TREES, tx = some(s, 100 + i) + 0.03f * (y - 0.4f) * (some(s, 120 + i) - 0.5f), base = yh + 0.02f + 0.10f * q * q;
            if (fabsf(tx - 0.5f - lean * 0.3f) < 0.07f + 0.10f * q) continue;       /* the water has kept its way free */
            c = mix(c, mix(mix(leaf, far, 0.6f), bark, 0.15f + 0.75f * q), edge(fminf(0.007f + 0.020f * q * q - fabsf(x - tx), base - y)));
        }
        for (uint32_t i = 0; i < 3; i++) c = mix(c, mix(mix(far, leaf, 0.55f), mix(leaf, hex(0x173a2c), 0.45f), i * 0.5f), edge(0.05f + 0.045f * (2 - i) + 0.11f * wavy(x * (4.f + 2.f * i) + 7 * some(s, 140 + i), s + i) - y));
        c = mix(c, mix(mix(far, bank, 0.75f), mix(bank, hex(0x16301f), 0.35f), lim((y - yh) / (1 - yh), 0, 1)), edge(y - yh - 0.02f * wavy(x * 5, s + 9)));
        const float d = lim((y - yh) / (1.f - yh), 0, 1);
        const float mid = 0.5f + lean * 0.3f + 0.16f * d * sinf(d * 5.f + 6.f * some(s, 3)) - lean * 0.5f * d, half = (0.018f + 0.30f * powf(d, 1.25f)) * (0.72f + 0.6f * flow), rough = 0.018f * d * (wavy(y * 34.f, s + (x < mid ? 11 : 12)) - 0.5f);
        const float in = fminf(half + rough - fabsf(x - mid), y - yh - 0.012f), u = (x - mid) / (half + 0.01f);
        c = mix(c, mix(bank, hex(0x14261f), 0.6f), edge(in + 0.004f + 0.014f * d));           /* wet earth along it */
        if (in > -0.01f) {
            rgb_t w = mix(mix(water, far, 0.45f * (1 - d)), hex(0x103c4a), 0.30f * deep * d);
            for (uint32_t i = 0; i < 2; i++) {                             /* the way it runs, in long bright streaks */
                const float k = wavy(u * (5.f + 4.f * i) + 3.f * wavy(y * (9.f - 3.f * i), s + 31 + i), s + 33 + i) * wavy(y * (26.f - 12.f * i) / (0.35f + d) + u * 2.f, s + 35 + i);
                w = mix(w, white, 0.75f * edge((k - 0.62f + 0.30f * flow) * 0.02f));
            }
            if (fall > 0.05f) {                                            /* a step in the bed: white threads, and foam below it */
                const float h = 0.03f + 0.11f * fall, a = edge(fminf(y - yf + h, yf - y));
                w = mix(w, mix(white, water, 0.55f * wavy(u * 15.f, s + 41)), a);
                w = mix(w, white, 0.9f * edge(0.012f + 0.016f * wavy(u * 9.f, s + 42) - fabsf(y - yf)));
            }
            c = mix(c, w, edge(in));
        }
        for (uint32_t i = 0; i < STONES; i++) {                            /* they sit in the water and beside it */
            const float q = (i + 0.6f) / STONES, sy = yh + 0.05f + (0.93f - yh) * q, sd = (sy - yh) / (1 - yh), sm = 0.5f + lean * 0.3f + 0.16f * sd * sinf(sd * 5.f + 6.f * some(s, 3)) - lean * 0.5f * sd;
            const float side = 2.f * some(s, 200 + i) - 1.f, sx = sm + side * (0.03f + 0.36f * sd), r = (0.016f + 0.085f * sd * (0.5f + 0.8f * some(s, 220 + i))) * (0.7f + 0.6f * deep);
            const float dx = (x - sx) / r, dy = (y - sy) / (r * 0.62f), e = sqrtf(dx * dx + (dy > 0 ? dy * dy * 2.4f : dy * dy)) + 0.10f * (wavy(atan2f(dy, dx) * 1.6f + 9.f, s + 60 + i) - 0.5f);
            if (in > 0) c = mix(c, white, 0.85f * edge((1.20f + 0.10f * flow - e) * r * 0.7f) * (dy > -0.35f));
            const rgb_t st = mix(hex(0x59645f), hex(0x9aa096), some(s, 240 + i));
            c = mix(c, mix(st, hex(0x232b2b), 0.45f * lim(dy + 0.6f, 0, 1)), edge((1.f - e) * r * 0.7f));
            c = mix(c, leaf, 0.85f * edge((0.86f - e) * r * 0.7f) * edge((-0.35f - dy + 0.25f * wavy(dx * 4.f, s + 80 + i)) * r) * (some(s, 260 + i) < 0.6f));     /* moss */
        }
        *px++ = (uint8_t)lim(c.r + 0.5f, 0, 255); *px++ = (uint8_t)lim(c.g + 0.5f, 0, 255); *px++ = (uint8_t)lim(c.b + 0.5f, 0, 255);
    }
}

/* ---- JPEG: baseline, no subsampling, the standard's own tables ---- */
static const uint8_t k_zig[64] = { 0,1,8,16,9,2,3,10,17,24,32,25,18,11,4,5,12,19,26,33,40,48,41,34,27,20,13,6,7,14,21,28,35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,51,58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63 };
static const uint8_t k_qy[64] = { 16,11,10,16,24,40,51,61,12,12,14,19,26,58,60,55,14,13,16,24,40,57,69,56,14,17,22,29,51,87,80,62,18,22,37,56,68,109,103,77,24,35,55,64,81,104,113,92,49,64,78,87,103,121,120,101,72,92,95,98,112,100,103,99 };
static const uint8_t k_dcn[16] = { 0,1,5,1,1,1,1,1,1 }, k_dcv[12] = { 0,1,2,3,4,5,6,7,8,9,10,11 }, k_acn[16] = { 0,2,1,3,3,2,4,3,5,5,4,4,0,0,1,0x7d };
static const uint8_t k_acv[162] = { 1,2,3,0,4,17,5,18,33,49,65,6,19,81,97,7,34,113,20,50,129,145,161,8,35,66,177,193,21,82,209,240,36,51,98,114,130,9,10,22,23,24,25,26,37,38,39,40,41,42,52,53,54,55,56,57,58,67,68,69,70,71,72,73,74,83,84,85,86,87,88,89,90,99,100,101,102,103,104,105,106,115,116,117,118,119,120,121,122,131,132,133,134,135,136,137,138,146,147,148,149,150,151,152,153,154,162,163,164,165,166,167,168,169,170,178,179,180,181,182,183,184,185,186,194,195,196,197,198,199,200,201,202,210,211,212,213,214,215,216,217,218,225,226,227,228,229,230,231,232,233,234,241,242,243,244,245,246,247,248,249,250 };
typedef struct { uint8_t *b; size_t n, cap; uint32_t acc; int bits; } out_t;
static void put(out_t *o, uint8_t v) { if (o->n < o->cap) o->b[o->n] = v; o->n++; }
static void puts_(out_t *o, const uint8_t *v, size_t n) { while (n--) put(o, *v++); }
static void bits(out_t *o, uint32_t v, int n)
{
    o->acc = o->acc << n | (v & ((1u << n) - 1)); o->bits += n;
    while (o->bits >= 8) { const uint8_t b = (uint8_t)(o->acc >> (o->bits - 8)); put(o, b); if (b == 255) put(o, 0); o->bits -= 8; }
}
typedef struct { uint16_t code[256]; uint8_t len[256]; } huff_t;
static void huff(huff_t *h, const uint8_t *n, const uint8_t *v) { uint16_t c = 0; for (int l = 0; l < 16; l++, c = (uint16_t)(c << 1)) for (int i = 0; i < n[l]; i++) { h->code[*v] = c++; h->len[*v++] = (uint8_t)(l + 1); } }
static int size_of(int v) { int n = 0; for (v = abs(v); v; v >>= 1) n++; return n; }

bool scape_cover(const scape_t *sc, uint8_t **jpeg, size_t *len)
{
    static const uint8_t head[] = { 0xFF,0xD8,0xFF,0xE0,0,16,'J','F','I','F',0,1,1,0,0,1,0,1,0,0, 0xFF,0xDB,0,67,0 };
    static const uint8_t sof[] = { 0xFF,0xC0,0,17,8,N >> 8,N & 255,N >> 8,N & 255,3,1,0x11,0,2,0x11,0,3,0x11,0 }, sos[] = { 0xFF,0xDA,0,12,3,1,0,2,0x11,3,0x11,0,63,0 };
    *jpeg = NULL; *len = 0;
    uint8_t *px = malloc(N * N * 3), q[64];
    huff_t *h = calloc(2, sizeof *h);
    out_t o = { .cap = N * N };
    if (!px || !h || !(o.b = malloc(o.cap))) { free(px); free(h); return false; }
    if (sc->scene == SCENE_RAIN) rain(sc, px); else if (sc->scene == SCENE_BROOK) brook(sc, px); else sea(sc, px);
    huff(&h[0], k_dcn, k_dcv); huff(&h[1], k_acn, k_acv);
    puts_(&o, head, sizeof head);
    for (int i = 0; i < 64; i++) { q[i] = (uint8_t)((k_qy[i] * 26 + 50) / 100); if (!q[i]) q[i] = 1; }       /* quality 87 */
    for (int i = 0; i < 64; i++) put(&o, q[k_zig[i]]);
    puts_(&o, sof, sizeof sof);
    for (uint8_t t = 0; t < 2; t++) {                          /* the same twice: the deck's decoder wants a pair of its own for the colours */
        puts_(&o, (const uint8_t[]){ 0xFF,0xC4,0,31,t }, 5); puts_(&o, k_dcn, 16); puts_(&o, k_dcv, 12);
        puts_(&o, (const uint8_t[]){ 0xFF,0xC4,0,181,(uint8_t)(0x10 | t) }, 5); puts_(&o, k_acn, 16); puts_(&o, k_acv, 162);
    }
    puts_(&o, sos, sizeof sos);
    float ct[8][8];
    for (int u = 0; u < 8; u++) for (int x = 0; x < 8; x++) ct[u][x] = (u ? 0.5f : 0.35355339f) * cosf((2 * x + 1) * u * 0.19634954f);
    int dc[3] = { 0 };
    for (int by = 0; by < N; by += 8) for (int bx = 0; bx < N; bx += 8) for (int p = 0; p < 3; p++) {
        float a[8][8], b[8][8];
        for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) {
            const uint8_t *c = px + ((by + y) * N + bx + x) * 3;
            a[y][x] = p == 0 ? 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2] - 128.f : p == 1 ? -0.168736f * c[0] - 0.331264f * c[1] + 0.5f * c[2] : 0.5f * c[0] - 0.418688f * c[1] - 0.081312f * c[2];
        }
        for (int y = 0; y < 8; y++) for (int u = 0; u < 8; u++) { float t = 0; for (int x = 0; x < 8; x++) t += a[y][x] * ct[u][x]; b[y][u] = t; }
        int z[64];
        for (int i = 0; i < 64; i++) { const int u = k_zig[i] & 7, w = k_zig[i] >> 3; float t = 0; for (int y = 0; y < 8; y++) t += b[y][u] * ct[w][y]; z[i] = (int)lrintf(t / q[k_zig[i]]); }
        const int d = z[0] - dc[p], n = size_of(d);
        dc[p] = z[0];
        bits(&o, h[0].code[n], h[0].len[n]); if (n) bits(&o, (uint32_t)(d < 0 ? d - 1 : d), n);
        int run = 0;
        for (int i = 1; i < 64; i++) {
            if (!z[i]) { run++; continue; }
            for (; run > 15; run -= 16) bits(&o, h[1].code[0xF0], h[1].len[0xF0]);
            const int m = size_of(z[i]);
            bits(&o, h[1].code[run << 4 | m], h[1].len[run << 4 | m]); bits(&o, (uint32_t)(z[i] < 0 ? z[i] - 1 : z[i]), m);
            run = 0;
        }
        if (run) bits(&o, h[1].code[0], h[1].len[0]);
    }
    bits(&o, 0x7F, 7);
    put(&o, 0xFF); put(&o, 0xD9);
    free(px); free(h);
    if (o.n > o.cap) { free(o.b); return false; }
    *jpeg = o.b; *len = o.n;
    return true;
}
