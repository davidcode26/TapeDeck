/* See qr.h. In this order: what is dark; the three large squares in the corners; the small one near the fourth, which shows how the code is tilted;
 * its squares, one by one; and what they say, with what was misread put right. */
#include "qr.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define MOST_V 10
#define MOST_N (17 + 4 * MOST_V)
#define CORNERS 24
typedef struct { float x, y, size; int seen; } spot_t;       /* size: of one square of the code */
typedef struct { const uint8_t *dark; int w, h; } pic_t;
typedef struct { float a[8]; } warp_t;                       /* from the code's squares to the picture */

static bool dark(const pic_t *p, int x, int y) { return x >= 0 && y >= 0 && x < p->w && y < p->h && p->dark[y * p->w + x]; }

/* darker than what is around it: light falls differently on each part. Each point with its neighbours, against the camera's noise */
static void darken(const uint8_t *g, int w, int h, int stride, uint8_t *o, uint32_t *s)
{
    const int r = (w < h ? w : h) / 16 + 1, l = w + 1;
    memset(s, 0, (size_t)l * sizeof *s);
    for (int y = 0; y < h; y++) {
        uint32_t row = 0;
        s[(y + 1) * l] = 0;
        for (int x = 0; x < w; x++) { row += g[y * stride + x]; s[(y + 1) * l + x + 1] = s[y * l + x + 1] + row; }
    }
    for (int y = 0; y < h; y++) {
        const int t = y < r ? 0 : y - r, b = y + r >= h ? h : y + r + 1;
        for (int x = 0; x < w; x++) {
            const int a = x < r ? 0 : x - r, e = x + r >= w ? w : x + r + 1;
            const uint32_t sum = s[b * l + e] - s[t * l + e] - s[b * l + a] + s[t * l + a], n = (uint32_t)((b - t) * (e - a));
            const int t1 = y ? y - 1 : 0, b1 = y + 2 > h ? h : y + 2, a1 = x ? x - 1 : 0, e1 = x + 2 > w ? w : x + 2;
            const uint32_t near = s[b1 * l + e1] - s[t1 * l + e1] - s[b1 * l + a1] + s[t1 * l + a1], m = (uint32_t)((b1 - t1) * (e1 - a1));
            o[y * w + x] = (uint64_t)(near + 7 * m) * n < (uint64_t)sum * m;
        }
    }
}

/* 1 1 3 1 1, as a line through the middle of a corner's square has it. Returns the size of one, or 0 */
static float ones(const int c[5])
{
    const int all = c[0] + c[1] + c[2] + c[3] + c[4];
    if (all < 7 || !c[0] || !c[1] || !c[2] || !c[3] || !c[4]) return 0;
    const float u = (float)all / 7, d = u * 0.6f + 0.5f;
    return fabsf((float)c[0] - u) < d && fabsf((float)c[1] - u) < d && fabsf((float)c[2] - 3 * u) < 2 * d && fabsf((float)c[3] - u) < d && fabsf((float)c[4] - u) < d ? u : 0;
}
/* the same through x, y in the direction dx, dy: moves the point to the middle */
static float across(const pic_t *p, float *x, float *y, int dx, int dy, int most)
{
    int c[5] = { 0 }, px = (int)*x, py = (int)*y, back = 0, on = 0;
    if (!dark(p, px, py)) return 0;
    for (int k = 2, i = 0; k >= 0; k--) for (const bool want = k != 1; dark(p, px - i * dx, py - i * dy) == want && px - i * dx >= 0 && py - i * dy >= 0 && px - i * dx < p->w; i++) { if (++c[k] > most) return 0; if (k == 2) back++; }
    for (int k = 2, i = 1; k < 5; k++) for (const bool want = k != 3; dark(p, px + i * dx, py + i * dy) == want && px + i * dx < p->w && py + i * dy < p->h && px + i * dx >= 0; i++) { if (++c[k] > most) return 0; if (k == 2) on++; }
    const float u = ones(c), m = (float)(on - back + 1) / 2;
    if (u > 0) { *x += m * (float)dx; *y += m * (float)dy; }
    return u;
}
static int corners(const pic_t *p, spot_t f[CORNERS])
{
    int n = 0;
    for (int y = 1; y < p->h; y += 2) {
        int c[5] = { 0 }, k = 0;
        for (int x = 0; x <= p->w; x++) {
            const bool d = x < p->w && dark(p, x, y);
            if (d == (k % 2 == 0) && x < p->w) { c[k]++; continue; }
            if (k == 0 && !c[0]) continue;
            if (k < 4) { c[++k] = 1; continue; }
            if (ones(c) > 0) {
                float fx = (float)x - (float)c[4] - (float)c[3] - (float)c[2] / 2, fy = (float)y;
                const int most = 4 * (c[0] + c[1] + c[2] + c[3] + c[4]);
                const float v = across(p, &fx, &fy, 0, 1, most), h = v > 0 ? across(p, &fx, &fy, 1, 0, most) : 0;
                float gx = fx, gy = fy;
                if (h > 0 && v < h * 2.5f && h < v * 2.5f && across(p, &gx, &gy, 1, 1, most) > 0) {
                    const float u = (v + h) / 2;
                    int i = 0;
                    while (i < n && !(fabsf(f[i].x - fx) < 3 * u && fabsf(f[i].y - fy) < 3 * u)) i++;
                    if (i < n) { spot_t *s = &f[i]; const float a = (float)s->seen; s->x = (s->x * a + fx) / (a + 1); s->y = (s->y * a + fy) / (a + 1); s->size = (s->size * a + u) / (a + 1); s->seen++; }
                    else {                                   /* a real one is seen on many lines, a speck on one or two */
                        i = n;
                        if (n < CORNERS) n++; else { i = 0; for (int q = 1; q < n; q++) if (f[q].seen < f[i].seen || (f[q].seen == f[i].seen && f[q].y < f[i].y)) i = q; }
                        f[i] = (spot_t){ fx, fy, u, 1 };
                    }
                }
            }
            c[0] = c[2]; c[1] = c[3]; c[2] = c[4]; c[3] = 1; c[4] = 0; k = 3;      /* light now: it may be the one before the last dark */
        }
    }
    return n;
}

/* four points to four points */
static bool warp(const float from[4][2], const float to[4][2], warp_t *o)
{
    double m[8][9];
    for (int i = 0; i < 4; i++) {
        const double u = from[i][0], v = from[i][1], x = to[i][0], y = to[i][1];
        const double a[9] = { u, v, 1, 0, 0, 0, -u * x, -v * x, x }, b[9] = { 0, 0, 0, u, v, 1, -u * y, -v * y, y };
        memcpy(m[2 * i], a, sizeof a);
        memcpy(m[2 * i + 1], b, sizeof b);
    }
    for (int i = 0; i < 8; i++) {
        int b = i;
        for (int k = i + 1; k < 8; k++) if (fabs(m[k][i]) > fabs(m[b][i])) b = k;
        if (fabs(m[b][i]) < 1e-9) return false;
        if (b != i) for (int j = 0; j < 9; j++) { const double t = m[i][j]; m[i][j] = m[b][j]; m[b][j] = t; }
        for (int k = 0; k < 8; k++) if (k != i) { const double q = m[k][i] / m[i][i]; for (int j = i; j < 9; j++) m[k][j] -= q * m[i][j]; }
    }
    for (int i = 0; i < 8; i++) o->a[i] = (float)(m[i][8] / m[i][i]);
    return true;
}
static void place(const warp_t *t, float u, float v, float *x, float *y)
{
    const float d = t->a[6] * u + t->a[7] * v + 1;
    *x = (t->a[0] * u + t->a[1] * v + t->a[2]) / d;
    *y = (t->a[3] * u + t->a[4] * v + t->a[5]) / d;
}

/* The small square: a dark one in a light ring in a dark ring. Looked for around the place where it would be if nothing were tilted: the best fit there */
static bool small_one(const pic_t *p, const warp_t *t, float c, float u, float *bx, float *by)
{
    float ox, oy, rx, ry, dx, dy;
    place(t, c, c, &ox, &oy);
    place(t, c + 1, c, &rx, &ry);
    place(t, c, c + 1, &dx, &dy);
    rx -= ox; ry -= oy; dx -= ox; dy -= oy;
    const int far = (int)(5 * u) + 2;
    float best = 0, sx = 0, sy = 0, n = 0;
    for (int y = -far; y <= far; y++) for (int x = -far; x <= far; x++) {
        int good = 0;
        for (int j = -2; j <= 2; j++) for (int i = -2; i <= 2; i++) {
            const bool want = abs(i) == 2 || abs(j) == 2 || (!i && !j);
            good += dark(p, (int)(ox + (float)x + (float)i * rx + (float)j * dx + 0.5f), (int)(oy + (float)y + (float)i * ry + (float)j * dy + 0.5f)) == want;
        }
        if ((float)good > best) { best = (float)good; sx = sy = n = 0; }
        if ((float)good == best) { sx += ox + (float)x; sy += oy + (float)y; n++; }
    }
    if (best < 22) return false;
    *bx = sx / n; *by = sy / n;
    return true;
}

/* ---- what the squares say ---- */
typedef struct { int v, n; uint8_t m[MOST_N][MOST_N]; } code_t;
static bool used(const code_t *c, int x, int y)              /* not a place for text */
{
    const int n = c->n;
    if ((x < 9 && y < 9) || (x >= n - 8 && y < 9) || (x < 9 && y >= n - 8) || x == 6 || y == 6) return true;
    if (c->v >= 7 && ((x >= n - 11 && y < 6) || (y >= n - 11 && x < 6))) return true;
    if (c->v < 2) return false;
    const int last = n - 7, mid = c->v >= 7 ? (last + 6) / 2 : 0, at[3] = { 6, last, mid };
    for (int i = 0; i < (mid ? 3 : 2); i++) for (int j = 0; j < (mid ? 3 : 2); j++) {
        const int a = at[i], b = at[j];
        if ((a == 6 && b == 6) || (a == 6 && b == last) || (a == last && b == 6)) continue;
        if (abs(x - a) <= 2 && abs(y - b) <= 2) return true;
    }
    return false;
}
static int bits_on(uint32_t v) { return __builtin_popcount(v); }
static int format(const code_t *c)                           /* how well it is secured, two bits, and its mask, three. -1: unreadable */
{
    uint32_t a = 0, b = 0;
    for (int i = 0; i < 15; i++) {
        const int ax = i < 6 ? 8 : i < 8 ? 8 : i == 8 ? 7 : 14 - i, ay = i < 6 ? i : i < 8 ? i + 1 : 8;
        a |= (uint32_t)c->m[ay][ax] << i;
        b |= (uint32_t)(i < 8 ? c->m[8][c->n - 1 - i] : c->m[c->n - 15 + i][8]) << i;
    }
    int best = 99, is = -1;
    for (int f = 0; f < 32; f++) {
        uint32_t r = (uint32_t)f;
        for (int i = 0; i < 10; i++) r = (r << 1) ^ ((r >> 9) * 0x537);
        const uint32_t w = ((uint32_t)f << 10 | (r & 0x3ff)) ^ 0x5412;
        const int da = bits_on(w ^ a), db = bits_on(w ^ b), d = da < db ? da : db;
        if (d < best) { best = d; is = f; }
    }
    return best <= 3 ? is : -1;
}
static bool masked(int k, int x, int y)
{
    switch (k) {
    case 0: return (x + y) % 2 == 0;
    case 1: return y % 2 == 0;
    case 2: return x % 3 == 0;
    case 3: return (x + y) % 3 == 0;
    case 4: return (x / 3 + y / 2) % 2 == 0;
    case 5: return x * y % 2 + x * y % 3 == 0;
    case 6: return (x * y % 2 + x * y % 3) % 2 == 0;
    default: return ((x + y) % 2 + x * y % 3) % 2 == 0;
    }
}

/* ---- Reed and Solomon ---- */
static uint8_t s_exp[512], s_log[256];
static void powers(void)
{
    int v = 1;
    for (int i = 0; i < 255; i++) { s_exp[i] = s_exp[i + 255] = (uint8_t)v; s_log[v] = (uint8_t)i; v <<= 1; if (v & 256) v ^= 0x11d; }
}
static uint8_t mul(uint8_t a, uint8_t b) { return a && b ? s_exp[s_log[a] + s_log[b]] : 0; }
static uint8_t over(uint8_t a, uint8_t b) { return a ? s_exp[s_log[a] + 255 - s_log[b]] : 0; }
static bool mend(uint8_t *d, int n, int e)                   /* e bytes of the n are there for that: half as many may be wrong */
{
    uint8_t s[32], c[33] = { 1 }, b[33] = { 1 }, t[33], w[32] = { 0 };
    bool fine = true;
    for (int i = 0; i < e; i++) { s[i] = 0; for (int k = 0; k < n; k++) s[i] = mul(s[i], s_exp[i]) ^ d[k]; fine &= !s[i]; }
    if (fine) return true;
    int l = 0, m = 1;
    uint8_t was = 1;
    for (int i = 0; i < e; i++) {
        uint8_t q = s[i];
        for (int k = 1; k <= l; k++) q ^= mul(c[k], s[i - k]);
        if (!q) { m++; continue; }
        memcpy(t, c, sizeof t);
        const uint8_t f = over(q, was);
        for (int k = 0; k + m <= e; k++) c[k + m] ^= mul(f, b[k]);
        if (2 * l <= i) { l = i + 1 - l; memcpy(b, t, sizeof b); was = q; m = 1; } else m++;
    }
    if (2 * l > e) return false;
    for (int i = 0; i < e; i++) for (int k = 0; k <= i && k <= l; k++) w[i] ^= mul(c[k], s[i - k]);
    int found = 0;
    for (int i = 0; i < n; i++) {
        const uint8_t x = s_exp[(255 - i) % 255];            /* 1 / its place */
        uint8_t v = 0, p = 1, dv = 0, wv = 0;
        for (int k = 0; k <= l; k++) { v ^= mul(c[k], p); if (k % 2) dv ^= mul(c[k], over(p, x)); p = mul(p, x); }
        if (v) continue;
        p = 1;
        for (int k = 0; k < l; k++) { wv ^= mul(w[k], p); p = mul(p, x); }
        if (!dv) return false;
        d[n - 1 - i] ^= mul(over(wv, dv), s_exp[i % 255]);
        found++;
    }
    return found == l;
}

/* by version, 1 to 10, and by how well it is secured: M, L, H, Q, as the format has them */
static const uint8_t k_ecc[4][MOST_V] = { { 10, 16, 26, 18, 24, 16, 18, 22, 22, 26 }, { 7, 10, 15, 20, 26, 18, 20, 24, 30, 18 }, { 17, 28, 22, 16, 22, 28, 26, 26, 24, 28 }, { 13, 22, 18, 26, 18, 24, 18, 22, 20, 24 } };
static const uint8_t k_blocks[4][MOST_V] = { { 1, 1, 1, 2, 2, 4, 4, 4, 5, 5 }, { 1, 1, 1, 1, 1, 2, 2, 2, 2, 4 }, { 1, 1, 2, 4, 4, 4, 5, 6, 8, 8 }, { 1, 1, 2, 2, 4, 4, 6, 6, 8, 8 } };

typedef struct { const uint8_t *d; int at, n; } bits_t;
static int take(bits_t *b, int n)
{
    int v = 0;
    if (b->at + n > b->n) { b->at = b->n; return -1; }
    for (; n--; b->at++) v = v << 1 | (b->d[b->at / 8] >> (7 - b->at % 8) & 1);
    return v;
}
static bool text(const uint8_t *d, int n, int v, char *o, size_t cap)
{
    static const char abc[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ $%*+-./:";
    bits_t b = { d, 0, n * 8 };
    size_t l = 0;
#define PUT(c) do { if (l + 1 >= cap) return false; o[l++] = (char)(c); } while (0)
    for (int kind; (kind = take(&b, 4)) > 0;) {
        if (kind == 7) { const int e = take(&b, 8); if (e < 0) return false; if (e & 128) take(&b, e & 64 ? 16 : 8); continue; }       /* which letters these are: UTF-8, hopefully */
        if (kind != 1 && kind != 2 && kind != 4) return false;
        int k = take(&b, kind == 1 ? (v < 10 ? 10 : 12) : kind == 2 ? (v < 10 ? 9 : 11) : v < 10 ? 8 : 16);
        if (k < 0) return false;
        if (kind == 4) for (; k > 0; k--) { const int c = take(&b, 8); if (c < 0) return false; PUT(c); }
        else if (kind == 2) for (; k > 0; k -= 2) {
            const int c = take(&b, k > 1 ? 11 : 6);
            if (c < 0 || c >= (k > 1 ? 45 * 45 : 45)) return false;
            if (k > 1) PUT(abc[c / 45]);
            PUT(abc[c % 45]);
        } else for (; k > 0; k -= 3) {
            const int c = take(&b, k > 2 ? 10 : k > 1 ? 7 : 4);
            if (c < 0 || c > 999) return false;
            if (k > 2) PUT('0' + c / 100);
            if (k > 1) PUT('0' + c / 10 % 10);
            PUT('0' + c % 10);
        }
    }
    o[l] = 0;
    return l > 0;
}
static bool say(const code_t *c, char *out, size_t cap)
{
    const int f = format(c);
    if (f < 0) return false;
    static const int room[MOST_V] = { 26, 44, 70, 100, 134, 172, 196, 242, 292, 346 };
    uint8_t raw[346], d[346];
    const int all = room[c->v - 1];
    int n = 0;
    memset(raw, 0, sizeof raw);
    for (int x = c->n - 1, up = 1; x > 0; x -= 2, up = !up) {
        if (x == 6) x--;
        for (int i = 0; i < c->n; i++) for (int k = 0; k < 2; k++) {
            const int y = up ? c->n - 1 - i : i;
            if (used(c, x - k, y)) continue;
            if (n < all * 8) raw[n / 8] |= (uint8_t)((c->m[y][x - k] ^ masked(f & 7, x - k, y)) << (7 - n % 8));
            n++;
        }
    }
    if (n / 8 != all) return false;
    const int ecc = k_ecc[f >> 3][c->v - 1], blocks = k_blocks[f >> 3][c->v - 1], data = all / blocks - ecc, longer = all % blocks;      /* the last ones are one longer */
    int l = 0;
    for (int b = 0; b < blocks; b++) {
        uint8_t one[256];
        const int extra = b >= blocks - longer;
        for (int i = 0; i < data; i++) one[i] = raw[i * blocks + b];
        if (extra) one[data] = raw[data * blocks + b - (blocks - longer)];
        for (int i = 0; i < ecc; i++) one[data + extra + i] = raw[data * blocks + longer + i * blocks + b];
        if (!mend(one, data + extra + ecc, ecc)) return false;
        memcpy(d + l, one, (size_t)(data + extra));
        l += data + extra;
    }
    return text(d, l, c->v, out, cap);
}

static bool look(const pic_t *p, const spot_t *a, const spot_t *b, const spot_t *c, int v, char *out, size_t cap)      /* a: the corner, b: right of it, c: below */
{
    static _Thread_local code_t q;
    q.v = v;
    q.n = 17 + 4 * v;
    const float e = (float)q.n - 3.5f, s = (float)q.n - 6.5f;
    const float from[4][2] = { { 3.5f, 3.5f }, { e, 3.5f }, { 3.5f, e }, { e, e } };
    float to[4][2] = { { a->x, a->y }, { b->x, b->y }, { c->x, c->y }, { b->x + c->x - a->x, b->y + c->y - a->y } };
    warp_t flat, t;
    if (!warp(from, to, &flat)) return false;
    for (int way = v > 1 ? 0 : 1; way < 2; way++) {
        t = flat;
        if (!way) {
            float x, y;
            if (!small_one(p, &flat, s, (a->size + b->size + c->size) / 3, &x, &y)) continue;
            const float with[4][2] = { { 3.5f, 3.5f }, { e, 3.5f }, { 3.5f, e }, { s, s } };
            to[3][0] = x; to[3][1] = y;
            if (!warp(with, to, &t)) continue;
        }
        for (int y = 0; y < q.n; y++) for (int x = 0; x < q.n; x++) {
            int on = 0;
            for (int k = 0; k < 5; k++) {
                float px, py;
                place(&t, (float)x + 0.5f + (k == 1 ? 0.2f : k == 2 ? -0.2f : 0), (float)y + 0.5f + (k == 3 ? 0.2f : k == 4 ? -0.2f : 0), &px, &py);
                on += dark(p, (int)(px + 0.5f), (int)(py + 0.5f));
            }
            q.m[y][x] = on > 2;
        }
        if (say(&q, out, cap)) return true;
    }
    return false;
}

bool qr_read(const uint8_t *gray, int w, int h, int stride, uint8_t *work, uint32_t *sums, char *out, size_t cap)
{
    if (!s_exp[0]) powers();
    darken(gray, w, h, stride, work, sums);
    const pic_t p = { work, w, h };
    spot_t f[CORNERS];
    int n = corners(&p, f);
    for (int i = 1; i < n; i++) for (int k = i; k > 0 && f[k].seen > f[k - 1].seen; k--) { const spot_t t = f[k]; f[k] = f[k - 1]; f[k - 1] = t; }
    if (n > 10) n = 10;
    for (int i = 0; i < n; i++) for (int j = 0; j < n; j++) for (int k = 0; k < n; k++) {
        if (i == j || j == k || i == k) continue;
        const spot_t *a = &f[i], *b = &f[j], *c = &f[k];
        const float bx = b->x - a->x, by = b->y - a->y, cx = c->x - a->x, cy = c->y - a->y, lb = hypotf(bx, by), lc = hypotf(cx, cy);
        const float most = fmaxf(a->size, fmaxf(b->size, c->size)), least = fminf(a->size, fminf(b->size, c->size));
        if (bx * cy - by * cx <= 0 || most > 2.2f * least || lb > 1.8f * lc || lc > 1.8f * lb || fabsf(bx * cx + by * cy) > 0.5f * lb * lc) continue;       /* not mirrored, and about a right angle */
        /* how many squares are between two corners: measured along the line, as a tilted code is narrower one way */
        const float across_b = lb / ((a->size + b->size) / 2), across_c = lc / ((a->size + c->size) / 2);
        const float turn = fmaxf(fabsf(bx), fabsf(by)) / lb, turn_c = fmaxf(fabsf(cx), fabsf(cy)) / lc;      /* a slanted line through it is longer */
        const int v = (int)lroundf(((across_b / turn + across_c / turn_c) / 2 + 7 - 17) / 4);
        for (int d = 0; d < 7; d++) {
            const int is = v + (d % 2 ? (d + 1) / 2 : -d / 2);
            if (is >= 1 && is <= MOST_V && look(&p, a, b, c, is, out, cap)) return true;
        }
    }
    return false;
}
