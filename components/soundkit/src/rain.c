#include "soundkit/rain.h"
#include "soundkit/synth.h"

#define uni() syn_uni(&r->rng)
#define gauss() syn_gauss(&r->rng)
#define lim syn_lim
#define at syn_at

/* power in the bands  <100, 100-300, 300-900, 900-2.5k, 2.5-6.5k, >6.5k Hz */
enum { W_LEAVES, W_GROUND, W_ROOF, W_POUR, W_WIND, W_N };
static const float k_db[W_N][RAIN_BANDS] = {
    [W_LEAVES] = { -38, -24,  -9,   0,  -4, -15 },
    [W_GROUND] = { -36, -22, -10,  -2,  -2, -10 },
    [W_ROOF]   = { -26, -11,  -1,  -1, -10, -20 },
    [W_POUR]   = { -20,  -8,   0,  -1,  -8, -18 },          /* big drops, and the roar of all of it: darker */
    [W_WIND]   = {  -6,  -1,  -5, -15, -30, -44 },
};
static const float k_thunder[RAIN_BANDS] = { 0, -1, -7, -14, -21, -29 }, k_air[RAIN_BANDS] = { 0.2f, 0.8f, 2.6f, 7, 19, 45 };       /* dB; dB lost in a km */
static float k_pow[W_N][RAIN_BANDS];

/* A drop that strikes is a burst of noise, and one hears of it what the thing it strikes lets through, for an instant. Tones that ring are plinks */
static void hit(rain_t *r, float hz, float ms, float amp, float push_ms, float pan, float rise, int wait)
{
    if (hz > 15000.f) return;
    ms = fmaxf(ms * expf(0.4f * gauss()), 3.f);
    const float burst = push_ms * 1.5f + 1.5f * expf(0.5f * gauss()), slide = (rise + 0.35f * gauss()) / (ms * 0.001f);
    if (syn_pop(r->h, RAIN_HITS, r->rate, &r->rng, hz, ms * 0.25f, burst, amp, pan, slide, wait)) r->hits++; else r->stolen++;
}

static void drop(rain_t *r, float sum)
{
    const int wait = (int)(syn_rnd(&r->rng) & (RAIN_BLOCK - 1));         /* anywhere in the block, or they would hum */
    /* how big: many small, few large, and larger ones the harder it rains. How far: as many in each square metre, 1 to 5 m away */
    const float mm = lim((0.7f + 0.9f * r->falls) * (0.45f - 0.75f * logf(1e-4f + uni())), 0.5f, 3.2f), far = sqrtf(2.f + 24.f * uni());
    const float push = 0.145f * (mm * 0.5f) / far * r->now[RAIN_DROPS];
    float u = uni() * sum;
    if ((u -= r->now[RAIN_LEAVES]) < 0) {
        const int k = (int)(syn_rnd(&r->rng) % RAIN_LEAVES_N);           /* the same leaves again and again: each has its place and its note */
        const float flap = expf(0.22f * gauss());
        hit(r, r->leaf[k].hz * flap, r->leaf[k].ms, push * r->leaf[k].loud, 0.16f + 0.10f * mm, r->leaf[k].pan, -0.15f, wait);
        if (mm > 2.2f) hit(r, r->leaf[k].hz * flap * 2.7f, 2.2f, push * 0.5f, 0.12f, r->leaf[k].pan, 0, wait);        /* it bursts */
    } else if ((u -= r->now[RAIN_GROUND]) < 0) {
        const float pan = 0.7f * (2.f * uni() - 1.f);
        hit(r, 2300.f * exp2f(1.7f * uni()), 1.2f + 1.6f * uni(), push * 1.1f, 0.10f + 0.05f * mm, pan, 0, wait);
        if (mm > 1.8f) hit(r, 210.f + 330.f * uni(), 9, push * 0.35f, 1.0f, pan, -0.2f, wait);
        /* On water some shut in a bubble, which rings a moment later: 3.26 m/s through its radius, the smaller the shorter */
        if (uni() < 0.45f * r->now[RAIN_PUDDLES]) {
            const float hz = 1300.f * exp2f(2.6f * uni()), q = hz * (1.f / 3.26f);
            hit(r, hz, 6900.f / (0.13f * q + 0.0072f * q * sqrtf(q)), push * (0.35f + 0.5f * uni()), 0.15f, pan, 0.05f + 0.2f * uni() * uni(), wait + (int)(r->rate * (0.004f + 0.012f * uni())));
        }
    } else {
        rain_sheet_t *m = &r->m[syn_rnd(&r->rng) % RAIN_SHEETS];
        const int n = (int)lim((0.14f + 0.11f * mm) * 0.001f * r->rate, 5, RAIN_BLOCK - 1);
        const float a = push * 0.42f / n;
        for (int i = 0; i < n; i++) { const float t = (i + 0.5f) / n; m->push[wait + i] += a * 6.f * t * (1.f - t); }
        hit(r, 2600.f * exp2f(1.2f * uni()), 1.6f, push * 0.5f, 0.12f, 0.8f * (m->pr - m->pl), 0, wait);          /* the slap itself */
    }
}

/* The path: up from the ground, crooked at every length, then kilometres through the cloud, with branches. Each bit of it sounds at once, most to its sides, so
 * wherever the path keeps its distance from the ear for a while, much arrives together: those are the claps */
void rain_strike(rain_t *r, float km)
{
    rain_strike_t *s = NULL;
    for (int i = 0; i < RAIN_STRIKES; i++) if (!r->s[i].on) s = &r->s[i];
    if (!s) return;
    memset(s, 0, sizeof *s);
    for (int i = 0; i < 3; i++) s->rng[i] = syn_scatter(syn_rnd(&r->rng) + 0x9e3779b9u * (uint32_t)(i + 1));
    const float base = 2600.f + 1800.f * uni(), step = 12.f;
    float near = 1e9f;
    for (int pass = 0; pass < 2; pass++) {
        uint32_t q = r->rng, *g = &q;                                    /* the same path twice: first how near, then what arrives when */
        float px = km * 1000.f, py = 0, pz = 0, dx = 0, dy = 0, dz = 1, fork[3] = { 0 }; int left = 0, forks = 0;
        const int up = (int)(base / step), all = up + 160 + (int)(330.f * syn_uni(g)); const float turn = 6.2832f * syn_uni(g);
        for (int i = 0; i < all + 3 * 70; i++) {
            const bool branch = i >= all;
            if (branch && (i - all) % 70 == 0) {
                if ((i - all) / 70 >= forks) break;
                px = fork[0] + 60.f * (float)((i - all) / 70); py = fork[1]; pz = fork[2] * (0.5f + 0.25f * (float)((i - all) / 70)); left = 0;
            }
            if (left-- <= 0) {                                       /* a new direction for the next 50 to 250 m */
                const bool cloud = i >= up && !branch;
                left = 4 + (int)(17.f * syn_uni(g));
                dx = (cloud ? cosf(turn) : 0) + 0.75f * syn_gauss(g); dy = (cloud ? sinf(turn) : 0) + 0.75f * syn_gauss(g); dz = branch ? -0.7f : cloud ? 0.25f * syn_gauss(g) : 1.f;
                const float n = 1.f / sqrtf(dx * dx + dy * dy + dz * dz); dx *= n; dy *= n; dz *= n;
            }
            px += step * (dx + 0.5f * syn_gauss(g)); py += step * (dy + 0.5f * syn_gauss(g)); pz = fabsf(pz + step * (dz + 0.4f * syn_gauss(g)));
            if (i == up * 2 / 3) { fork[0] = px; fork[1] = py; fork[2] = pz; forks = 1 + (int)(2.99f * syn_uni(g)); }
            const float d = sqrtf(px * px + py * py + pz * pz) + 1.f;
            if (!pass) { if (d < near) near = d; continue; }
            const int b = (int)((d - near) * (1.f / 343.f / 0.016f));
            if (b < 0 || b >= RAIN_BINS) continue;
            const float along = (px * dx + py * dy + pz * dz) / d, side = 1.f - 0.85f * along * along;
            s->e[b] += side * side * (branch ? 0.3f : 1.f) * (near / d) * (near / d);
        }
        if (pass) r->rng = q;
    }
    /* and what clouds and hills give back of it, for seconds */
    float tail = 0, late = 0; int last = 0;
    for (int i = 0; i < RAIN_BINS; i++) { tail += 0.010f * s->e[i]; tail *= 1.f - 0.016f / 1.3f; late += 0.016f / 0.5f * (tail - late); s->e[i] += late * 1.6f; if (s->e[i] > 1e-4f) last = i; }
    s->near = near; s->end = last * 0.016f; s->on = true;
    s->k = 0.024f * powf(near * 0.001f, -0.55f);                       /* in truth far more between near and far, too much to listen to */
    r->strikes++;
}

void rain_init(rain_t *r, float rate, uint32_t seed, double t)
{
    memset(r, 0, sizeof *r);
    r->rate = rate; r->dt = RAIN_BLOCK / rate; r->seed = syn_scatter(seed); r->t = t;
    r->rng = syn_scatter(seed * 2654435761u + (uint32_t)(t * 16.0) * 0x9e3779b9u);
    for (int i = 0; i < 8; i++) syn_rnd(&r->rng);
    for (int i = 0; i < W_N; i++) for (int b = 0; b < RAIN_BANDS; b++) k_pow[i][b] = powf(10.f, k_db[i][b] * 0.1f);
    syn_bands(rate, true, r->k, r->norm);
    static const float d[RAIN_CONTROLS] = { 0.45f, 0.4f, 0.6f, 0.5f, 0, 0.1f, 1.f, 0.15f, 0, 4.f, 0.4f };
    memcpy(r->want, d, sizeof d); memcpy(r->now, d, sizeof d);
    for (int i = 0; i < RAIN_ZONES; i++) {
        rain_zone_t *z = &r->z[i]; const float x = 2.f * i / (RAIN_ZONES - 1) - 1.f, a = (0.75f * x + 1.f) * 0.7854f;
        z->w.rng = syn_scatter(syn_rnd(&r->rng) + 0x9e3779b9u * (uint32_t)(i + 1)); z->w.pl = cosf(a); z->w.pr = sinf(a);
    }
    uint32_t q = r->seed;                                               /* the place stays the same, wherever one winds to */
    for (int i = 0; i < RAIN_LEAVES_N; i++) { const float hz = 1500.f * exp2f(0.75f * syn_gauss(&q)); r->leaf[i].hz = lim(hz, 450, 5500); r->leaf[i].ms = lim(7.f * powf(1500.f / hz, 0.7f), 2.2f, 14); r->leaf[i].pan = 0.7f * (2.f * syn_uni(&q) - 1.f); r->leaf[i].loud = 0.5f + 0.9f * syn_uni(&q); }
    for (int i = 0; i < RAIN_SHEETS; i++) {
        rain_sheet_t *m = &r->m[i]; const float x = 2.f * ((i * 7) % RAIN_SHEETS) / (RAIN_SHEETS - 1) - 1.f, a = (0.7f * x + 1.f) * 0.7854f;
        m->pl = cosf(a); m->pr = sinf(a); m->rng = syn_scatter(syn_rnd(&q) + (uint32_t)i);
        for (int k = 0; k < RAIN_MODES; k++) {
            const float hz = 260.f * exp2f(4.3f * (k + 0.15f + 0.8f * syn_uni(&q)) / RAIN_MODES), s = 0.17f * powf(hz * 0.0025f, -0.75f) * (0.7f + 0.6f * syn_uni(&q)), p = expf(-6.9f / (s * rate)), w = 6.2832f * hz / rate;
            m->cr[k] = p * cosf(w); m->ci[k] = p * sinf(w); m->in[k] = (0.4f + 0.9f * syn_uni(&q)) * (syn_uni(&q) < 0.5f ? -1.f : 1.f) * 0.6f;
        }
    }
    r->next = 5.f + 9.f * uni();
}

void rain_set(rain_t *r, rain_control_t c, float v, bool at_once) { r->want[c] = v; if (at_once) r->now[c] = v; }

/* what the sky does, once for each block */
static void sky(rain_t *r)
{
    const float dt = r->dt;
    for (int i = 0; i < RAIN_CONTROLS; i++) r->now[i] += dt * 0.8f * (r->want[i] - r->now[i]);
    const float *c = r->now, wind = c[RAIN_WIND], sum = c[RAIN_LEAVES] + c[RAIN_GROUND] + c[RAIN_ROOF];
    r->t += (double)dt;
    /* showers over minutes, and it thickens and thins within them */
    const float shower = 0.6f * at(r->seed ^ 1, r->t / 170.0) + 0.4f * at(r->seed ^ 2, r->t / 53.0) + 0.25f * at(r->seed ^ 3, r->t / 13.0);
    r->falls = lim(c[RAIN_RAIN] * (1.f + 0.75f * c[RAIN_CHANGES] * shower) + 0.12f * c[RAIN_CHANGES] * shower, 0.01f, 1);
    /* near drops: 25 a second in a drizzle, 480 in a cloudburst */
    if (sum > 0.01f && c[RAIN_DROPS] > 0.001f) {
        float p = 24.f * powf(20.f, r->falls) * dt * fminf(1.f, sum * 1.5f);
        for (; p > 0 && uni() < p / (1.f + 0.5f * p); p -= 0.5f) drop(r, sum);
    }
    /* the wash: 25 dB from the least to the most */
    const float all = 0.000013f * powf(10.f, 2.5f * (r->falls - 0.5f)), grain = lim(0.85f - 0.7f * r->falls, 0.1f, 0.8f), pour = r->falls * r->falls * 0.9f;
    for (int i = 0; i < RAIN_ZONES; i++) {
        rain_zone_t *z = &r->z[i]; const float x = 2.f * i / (RAIN_ZONES - 1) - 1.f;
        const float gust = at(r->seed ^ 11, r->t / 7.3 - x * 0.35) + 0.6f * at(r->seed ^ 12, r->t / 2.6 - x * 0.5) + 0.35f * at(r->seed ^ 13, r->t * 1.1 - x), g = expf((0.22f + 0.75f * wind) * gust);
        const float blow = 0.00006f * wind * wind * expf(1.5f * gust);
        z->w.even = sqrtf(1.f - grain);
        z->w.odds = (uint32_t)(4294967295.f * lim((90.f + 5200.f * r->falls * r->falls) / r->rate, 0, 0.2f));
        z->w.grain = sqrtf(grain) * 0.41f / sqrtf(lim((90.f + 5200.f * r->falls * r->falls) / r->rate, 1e-4f, 0.2f));
        for (int b = 0; b < RAIN_BANDS; b++) {
            /* each part of it stirs by itself: quickly, and over seconds */
            z->own[b] += dt * 26.f * (sqrtf(2.f / (dt * 26.f)) * 1.7f * (2.f * uni() - 1.f) * 0.58f - z->own[b]);
            z->slow[b] += dt * 1.7f * (sqrtf(2.f / (dt * 1.7f)) * (2.f * uni() - 1.f) - z->slow[b]);
            float p = c[RAIN_LEAVES] * k_pow[W_LEAVES][b] + c[RAIN_GROUND] * k_pow[W_GROUND][b] + c[RAIN_ROOF] * 0.6f * k_pow[W_ROOF][b];
            p = (p * (1.f - 0.5f * pour) + sum * pour * k_pow[W_POUR][b]) * all * g * expf((0.45f - 0.2f * r->falls) * z->own[b] + 0.32f * z->slow[b]);
            p += blow * k_pow[W_WIND][b] * expf(0.35f * z->slow[b]);
            z->g[b] = sqrtf(p) * r->norm[b];
        }
    }
    if (c[RAIN_THUNDER] > 0.005f && (r->next -= dt) <= 0) {
        rain_strike(r, lim(c[RAIN_DISTANCE] * expf(0.45f * gauss()), 0.25f, 25));
        r->next = (6.f - 14.f * logf(1e-3f + uni())) / lim(c[RAIN_THUNDER], 0.02f, 1);
    }
}

static void thunder(rain_t *r, rain_strike_t *s, float *l, float *rr)
{
    const float d = s->near + 343.f * s->t, km = d * 0.001f; const int b = (int)(s->t * (1.f / 0.016f));
    const float e = b < RAIN_BINS ? s->e[b] : 0, quick = lim(0.5f / km, 0.03f, 0.5f);          /* wind and warm air smear what comes from far */
    float h[RAIN_BANDS], st[RAIN_BANDS];
    for (int i = 0; i < RAIN_BANDS; i++) {
        const float to = s->k * sqrtf(e) * powf(10.f, (k_thunder[i] - k_air[i] * km) * 0.05f) * r->norm[i];
        h[i] = s->g[i]; s->g[i] += quick * (to - s->g[i]); st[i] = s->g[i];
    }
    for (int i = 0; i < RAIN_BANDS - 1; i++) { h[i] -= h[i + 1]; st[i] -= st[i + 1]; }          /* h[i + 1] is still whole */
    for (int i = 0; i < RAIN_BANDS; i++) st[i] = (st[i] - h[i]) * (1.f / RAIN_BLOCK);
    const float cut = 1.f - expf(-6.2832f * (240.f + 9000.f * expf(-km / 1.2f)) / r->rate);
    for (int n = 0; n < RAIN_BLOCK; n++) {
        float y[3];
        for (int c = 0; c < 3; c++) {                                    /* one in the middle, and one for each side */
            const uint32_t q = syn_rnd(&s->rng[c]); float x = (float)(int32_t)q * (1.f / 2147483648.f), *a = s->lp[c][0], *d2 = s->lp[c][1], v = 0;
            if ((q * 2654435769u) < 7000000u) x *= 9.f;                   /* single shocks in it */
            for (int i = 0; i < RAIN_BANDS - 1; i++) { a[i] += r->k[i] * (x - a[i]); d2[i] += r->k[i] * (a[i] - d2[i]); v += h[i] * d2[i]; }
            y[c] = v + h[RAIN_BANDS - 1] * x;
        }
        for (int i = 0; i < RAIN_BANDS; i++) h[i] += st[i];
        for (int c = 0; c < 2; c++) { float *a = s->cut[c]; a[0] += cut * (0.8f * y[0] + 0.6f * y[c + 1] - a[0]); a[1] += cut * (a[0] - a[1]); }
        l[n] += s->cut[0][1]; rr[n] += s->cut[1][1];
    }
    if ((s->t += r->dt) > s->end + 0.5f) s->on = false;
}

static void block(rain_t *r, float *restrict l, float *restrict rr)
{
    float was[RAIN_ZONES][RAIN_BANDS];
    for (int i = 0; i < RAIN_ZONES; i++) memcpy(was[i], r->z[i].g, sizeof was[i]);
    sky(r);
    memset(l, 0, RAIN_BLOCK * sizeof *l); memset(rr, 0, RAIN_BLOCK * sizeof *rr);
    for (int i = 0; i < RAIN_ZONES; i++) {
        rain_zone_t *z = &r->z[i];
        for (int b = 0; b < RAIN_BANDS; b++) z->g[b] = was[i][b] + 0.3f * (z->g[b] - was[i][b]);
        syn_wash(&z->w, r->k, was[i], z->g, l, rr);
    }
    syn_pops(r->h, RAIN_HITS, l, rr);
    if (r->now[RAIN_ROOF] > 0.002f) {
        /* the many small and far drops drum on it, too */
        const float rate = (60.f + 2600.f * r->falls * r->falls) * r->dt, a = 0.0006f * powf(10.f, 0.55f * r->falls) * sqrtf(r->now[RAIN_ROOF]);
        for (int i = 0; i < RAIN_SHEETS; i++) {
            rain_sheet_t *m = &r->m[i];
            for (float p = rate; p > 0 && uni() < p; p -= 1.f) m->push[syn_rnd(&r->rng) & (RAIN_BLOCK - 1)] += a / sqrtf(0.02f + uni());
            for (int n = 0; n < RAIN_BLOCK; n++) {
                m->soft += 0.45f * (m->push[n] - m->soft);
                float y = 0;
                for (int k = 0; k < RAIN_MODES; k++) { const float x = m->x[k] * m->cr[k] - m->y[k] * m->ci[k] + m->in[k] * m->soft; m->y[k] = m->x[k] * m->ci[k] + m->y[k] * m->cr[k]; m->x[k] = x; y += m->y[k]; }
                l[n] += m->pl * y; rr[n] += m->pr * y;
            }
            memcpy(m->push, m->push + RAIN_BLOCK, RAIN_BLOCK * sizeof(float)); memset(m->push + RAIN_BLOCK, 0, RAIN_BLOCK * sizeof(float));
        }
    }
    for (int i = 0; i < RAIN_STRIKES; i++) if (r->s[i].on) thunder(r, &r->s[i], l, rr);
    syn_last(&r->last, r->rate, r->now[RAIN_HIGHS], l, rr);
}

void rain_render(rain_t *r, float *l, float *rr, int n) { for (; n >= RAIN_BLOCK; n -= RAIN_BLOCK, l += RAIN_BLOCK, rr += RAIN_BLOCK) block(r, l, rr); }
