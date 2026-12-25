#include "soundkit/surf.h"
#include "soundkit/synth.h"

#define rnd syn_rnd
#define clampf syn_lim
#define scatter syn_scatter
#define bq syn_bq
static inline float uni(surf_t *s) { return syn_uni(&s->rng); }
static float gauss(surf_t *s) { return syn_gauss(&s->rng); }

/* what each thing the water does sounds like: power in the bands  <100, 100-300, 300-900, 900-2.5k, 2.5-6.5k, >6.5k Hz */
/* From the beach both ears hear the whole shore: where a wave is shows in when the sound arrives far more than in how loud it is */
#define SURF_WIDTH 0.56f
#define SIZZLE 0.0002f
#define POP 0.0011f
#define HISS 0.0135f
#define HISS_FROM 2700.f
/* How a wave goes, as measured in fifteen minutes of a real beach: all of the spectrum swells together for some five seconds, is loudest as it lands,
 * and is gone two seconds later. No hump where it first breaks, and no hiss that stays when the rest has gone */
#define GROWS 3.6f            /* s for the white water to get e times as strong */
#define FIRST 0.35f           /* the first fall, out there, against the one near the shore */
#define REST 0.30f           /* the rest of the beach, where other waves break */
#define OWN 1.0f              /* how much the bands go their own ways */
#define LOW_WIDTH 1.08f       /* rad to each side. Past 0.785 a source is out of phase on the far side */
#define CROSS_HZ 520.f
enum { W_SWELL, W_CRASH, W_SHORE, W_BIG, W_MID, W_SMALL, W_WASH, W_BACK, W_CHURN, W_SEA, W_FRONT, W_SIZZLE, W_N };
static const float k_db[W_N][SURF_BANDS] = {
    [W_SWELL] = {   0,  -5, -15, -34, -60, -80 },
    [W_CRASH] = {   0,   0,  -3,  -8, -15, -25 },
    [W_SHORE] = {  -8,  -4,  -1,  -1,  -3,  -5 },
    [W_BIG]   = { -14,  -4,   0,  -6, -15, -28 },
    [W_MID]   = { -40, -16,  -5,   0,  -7, -20 },
    [W_SMALL] = { -70, -36, -20,  -8,  -2, -11 },
    [W_WASH]  = { -60, -26, -10,  -3,  -3, -14 },
    [W_BACK]  = { -22,  -6,   0,  -6, -16, -28 },
    [W_CHURN] = {  -5,   0,  -2, -10, -19, -30 },
    [W_SEA]   = {  -5,  -1,  -6, -10, -27, -25 },
    [W_SIZZLE] = { -90, -60, -34, -17, -4, 0 },
    [W_FRONT] = { -10,  -5,  -5,  -9, -23, -16 },
};
static const float k_air[SURF_BANDS] = { 2, 3, 0, -4, -13, -9 };      /* what the way to the ear does to the breaking further out */
static float k_pow[W_N][SURF_BANDS];

static void ping(surf_t *s, float hz, float ms, float amp, float pan, float glide)
{
    surf_ping_t *q = &s->p[0]; float low = 1e9f;
    for (int i = 0; i < SURF_PINGS; i++) {
        const float e = s->p[i].x * s->p[i].x + s->p[i].y * s->p[i].y;
        if (e < low) { low = e; q = &s->p[i]; }
    }
    if (low > amp * amp) { s->stolen++; return; }
    const float a = hz < CROSS_HZ ? 0.7854f + LOW_WIDTH * (2.f * uni(s) - 1.f) : (pan * 0.7f + 1.f) * 0.7854f;      /* low ones from anywhere */
    *q = (surf_ping_t){ .x = 0, .y = amp, .w = 6.2832f * hz / s->rate, .r = expf(-6.9f / (ms * 0.001f * s->rate)), .l = cosf(a), .rr = sinf(a) };
    q->glide = 1.f + glide * SURF_BLOCK / (ms * 0.001f * s->rate);
    q->wait = (int)(rnd(&s->rng) & (SURF_BLOCK - 1));       /* anywhere in the block, or a crowd of them would hum */
}

/* A drop falls in and shuts a bubble of air under it, which rings: 3.26 m/s through its radius. The smaller the higher and the shorter
 * (van den Doel's damping), and as it comes up the pitch climbs. Under 0.16 mm it is above hearing: left out */
static void bubble(surf_t *s, float hz, float amp, float pan, float rise)
{
    if (hz > 15000.f || hz > s->rate * 0.31f) return;
    const float q = hz * (1.f / 3.26f), d = 0.13f * q + 0.0072f * q * sqrtf(q);       /* 1 / radius; 1 / s */
    ping(s, hz, 6900.f / d, amp, pan, rise);
}

float surf_tide(double h)
{
    /* Metres, degrees an hour, degrees at hour 0. Within a few cm of NOAA's own table */
    static const struct { float a; double w, p; } k[] = {
#include "surf_tide.h"
    };
    double t = 0;
    for (unsigned i = 0; i < sizeof k / sizeof *k; i++) t += k[i].a * cos(fmod(k[i].w * h + k[i].p, 360.0) * 0.017453292519943);
    return (float)t;
}

/* The tone of a real beach, fitted to a recording: Hz, dB, Q */
static const float k_eq[SURF_EQ][3] = {
#include "surf_eq.h"
};
/* Foam and fur take the highs away, more the higher. How much is an estimate: 9 dB at the top, half of it at 6.5 kHz */
static void shelf(surf_t *s, float open) { s->open = open; syn_shelf(s->rate, open, s->sh); }

static void eq_init(surf_t *s)
{
    {
        const float w = 6.2832f * CROSS_HZ / s->rate, c = cosf(w), al = sinf(w) * 0.70711f, n = 1.f / (1.f + al);
        const float lo[5] = { (1.f - c) * 0.5f * n, (1.f - c) * n, (1.f - c) * 0.5f * n, -2.f * c * n, (1.f - al) * n };
        const float hi[5] = { (1.f + c) * 0.5f * n, -(1.f + c) * n, (1.f + c) * 0.5f * n, -2.f * c * n, (1.f - al) * n };
        memcpy(s->xo[0], lo, sizeof lo); memcpy(s->xo[1], hi, sizeof hi);
    }
    for (int e = 0; e < SURF_EQ; e++) {
        const float w = 6.2832f * k_eq[e][0] / s->rate, A = powf(10.f, k_eq[e][1] / 40.f), al = sinf(w) / (2.f * k_eq[e][2]), c = cosf(w), n = 1.f / (1.f + al / A);
        const float q[5] = { (1.f + al * A) * n, -2.f * c * n, (1.f - al * A) * n, -2.f * c * n, (1.f - al / A) * n };
        memcpy(s->eq[e], q, sizeof q);
    }
}

void surf_init(surf_t *s, float rate, uint32_t seed)
{
    memset(s, 0, sizeof *s);
    s->rate = rate; s->dt = SURF_BLOCK / rate; s->rng = seed * 2654435761u | 1;
    for (int i = 0; i < 8; i++) rnd(&s->rng);
    for (int i = 0; i < W_N; i++) for (int b = 0; b < SURF_BANDS; b++) k_pow[i][b] = powf(10.f, (k_db[i][b] + (i < W_SEA ? (i == W_SWELL ? 0.f : k_air[b] - (b < 2 ? 16.f : 19.f)) : 0)) * 0.1f);
    syn_bands(rate, false, s->k, s->norm);
    eq_init(s); shelf(s, 1.f); s->zone = -8.f;
    static const float d[SURF_CONTROLS] = { 0.55f, 12.5f, 5.f, 0.25f, 1.f, 1.f, 0.15f, 0.3f, 1.f, 1.f };
    memcpy(s->want, d, sizeof d); memcpy(s->now, d, sizeof d);
    for (int i = 0; i < SURF_ZONES; i++) {
        surf_zone_t *z = &s->z[i];
        const float x = 2.f * i / (SURF_ZONES - 1) - 1.f, a = (x * SURF_WIDTH + 1.f) * 0.7854f;
        z->rng = scatter(rnd(&s->rng) + 0x9e3779b9u * (uint32_t)(i + 1));
        z->panl = cosf(a); z->panr = sinf(a);
        /* Below 500 Hz the two sides of a real shore have little in common (0.4, measured), above it nearly all: that is what puts one inside of it */
        const float wa = 0.7854f + LOW_WIDTH * x; z->widl = cosf(wa); z->widr = sinf(wa);
        static const float off[SURF_ZONES] = { 0, 1.3f, -0.9f, 0.6f, 1.6f, -1.2f, 0.4f, -1.7f, 1.1f, -0.5f, 1.8f, 0 };      /* uneven, or the ears' two sums share a notch */
        const int d2 = (int)lrintf((x * 0.000005f + off[i] * 0.f) * rate);        /* the further ear hears it later: this, more than level, is what makes it travel */
        z->dl = d2 > 0 ? d2 : 0; z->dr = d2 < 0 ? -d2 : 0;
    }
    for (int i = 0; i < SURF_FRONTS; i++) { s->f[i].rng = scatter(rnd(&s->rng) + 0x51ed270bu * (uint32_t)(i + 1)); s->f[i].d = s->f[i].dto = 40; s->f[i].hrng = scatter(s->f[i].rng ^ 0x5bd1e995u); s->f[i].rng2 = scatter(s->f[i].rng ^ 0xabcdef01u); }
    for (int i = 0; i < SURF_WAVES; i++) s->w[i].front = -1;
    s->zr = gauss(s); s->zi = gauss(s); s->next = 1.5f; s->lim = 1.f;
}

void surf_set(surf_t *s, surf_control_t c, float v) { s->want[c] = v; }
void surf_hold(surf_t *s, surf_control_t c, float v) { s->want[c] = s->hold[c] = v; s->held |= 1u << c; }
void surf_clock(surf_t *s, bool on, double hour) { s->clock = on; s->hour0 = hour; s->ticks = 0; }
void surf_zone_time(surf_t *s, float hours) { s->zone = hours; }

void surf_wave(surf_t *s, float size, float straight)
{
    surf_wave_t *w = NULL;
    for (int i = 0; i < SURF_WAVES; i++) if (!s->w[i].on) { w = &s->w[i]; break; }
    if (!w) return;
    const float far = s->now[SURF_FAR];
    *w = (surf_wave_t){ .on = true, .size = size, .far = clampf(far + 0.12f * gauss(s), 0, 1) };
    w->bore = (2.2f + 3.2f * w->far) * (0.8f + 0.5f * size) * (0.9f + 0.2f * uni(s));
    /* One crest, one motion. It starts to fall in a few places, and from there it runs both ways until they meet; now and then it peels from
     * one end. Straight: all at once. What broke first is first at the shore, a little closer together by then, and up the sand first */
    const float cross = s->now[SURF_PEEL] * (0.7f + 0.6f * uni(s)) * (1.f - straight) + 0.10f, gap = 5.0f + 2.5f * w->far + 1.2f * uni(s);
    float from[4], late[4], ragged = 0, mean = 0;
    const int n = uni(s) < 0.4f ? 1 : 2 + (int)(1.99f * uni(s));
    for (int k = 0; k < n; k++) { from[k] = n == 1 ? (uni(s) < 0.5f ? -1.05f : 1.05f) : 2.2f * uni(s) - 1.1f; late[k] = k ? 0.35f * cross * uni(s) : 0; }
    for (int i = 0; i < SURF_ZONES; i++) {
        const float x = 2.f * i / (SURF_ZONES - 1) - 1.f;
        float t = 1e9f;
        for (int k = 0; k < n; k++) t = fminf(t, late[k] + fabsf(x - from[k]) * 0.5f * cross);
        ragged = 0.7f * ragged + 0.7f * gauss(s);            /* neighbours are ragged together */
        t += (0.05f + 0.02f * cross) * ragged;
        w->at[i] = 1.8f + t - 0.35f * s->z[i].water;
        w->in[i] = 1.8f + gap + 0.75f * t + 0.04f * gauss(s);
        mean += w->in[i] * (1.f / SURF_ZONES);
    }
    w->land = mean + 2.0f + 0.6f * uni(s);                   /* as far up the sand as it gets */
    int k = 0;
    for (int i = 1; i < SURF_FRONTS; i++) if (s->f[i].p < s->f[k].p) k = i;       /* the quietest: it has landed */
    for (int i = 0; i < SURF_WAVES; i++) if (&s->w[i] != w && s->w[i].front == k) s->w[i].front = -1;
    w->front = k; w->siz = 0.55f + 1.1f * uni(s); w->thud = uni(s) * uni(s) * (1.f + straight); w->deep = 0.42f * (0.6f + 0.8f * uni(s)) * (1.f + 0.8f * straight);
    surf_front_t *f = &s->f[k];
    f->x = 0.8f * (2.f * uni(s) - 1.f);
    const float a = (0.12f * f->x + 1.f) * 0.7854f; f->pl = cosf(a); f->pr = sinf(a);
    f->p = 1e-4f;
    s->waves++;
}

/* the sea of this hour */
static void steer(surf_t *s)
{
    const double h = s->hour0 + s->ticks * (double)s->dt / 3600.0, p = 6.283185307;
    const float tide = surf_tide(h) / 1.2f, hod = (float)fmod(h + s->zone + 240.0, 24.0);
    /* sea breeze: nothing at dawn, most in mid-afternoon, gone after dark; some days more than others */
    float breeze = hod > 9.5f && hod < 21.f ? sinf(3.14159f * powf((hod - 9.5f) / 11.5f, 0.85f)) : 0;
    breeze *= 0.62f + 0.25f * (float)sin(p * h / 91.0 + 1.0);
    const float swell = (float)(0.5 * sin(p * h / 61.0 + 0.6) + 0.3 * sin(p * h / 37.3 + 2.0) + 0.2 * sin(p * h / 7.1));
    const float high = clampf(0.5f + 0.5f * tide, 0, 1);
    s->want[SURF_SIZE]     = clampf(0.52f + 0.20f * swell + 0.06f * breeze, 0.2f, 1);
    s->want[SURF_PERIOD]   = 13.f + 2.f * swell - 3.2f * breeze;
    s->want[SURF_FAR]      = clampf(0.85f - 0.75f * high, 0, 1);      /* low water: breaks far out. High: on the steep beach, close */
    s->want[SURF_STRAIGHT] = clampf(0.10f + 0.55f * high * high, 0, 1);
    s->want[SURF_PEEL]     = 7.f - 2.5f * high;
    s->want[SURF_WIND]     = clampf(0.05f + breeze, 0, 1);
    s->want[SURF_BOOM]     = 1.f; s->want[SURF_FOAM] = 1.f;
    for (int i = 0; i < SURF_CONTROLS; i++) if (s->held >> i & 1) s->want[i] = s->hold[i];
}

static void water(surf_t *s)
{
    const float dt = s->dt;
    if (s->clock && s->ticks % 256 == 0) steer(s);
    s->ticks++;
    const float glide = dt * 0.8f;
    for (int i = 0; i < SURF_CONTROLS; i++) s->now[i] += glide * (s->want[i] - s->now[i]);
    if (fabsf(s->now[SURF_OPEN] - s->open) > 0.01f) shelf(s, s->now[SURF_OPEN]);
    const float wind = s->now[SURF_WIND], foam = s->now[SURF_FOAM], boom = s->now[SURF_BOOM];

    if ((s->next -= dt) <= 0) {
        /* narrow-banded swell: heights go like the length of a slowly turning random vector, so sets and lulls come by themselves */
        const float c = 0.80f - 0.35f * wind, e = sqrtf(1 - c * c);
        s->zr = c * s->zr + e * gauss(s); s->zi = c * s->zi + e * gauss(s);
        const float h = clampf(0.25f + 0.55f * sqrtf(s->zr * s->zr + s->zi * s->zi), 0.18f, 1.9f);
        const float st = s->now[SURF_STRAIGHT];
        surf_wave(s, s->now[SURF_SIZE] * h, uni(s) < st ? 0.90f + 0.1f * uni(s) : 0.6f * st * uni(s));
        s->next = s->now[SURF_PERIOD] * clampf(1.f + 0.17f * gauss(s), 0.5f, 1.6f);
    }

    float falls = 0;                 /* a wave coming down on the sand just now */
    float quiet = 0, fp[SURF_FRONTS] = { 0 };
    for (int n = 0; n < SURF_WAVES; n++) {
        surf_wave_t *w = &s->w[n];
        if (!w->on) continue;
        const float P = w->size * w->size, near = 1.f - 0.65f * w->far;
        bool busy = false;
        const float left = w->land -= dt;       /* until it stops on the sand */
        if (left > -0.7f && left < 1.3f) falls += w->size * near * fminf(1.f, fminf((left + 0.7f) * 2.f, (1.3f - left) * 2.f));
        if (left > -1.5f) busy = true;
        if (left < 0.5f && left > -0.9f) for (int i = 0; i < SURF_ZONES; i++) s->z[i].sizwant += dt * (1.f / 1.4f) * w->siz * w->size * (1.f / 0.55f) * near * foam * (0.4f + 0.7f * s->z[i].surge);
        if (w->front >= 0) {
            surf_front_t *f = &s->f[w->front];
            float e = (left > 0 ? expf(-left / GROWS) : 1.f) * w->broke;      /* no white water before it has broken */
            const float q = left > 0 ? clampf((1.25f - left) * 2.2f, 0, 1) : 1.f;
            /* What is left on the sand hisses, and as it runs up, thins and drains the lower edge of the hiss climbs: from 3 kHz past 10 in four
             * seconds. With the ridges before it that makes one long rise through the whole wave */
            if (left < 0.45f && left > -0.05f) f->hiss += dt * 7.f * (w->siz * powf(w->size * (1.f / 0.55f), 1.2f) * near * foam - f->hiss);
            f->hage = left < 0.45f ? 0.45f - left : 0;
            f->thud = 0.8f * w->thud * q * q; f->gone = left < 0 ? -left : 0;
            fp[w->front] = 0.27f * powf(w->size / 0.55f, 1.3f) * near * foam * e;
            f->dto = fminf((0.86f + 0.18f * powf(clampf(left, 0, 20), 0.65f)) * (1.f + 0.035f * f->e) * 0.001f * s->rate, SURF_ECHO - 3);       /* ms, as measured */
        }
        w->broke = 0;
        for (int i = 0; i < SURF_ZONES; i++) {
            surf_zone_t *z = &s->z[i];
            const float t = -(w->at[i] -= dt), way = w->in[i] - w->at[i];        /* way: s from where it breaks to the shore */
            w->broke += clampf(t, 0, 1) * (1.f / SURF_ZONES);
            const float t2 = -(w->in[i] -= dt);
            if (t2 < 3.f) busy = true;
            if (t2 >= 0) {              /* what is left of it falls again, close by: smaller, and nothing takes its edge off */
                if (t2 < 0.5f) z->shore += dt * 2.0f * t2 * P * near;
                else if (t2 < 3.f) z->shore += dt * 0.10f * P * near * z->surge;
            }
            if (t < 0) {
                if (t > -2.2f) z->swell += dt * 1.6f * P * (2.2f + t) / 2.2f;
                if (t > -0.45f) quiet += w->size * (1.f / SURF_ZONES);
                continue;
            }
            if (!(w->hit >> i & 1)) {               /* the lip comes down here */
                w->hit |= 1u << i;
                z->crash += 0.05f * FIRST * P;
            }
            if (t < 0.45f) z->crash += dt * 9.f * FIRST * t * P * (1.f + 0.6f * z->water);        /* swells, no click */
            /* The bass is a broad rumble that swells and sinks with the breaking out there, over seconds; there isn't a note in it.
             * Straight across it is the same, only all of it at once */
            if (t2 < 1.5f) z->swell += dt * w->deep * boom * P * (t2 < 0 ? 0.10f + 0.75f * t / way : 0.85f * (1.f - t2 * (1.f / 1.5f))) * (0.4f + 0.6f * z->surge);
            if (t2 < 0) {                           /* a front of white water on its way in */
                const float u = t / way, e = P * w->bore / way * (0.10f + 0.80f * u * sqrtf(u)) * 1.18f * dt * z->surge * fminf(1.f, t * 3.f);
                z->crash   += 0.28f * e;
                z->foam[0] += 0.88f * e;
                z->foam[1] += 0.28f * e * near;
                z->foam[2] += 0.085f * e * near * foam;
                if (z->water > 0.05f && u > 0.25f) z->churn += dt * 2.6f * w->size * z->water * near;      /* over what still runs out */
            } else if (t2 > 0.3f && t2 < 2.7f) {    /* and, fallen once more, up the sand */
                const float u = (t2 - 0.3f) / 2.4f, e = w->size * (1 - u) * dt * (0.5f + 0.5f * z->surge);
                z->wash  += 0.05f * e * near * near;
                z->water += 0.75f * e;
                z->foam[2] += 0.03f * e * near * foam;
            }
        }
        if (!busy) w->on = false;
    }
    s->hush += dt * 9.f * (clampf(1.f - 0.75f * quiet * quiet * 2.f, 0.25f, 1.f) - s->hush);

    s->gust += dt * 0.35f * (gauss(s) * 6.f - s->gust);
    const float gust = clampf(1.f + 0.35f * s->gust * wind, 0.3f, 2.f);
    /* big bubbles burst first, small ones last: the hiss gets finer as it goes */
    const float dsh = 1 - dt / 0.36f, dc = 1 - dt / 0.55f, d0 = 1 - dt / 0.85f, d1 = 1 - dt / 1.7f, d2 = 1 - dt / 2.2f, dw = 1 - dt / 1.1f, dch = 1 - dt / 0.6f, ds = 1 - dt / 1.5f;
    const float drain = dt / 4.2f, tk = dt * 6.2832f * 5.f, tk2 = dt * 6.2832f * 24.f;
    const float tn = sqrtf(2.f / tk), tn2 = sqrtf(2.f / tk2);
    const float seapow = 0.0014f + 0.0028f * s->now[SURF_SIZE] + 0.005f * wind * gust;
    const float far = s->now[SURF_FAR];
    float alive = 0, near_front = 0;
    for (int i = 0; i < SURF_FRONTS; i++) if (fp[i] > 0) near_front += sqrtf(fp[i]);
    for (int i = 0; i < SURF_FRONTS; i++) {
        surf_front_t *f = &s->f[i];
        for (int b = 0; b < SURF_BANDS; b++) { f->own[b] += dt * 9.f * (sqrtf(2.f / (dt * 9.f)) * 1.7f * (2.f * uni(s) - 1.f) * 0.58f - f->own[b]); f->own2[b] += dt * 1.6f * (sqrtf(2.f / (dt * 1.6f)) * (2.f * uni(s) - 1.f) - f->own2[b]); }
        f->e += dt * 4.f * (sqrtf(2.f / (dt * 4.f)) * (2.f * uni(s) - 1.f) - f->e);
        f->p = fp[i] * 1.f;
        f->on = f->p > 1e-7f;
        if (f->hiss > 1e-4f) {
            const float hold = clampf((f->hage - 1.8f) * 0.5f, 0, 1);
            f->hiss *= 1.f - dt * (0.70f + 0.30f * hold);
            f->hage += dt;
            const float hz = clampf(HISS_FROM * exp2f(0.44f * f->hage + 0.12f * f->own2[5]), 1500.f, 0.27f * s->rate), a = 3.14159f * hz / s->rate, g = sinf(a) / cosf(a);
            f->hk = 1.25f; f->ha[0] = 1.f / (1.f + g * (g + f->hk)); f->ha[1] = g * f->ha[0]; f->ha[2] = g * f->ha[1];
        }
        static const float body[SURF_BANDS] = { 0.2f, 0.8f, 1.3f, 1.1f, 0.5f, 0.35f }, stay[SURF_BANDS] = { 0.60f, 0.45f, 0.42f, 0.42f, 0.50f, 0.55f };
        for (int b = 0; b < SURF_BANDS; b++) {
            const float p = f->p * clampf(expf(OWN * (0.30f * f->own[b] + 0.75f * f->own2[b])), 0.2f, 3.5f) * (1.f + body[b] * f->thud) * (f->gone > 0 ? expf(-f->gone / stay[b]) : 1.f);
            f->g[b] += 0.30f * (0.040f * sqrtf(p * 1.45f * k_pow[W_FRONT][b]) * s->norm[b] - f->g[b]);
        }
    }
    for (int i = 0; i < SURF_ZONES; i++) {
        surf_zone_t *z = &s->z[i];
        z->crash *= dc; z->shore *= dsh; z->foam[0] *= d0; z->foam[1] *= d1; z->foam[2] *= d2; z->wash *= dw; z->churn *= dch; z->swell *= ds;
        const float out = z->water * drain; z->water -= out;
        z->back += dt * 1.5f * (0.030f * z->water * (1.f - 0.5f * far) - z->back);
        z->turb  += tk  * (tn  * 0.58f * (2.f * uni(s) - 1.f) * 1.7f - z->turb);
        z->turb2 += tk2 * (tn2 * 0.58f * (2.f * uni(s) - 1.f) * 1.7f - z->turb2);
        /* white water comes in lumps: it tumbles, falls together and breaks again */
        z->lump += dt * 5.f * (sqrtf(2.f / (dt * 5.f)) * (2.f * uni(s) - 1.f) - z->lump);
        z->surge = clampf(expf(0.70f * z->lump), 0.25f, 3.f) * 0.85f;
        const float rough = clampf(1.f + 0.30f * z->turb + 0.22f * z->turb2, 0.15f, 2.6f), churned = rough * rough * rough;
        for (int b = 0; b < SURF_BANDS; b++) z->own[b] += dt * 7.f * (sqrtf(2.f / (dt * 7.f)) * (2.f * uni(s) - 1.f) - z->own[b]);
        const float hush = s->hush;
        for (int b = 0; b < SURF_BANDS; b++) {
            float p = z->crash * k_pow[W_CRASH][b] + z->shore * k_pow[W_SHORE][b] + z->foam[0] * k_pow[W_BIG][b] + z->foam[1] * k_pow[W_MID][b];
            const float own = clampf(1.f + 0.75f * z->own[b], 0.1f, 3.f);
            p *= 0.15f * rough + 0.85f * own;
            p += (z->foam[2] * k_pow[W_SMALL][b] + z->wash * k_pow[W_WASH][b]) * own;
            p += (z->back * k_pow[W_BACK][b] + z->swell * 0.05f * k_pow[W_SWELL][b]) * rough * hush;
            p += z->churn * k_pow[W_CHURN][b] * churned;
            p += REST * s->now[SURF_SIZE] * s->now[SURF_SIZE] * (0.35f * k_pow[W_CRASH][b] + 0.35f * k_pow[W_BIG][b] + 0.30f * k_pow[W_MID][b] + 0.16f * k_pow[W_SMALL][b]) * (0.7f + 0.3f * own);
            p += seapow * k_pow[W_SEA][b] * hush + SIZZLE * z->sizzle * k_pow[W_SIZZLE][b] * (0.4f + 0.6f * own);
            if (b >= 3) p *= 1.f - far * 0.12f * (b - 2);
            if (b == 4) p += 0.0009f * wind * gust;
            const float g = 0.040f * sqrtf(p) * s->norm[b];
            z->g[b] += 0.30f * (g - z->g[b]);
        }
        /* the last of the foam: single pops, fewer and fewer */
        const float f = z->foam[2] + 0.5f * z->wash;
        z->sizzle += z->sizwant; z->sizwant = 0; z->sizzle *= 1.f - dt * (1.f / 4.f);
        z->fizz_rate = (uint32_t)(4294967295.f * clampf((1300.f * z->sizzle + 40.f * f) / s->rate, 0, 0.2f));
        alive += f;
        s->rows[0][i] = z->crash; s->rows[1][i] = z->shore + 0.3f * z->foam[1]; s->rows[2][i] = z->water;
        /* What one hears under the roar: slaps that throw up a handful of drops, a few big and slow, most small and quick, and then dripping
         * and trickling where the water runs back. Each in its place */
        const float x = 2.f * i / (SURF_ZONES - 1) - 1.f, sp = s->now[SURF_SPLASH], close = 1.f - 0.6f * far;
        const float trickle = clampf((sp - 2.f) * 0.67f, 0, 1), run = trickle * clampf(z->water * 0.8f + 12.f * z->back, 0, 1.2f),
            act = clampf(falls + trickle * (sqrtf(z->shore) * 1.6f + near_front * 0.9f), 0, 1.6f);      /* drops only while a wave falls; trickling only when asked for: from 2 up */
        if (z->burst > 0) {
            if (uni(s) < 0.30f) {
                z->burst--;
                bubble(s, z->bhz * exp2f(1.0f * gauss(s)), z->bamp * expf(0.6f * gauss(s)), clampf(z->bpan + 0.15f * gauss(s), -1.2f, 1.2f), 0.06f + 0.35f * uni(s) * uni(s));
                z->bhz *= 1.035f; z->bamp *= 0.955f;
            }
        } else if (sp > 0 && uni(s) < (9.f * act + 2.f * run) * dt) {
            const float big = uni(s);
            z->burst = 3 + (int)(20.f * big * big);
            z->bhz = 1500.f * exp2f(2.6f * uni(s)) * (1.15f - 0.4f * big);
            z->bamp = sp * close * 0.0023f * (0.35f + 0.65f * act) * expf(0.5f * gauss(s));
            z->bpan = x + 0.1f * gauss(s);
        }
        if (sp > 0 && uni(s) < (75.f * act + 22.f * run) * dt) bubble(s, 1800.f * exp2f(2.9f * uni(s)), sp * close * 0.0010f * expf(0.7f * gauss(s)), x, 0.1f + 0.3f * uni(s));
        /* gurgling, where it runs back and is run over */
        if (uni(s) < trickle * (14.f * z->back / 0.03f * 0.35f + 90.f * z->churn) * dt) { const float q = uni(s); bubble(s, 330.f + 1100.f * q * q, sp * close * (0.0010f + 0.0032f * uni(s) * uni(s)), x, 0.10f + 0.2f * uni(s)); }
    }
    s->bubbles = alive;
}

/* 24 dB an octave, flat in sum: highs from the narrow bus, lows from the wide one */
static void crossover(surf_t *s, const float *fl, const float *fr)
{
    const float *lo = s->xo[0], *hi = s->xo[1]; float (*u)[2] = s->xs;
    for (int n = 0; n < SURF_BLOCK; n++) {
        s->outl[n] = bq(hi, u[1], bq(hi, u[0], s->outl[n] + fl[n])) + bq(lo, u[3], bq(lo, u[2], s->lowl[n]));
        s->outr[n] = bq(hi, u[5], bq(hi, u[4], s->outr[n] + fr[n])) + bq(lo, u[7], bq(lo, u[6], s->lowr[n]));
    }
}
#define ECHO 0.62f
#define SAND_HZ 1500.f        /* the ground gives back little above it */
#define STANDING 0.30f
/* the only part that runs for every sample */
static void block(surf_t *s, const float from[SURF_ZONES][SURF_BANDS], const float ffrom[SURF_FRONTS][SURF_BANDS])
{
    const float sand = 1.f - expf(-6.2832f * SAND_HZ / s->rate);
    const float k0 = s->k[0], k1 = s->k[1], k2 = s->k[2], k3 = s->k[3], k4 = s->k[4];
    s->dropl[0] = s->dropl[SURF_BLOCK]; s->dropr[0] = s->dropr[SURF_BLOCK];
    memset(s->dropl + 1, 0, SURF_BLOCK * sizeof(float)); memset(s->dropr + 1, 0, SURF_BLOCK * sizeof(float));
    memset(s->lowl, 0, sizeof s->lowl); memset(s->lowr, 0, sizeof s->lowr);
    float fl_[SURF_BLOCK] = { 0 }, fr_[SURF_BLOCK] = { 0 };       /* fronts, narrow */
    for (int i = 0; i < SURF_ZONES; i++) {
        surf_zone_t *z = &s->z[i];
        float a0 = z->lp[0], a1 = z->lp[1], a2 = z->lp[2], a3 = z->lp[3], a4 = z->lp[4];
        /* sum of g[b] * (lp[b] - lp[b-1]) is a sum over lp[b] with the differences of the gains: a multiplication less each */
        float h[SURF_BANDS], st[SURF_BANDS];
        for (int b = 0; b < SURF_BANDS; b++) {
            const float e = b < SURF_BANDS - 1 ? from[i][b] - from[i][b + 1] : from[i][b], t = b < SURF_BANDS - 1 ? z->g[b] - z->g[b + 1] : z->g[b];
            h[b] = e; st[b] = (t - e) * (1.f / SURF_BLOCK);
        }
        uint32_t q = z->rng; const uint32_t fr = z->fizz_rate; const float ppl = 0.35f + 0.65f * z->panl, ppr = 0.35f + 0.65f * z->panr, pl = z->panl, pr = z->panr, wpl = z->widl, wpr = z->widr;
        float *restrict dl = s->dropl, *restrict dr = s->dropr;
        float *restrict wl = s->lowl, *restrict wr = s->lowr;
        float *restrict l = s->outl + z->dl, *restrict r = s->outr + z->dr;
        float h0 = h[0], h1 = h[1], h2 = h[2], h3 = h[3], h4 = h[4], h5 = h[5];
        for (int n = 0; n < SURF_BLOCK; n++) {
            q ^= q << 13; q ^= q >> 17; q ^= q << 5;
            const float x = (float)(int32_t)q * (1.f / 2147483648.f);
            a0 += k0 * (x - a0); a1 += k1 * (x - a1); a2 += k2 * (x - a2); a3 += k3 * (x - a3); a4 += k4 * (x - a4);
            float y = h0 * a0 + h1 * a1 + h2 * a2 + h3 * a3 + h4 * a4 + h5 * x;
            h0 += st[0]; h1 += st[1]; h2 += st[2]; h3 += st[3]; h4 += st[4]; h5 += st[5];
            if (q * 2654435769u < fr) { const float a = POP * (0.3f + 1.4f * (float)(q >> 24) * (1.f / 255.f)); dl[n] += ppl * a; dl[n + 1] -= ppl * a * 0.9f; dr[n] += ppr * a; dr[n + 1] -= ppr * a * 0.9f; }
            l[n] += pl * y; r[n] += pr * y; wl[n] += wpl * y; wr[n] += wpr * y;
        }
        z->lp[0] = a0; z->lp[1] = a1; z->lp[2] = a2; z->lp[3] = a3; z->lp[4] = a4; z->rng = q;
    }
    /* fronts first: they go through the crossover as well */
    for (int i = 0; i < SURF_FRONTS; i++) {
        surf_front_t *f = &s->f[i];
        if (!f->on && ffrom[i][2] < 1e-6f) continue;
        float a[5]; memcpy(a, f->lp, sizeof a);
        float h[SURF_BANDS], st[SURF_BANDS];
        for (int b = 0; b < SURF_BANDS; b++) {
            const float e = b < SURF_BANDS - 1 ? ffrom[i][b] - ffrom[i][b + 1] : ffrom[i][b], t = b < SURF_BANDS - 1 ? f->g[b] - f->g[b + 1] : f->g[b];
            h[b] = e; st[b] = (t - e) * (1.f / SURF_BLOCK);
        }
        if (fabsf(f->dto - f->d) > 6.f) f->d = f->dto;          /* a new wave in this place, still too quiet to hear it jump */
        float d = f->d, so = f->soft, s2 = f->soft2; const float dd = (f->dto - d) * (0.05f / SURF_BLOCK);
        uint32_t v2 = f->rng2; float b0 = f->lq[0], b1 = f->lq[1], b2 = f->lq[2];
        uint32_t q = f->rng, at = f->at;
        for (int n = 0; n < SURF_BLOCK; n++) {
            q ^= q << 13; q ^= q >> 17; q ^= q << 5;
            const float x = (float)(int32_t)q * (1.f / 2147483648.f);
            a[0] += k0 * (x - a[0]); a[1] += k1 * (x - a[1]); a[2] += k2 * (x - a[2]); a[3] += k3 * (x - a[3]); a[4] += k4 * (x - a[4]);
            const float y = h[0] * a[0] + h[1] * a[1] + h[2] * a[2] + h[3] * a[3] + h[4] * a[4] + h[5] * x;
            for (int b = 0; b < SURF_BANDS; b++) h[b] += st[b];
            f->echo[at & (SURF_ECHO - 1)] = y;
            d += dd;
            const int di = (int)d; const float fr = d - di, u = f->echo[(at - di) & (SURF_ECHO - 1)], v = f->echo[(at - di - 1) & (SURF_ECHO - 1)];
            so += sand * (u + fr * (v - u) - so);              /* sand gives the highs back less */
            s2 += sand * (so - s2);
            at++;
            const float o = y + ECHO * s2;
            fl_[n] += f->pl * o; fr_[n] += f->pr * o;
            /* a second noise, for the lows alone, makes the sides differ */
            v2 = v2 * 1664525u + 1013904223u;
            const float x2 = (float)(int32_t)v2 * (1.f / 2147483648.f);
            b0 += k0 * (x2 - b0); b1 += k1 * (x2 - b1); b2 += k2 * (x2 - b2);
            const float y2 = h[0] * b0 + h[1] * b1 + h[2] * b2;
            s->lowl[n] += 0.56f * o + 0.43f * y2; s->lowr[n] += 0.56f * o - 0.43f * y2;
        }
        memcpy(f->lp, a, sizeof a); f->d = d; f->soft = so; f->soft2 = s2; f->rng = q; f->rng2 = v2; f->lq[0] = b0; f->lq[1] = b1; f->lq[2] = b2; f->at = at;
    }
    for (int i = 0; i < SURF_FRONTS; i++) {
        surf_front_t *f = &s->f[i];
        const float to = HISS * sqrtf(f->hiss) * clampf(1.f + 0.35f * f->own[4], 0.4f, 1.8f); float g = f->hgain; const float dg = (to - g) * (1.f / SURF_BLOCK);
        if (to < 1e-6f && g < 1e-6f) continue;
        const float a1 = f->ha[0], a2 = f->ha[1], a3 = f->ha[2]; uint32_t q = f->hrng; float l1 = f->hl[0], l2 = f->hl[1], r1 = f->hr[0], r2 = f->hr[1];
        for (int n = 0; n < SURF_BLOCK; n++) {
            q ^= q << 13; q ^= q >> 17; q ^= q << 5; const float x = (float)(int32_t)q * (1.f / 2147483648.f);
            q ^= q << 13; q ^= q >> 17; q ^= q << 5; const float y = (float)(int32_t)q * (1.f / 2147483648.f) * 0.38f;
            const float xl = x + y, xr = x - y, lv = xl - l2, rv = xr - r2;
            const float lb = a1 * l1 + a2 * lv, lo = l2 + a2 * l1 + a3 * lv, rb = a1 * r1 + a2 * rv, ro = r2 + a2 * r1 + a3 * rv;
            l1 = 2.f * lb - l1; l2 = 2.f * lo - l2; r1 = 2.f * rb - r1; r2 = 2.f * ro - r2;
            g += dg;
            fl_[n] += g * (xl - lo); fr_[n] += g * (xr - ro);          /* all but the lows, a little full at the edge */
        }
        f->hgain = to; f->hrng = q; f->hl[0] = l1; f->hl[1] = l2; f->hr[0] = r1; f->hr[1] = r2;
    }
    crossover(s, fl_, fr_);
    {
        /* what lies all along the shore has a ground echo, too, one that stays: with it the sound gets its hollow */
        const uint32_t lag = (uint32_t)(0.00153f * s->rate); uint32_t at = s->gat; float sl = s->sl, sr = s->sr, sl2 = s->sl2, sr2 = s->sr2;
        for (int n = 0; n < SURF_BLOCK; n++, at++) {
            s->gl[at & (SURF_ECHO - 1)] = s->outl[n]; s->gr[at & (SURF_ECHO - 1)] = s->outr[n];
            sl += sand * (s->gl[(at - lag) & (SURF_ECHO - 1)] - sl); sr += sand * (s->gr[(at - lag) & (SURF_ECHO - 1)] - sr);
            sl2 += sand * (sl - sl2); sr2 += sand * (sr - sr2);
            s->outl[n] += STANDING * sl2; s->outr[n] += STANDING * sr2;
        }
        s->gat = at; s->sl = sl; s->sr = sr; s->sl2 = sl2; s->sr2 = sr2;
    }
    int n_on = 0;
    for (int i = 0; i < SURF_PINGS; i++) {
        surf_ping_t *p = &s->p[i];
        float x = p->x, y = p->y;
        if (x * x + y * y < 1e-10f) { p->x = p->y = 0; continue; }
        n_on++;
        p->w = fminf(p->w * p->glide, 2.f);        /* past that the short sine below goes wrong */
        const float w = p->w, w2 = w * w, c = p->r * (1.f - w2 * (0.5f - w2 * (1.f / 24.f - w2 * (1.f / 720.f)))), si = p->r * w * (1.f - w2 * (1.f / 6.f - w2 * (1.f / 120.f)));
        const float pl = p->l, pr = p->rr; float *l = s->dropl, *r = s->dropr; const int from = p->wait; p->wait = 0;
        for (int n = from; n < SURF_BLOCK; n++) { const float t = c * x + si * y; y = c * y - si * x; x = t; l[n] += pl * x; r[n] += pr * x; }
        p->x = x; p->y = y;
    }
    if (n_on > s->peak_pings) s->peak_pings = n_on;
}

#define AIR_HZ 3000.f
/* untouched up to 0.7, then bends and never reaches 1: for the first moment of a freak wave */
static inline float knee(float v) { const float a = fabsf(v) - 0.7f; return a <= 0 ? v : copysignf(0.7f + 0.28f * a / (a + 0.28f), v); }

void surf_skip(surf_t *s, float seconds)
{
    for (long n = (long)(seconds / s->dt); n > 0; n--) water(s);
    memset(s->p, 0, sizeof s->p);
}

void surf_render(surf_t *s, float *l, float *r, int n)
{
    const float air = 1.f - expf(-6.2832f * AIR_HZ / s->rate);
    const float hp = 1.f - 6.2832f * 18.f / s->rate;
    for (; n >= SURF_BLOCK; n -= SURF_BLOCK, l += SURF_BLOCK, r += SURF_BLOCK) {
        float from[SURF_ZONES][SURF_BANDS], ffrom[SURF_FRONTS][SURF_BANDS];
        for (int i = 0; i < SURF_ZONES; i++) memcpy(from[i], s->z[i].g, sizeof from[i]);
        for (int i = 0; i < SURF_FRONTS; i++) memcpy(ffrom[i], s->f[i].g, sizeof ffrom[i]);
        water(s);
        block(s, from, ffrom);
        float top = 0;
        for (int i = 0; i < SURF_BLOCK; i++) {
            /* the air, and the way over wet sand: takes the edge off */
            s->al[0] += air * (s->outl[i] - s->al[0]); s->al[1] += air * (s->al[0] - s->al[1]);
            s->ar[0] += air * (s->outr[i] - s->ar[0]); s->ar[1] += air * (s->ar[0] - s->ar[1]);
            float a = s->al[1], b = s->ar[1];
            for (int e = 0; e < SURF_EQ; e++) {
                const float *c = s->eq[e]; float *u = s->ql[e], *v = s->qr[e];
                const float y = c[0] * a + u[0], w = c[0] * b + v[0];
                u[0] = c[1] * a - c[3] * y + u[1]; u[1] = c[2] * a - c[4] * y; v[0] = c[1] * b - c[3] * w + v[1]; v[1] = c[2] * b - c[4] * w;
                a = y; b = w;
            }
            a += s->dropl[i]; b += s->dropr[i];
            a = bq(s->sh, s->shl, a); b = bq(s->sh, s->shr, b);
            s->hpl = hp * s->hpl + a - s->hxl; s->hxl = a; s->hpr = hp * s->hpr + b - s->hxr; s->hxr = b;
            l[i] = s->hpl; r[i] = s->hpr;
            const float m = fmaxf(fabsf(l[i]), fabsf(r[i])); if (m > top) top = m;
        }
        const float g = top > 0.8f ? 0.8f / top : 1.f, was = s->lim;       /* a safety net; levels leave room so that it hardly ever works */
        s->lim = g < was ? g : was + 0.004f * (g - was);
        for (int i = 0; i < SURF_BLOCK; i++) { const float k = was + (s->lim - was) * (i + 1) * (1.f / SURF_BLOCK); l[i] = knee(l[i] * k); r[i] = knee(r[i] * k); }
        memmove(s->outl, s->outl + SURF_BLOCK, SURF_DELAY * sizeof(float)); memset(s->outl + SURF_DELAY, 0, SURF_BLOCK * sizeof(float));
        memmove(s->outr, s->outr + SURF_BLOCK, SURF_DELAY * sizeof(float)); memset(s->outr + SURF_DELAY, 0, SURF_BLOCK * sizeof(float));
    }
}
