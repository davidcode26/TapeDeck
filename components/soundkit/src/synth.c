#include "soundkit/synth.h"

void syn_bands(float rate, bool steep, float k[SYN_BANDS - 1], float norm[SYN_BANDS])
{
    static const float hz[SYN_BANDS - 1] = { 100, 300, 900, 2500, 6500 };
    for (int b = 0; b < SYN_BANDS - 1; b++) k[b] = 1.f - expf(-6.2832f * hz[b] / rate);
    float lp[SYN_BANDS - 1] = { 0 }, two[SYN_BANDS - 1] = { 0 }, sum[SYN_BANDS] = { 0 }; uint32_t q = 77;
    for (int i = 0; i < 40000; i++) {
        float x = (int32_t)syn_rnd(&q) * (1.f / 2147483648.f), last = 0;
        for (int b = 0; b < SYN_BANDS - 1; b++) { lp[b] += k[b] * (x - lp[b]); two[b] = steep ? two[b] + k[b] * (lp[b] - two[b]) : lp[b]; sum[b] += (two[b] - last) * (two[b] - last); last = two[b]; }
        sum[SYN_BANDS - 1] += (x - last) * (x - last);
    }
    for (int b = 0; b < SYN_BANDS; b++) norm[b] = sqrtf(40000.f / sum[b]);
}

void syn_shelf(float rate, float open, float out[5])
{
    const float w = 6.2832f * 6500.f / rate, A = powf(10.f, 9.f * open / 40.f), c = cosf(w), al = sinf(w) * 0.5f * sqrtf((A + 1.f / A) * (1.f / 0.55f - 1.f) + 2.f), q = 2.f * sqrtf(A) * al, n = 1.f / ((A + 1) - (A - 1) * c + q);
    const float k[5] = { A * ((A + 1) + (A - 1) * c + q) * n, -2.f * A * ((A - 1) + (A + 1) * c) * n, A * ((A + 1) + (A - 1) * c - q) * n, 2.f * ((A - 1) - (A + 1) * c) * n, ((A + 1) - (A - 1) * c - q) * n };
    memcpy(out, k, sizeof k);
}

bool syn_pop(syn_pop_t *t, int count, float rate, uint32_t *rng, float hz, float ring, float hit, float amp, float pan, float slide, int wait)
{
    syn_pop_t *q = t; float low = 1e9f;
    for (int i = 0; i < count; i++) { const float e = t[i].env > 0 ? t[i].now : 0; if (e < low) { low = e; q = &t[i]; if (e <= 0) break; } }
    if (low > amp) return false;
    const float n = ring * 0.001f * rate / 6.9f, burst = fmaxf(hit * 0.001f * rate, 8.f), d = expf(-1.f / n), w = 6.2832f * hz / rate, g = w * slide * SYN_BLOCK / rate, a = (pan + 1.f) * 0.7854f;
    *q = (syn_pop_t){ .cr = d * cosf(w), .ci = d * sinf(w), .gr = cosf(g), .gi = sinf(g), .env = 2.4f * amp * sqrtf((n + burst) / (n * burst)), .fade = expf(-1.f / burst), .now = amp * 2.f,
        .l = cosf(a), .r = sinf(a), .wait = wait, .rng = syn_scatter(syn_rnd(rng)) | 1u };
    return true;
}

void syn_pops(syn_pop_t *t, int count, float *restrict l, float *restrict r)
{
    for (int i = 0; i < count; i++) {
        syn_pop_t *h = &t[i];
        if (h->env <= 0) continue;
        if (h->wait >= SYN_BLOCK) { h->wait -= SYN_BLOCK; continue; }
        float x = h->x, y = h->y, env = h->env; uint32_t q = h->rng;
        for (int n = h->wait; n < SYN_BLOCK; n++) {
            q ^= q << 13; q ^= q >> 17; q ^= q << 5;
            const float u = x * h->cr - y * h->ci + env * (float)(int32_t)q * (1.f / 2147483648.f); y = x * h->ci + y * h->cr; x = u; env *= h->fade;
            l[n] += h->l * y; r[n] += h->r * y;
        }
        const float c = h->cr * h->gr - h->ci * h->gi; h->ci = h->cr * h->gi + h->ci * h->gr; h->cr = c;
        h->x = x; h->y = y; h->rng = q; h->wait = 0; h->now = sqrtf(x * x + y * y) + env; h->env = h->now < 2e-6f ? 0 : env;
    }
}

void syn_wash(syn_wash_t *w, const float k[SYN_BANDS - 1], const float was[SYN_BANDS], const float g[SYN_BANDS], float *restrict l, float *restrict r)
{
    float h[SYN_BANDS], st[SYN_BANDS], a[2][SYN_BANDS - 1]; uint32_t q = w->rng;
    for (int b = 0; b < SYN_BANDS; b++) h[b] = was[b] - (b < SYN_BANDS - 1 ? was[b + 1] : 0);
    for (int b = 0; b < SYN_BANDS; b++) st[b] = (g[b] - (b < SYN_BANDS - 1 ? g[b + 1] : 0) - h[b]) * (1.f / SYN_BLOCK);
    memcpy(a, w->lp, sizeof a);
    const float even = w->even, grain = w->grain; const uint32_t odds = w->odds;
    for (int n = 0; n < SYN_BLOCK; n++) {
        q ^= q << 13; q ^= q >> 17; q ^= q << 5;
        float x = (float)(int32_t)q * (1.f / 2147483648.f) * even;
        const uint32_t p = q * 2654435769u;
        if (p < odds) x += grain * ((q & 64) ? 1.f : -1.f) * (0.35f + 1.3f * (float)(q >> 24 & 127) * (1.f / 127.f));
        float y = h[SYN_BANDS - 1] * x;
        for (int b = 0; b < SYN_BANDS - 1; b++) { a[0][b] += k[b] * (x - a[0][b]); a[1][b] += k[b] * (a[0][b] - a[1][b]); y += h[b] * a[1][b]; }
        for (int b = 0; b < SYN_BANDS; b++) h[b] += st[b];
        l[n] += w->pl * y; r[n] += w->pr * y;
    }
    memcpy(w->lp, a, sizeof a); w->rng = q;
}

void syn_last(syn_last_t *e, float rate, float open, float *restrict l, float *restrict r)
{
    if (!e->c[0] || fabsf(open - e->open) > 0.01f) syn_shelf(rate, e->open = open, e->c);
    for (int n = 0; n < SYN_BLOCK; n++) {
        float *io[2] = { &l[n], &r[n] };
        for (int c = 0; c < 2; c++) {
            const float y = syn_bq(e->c, e->u[c], *io[c]);
            e->hp[c] += 0.0033f * (y - e->hp[c]);
            *io[c] = y - e->hp[c];
        }
    }
}
