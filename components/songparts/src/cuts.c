/* Where a song changes. What counts as a change comes from the whole song: its short blocks are put into groups, then every moment goes to
 * the group it is like, where changing over has to be worth it. Then each change is pinned down to about a tenth of a second, and if the
 * old sound ends before the new one has settled, what is between them is a transition. */
#include "inside.h"

#define BLOCKS 700                                           /* a song is taken apart into at most so many */
#define FADED      4.0f                                      /* dB below what it was: from there on it is a fade */
#define DEEP       20.0f                                     /* dB a fade goes down */
#define LOOK   0.25f                                         /* a print hears this much further than where it stands; measured where the changes are known */

static int by_size(const void *a, const void *b) { const float x = *(const float *)a, y = *(const float *)b; return (x > y) - (x < y); }
static float median(float *v, int n)                         /* v is sorted by that */
{
    if (n < 1) return 0;
    qsort(v, (size_t)n, sizeof *v, by_size);
    return n & 1 ? v[n / 2] : 0.5f * (v[n / 2 - 1] + v[n / 2]);
}
static float within(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }
static int   least(int a, int b) { return a < b ? a : b; }
static int   most(int a, int b) { return a > b ? a : b; }

void sp_feats(const uint8_t *steps, int stride, int n, uint8_t *out)
{
    for (int t = 0; t < n; t++, steps += stride, out += SP_FEATS)
        for (int i = 0; i < TONES; i++) {
            out[i] = i & 1 ? steps[i / 2] >> 4 : steps[i / 2] & 15;
            out[TONES + i] = t ? (uint8_t)abs(out[i] - out[i - SP_FEATS]) : 0;
        }
}

static float spread(const uint8_t *f, int n, int from, int cols)              /* standard deviation of all of these columns together */
{
    double s = 0, q = 0;
    for (int t = 0; t < n; t++) for (int i = from; i < from + cols; i++) { const double x = f[t * SP_FEATS + i]; s += x; q += x * x; }
    const double k = (double)n * cols;
    return k > 0 ? (float)sqrt(fmax(q / k - s / k * (s / k), 0)) : 0;
}

bool sp_quick(const uint8_t *f, int n, float *out)
{
    enum { W = 4 };
    memset(out, 0, (size_t)(n + 1) * sizeof *out);
    if (n <= 2 * W) return true;
    float *copy = malloc((size_t)n * sizeof *copy);
    if (!copy) return false;
    const float all = spread(f, n, 0, SP_FEATS) + 1e-6f;
    for (int t = W; t <= n - W; t++) {
        float d = 0;
        for (int i = 0; i < SP_FEATS; i++) {
            int x = 0;
            for (int k = 0; k < W; k++) x += f[(t + k) * SP_FEATS + i] - f[(t - 1 - k) * SP_FEATS + i];
            d += (float)(x * x);
        }
        copy[t - W] = out[t] = sqrtf(d) / all / W;
    }
    const float usual = median(copy, n - 2 * W + 1) + 1e-6f;
    for (int t = W; t <= n - W; t++) out[t] /= usual;
    free(copy);
    return true;
}

/* how much the sound after a moment differs from that before it, over 4, 8 and 14 seconds */
static void change(const uint8_t *f, int n, float *out)
{
    static const int wide[3] = { 8, 16, 30 };
    const float all = spread(f, n, 0, TONES) + 1e-6f;
    for (int t = 0; t <= n; t++) out[t] = 0;
    for (int t = 4; t < n - 3; t++) for (int k = 0; k < 3; k++) {
        const int w = wide[k], a = most(t - w, 0), b = least(t + w, n);
        int before[SP_FEATS] = { 0 }, after[SP_FEATS] = { 0 };
        for (int j = a; j < t; j++) for (int i = 0; i < SP_FEATS; i++) before[i] += f[j * SP_FEATS + i];
        for (int j = t; j < b; j++) for (int i = 0; i < SP_FEATS; i++) after[i] += f[j * SP_FEATS + i];
        float d[2] = { 0 };
        for (int i = 0; i < SP_FEATS; i++) { const float x = (float)after[i] / (float)(b - t) - (float)before[i] / (float)(t - a); d[i >= TONES] += x * x; }
        out[t] += (sqrtf(d[0]) + sqrtf(d[1])) / all * fminf(1, sqrtf((float)least(t - a, b - t) / (float)w)) / 3;
    }
}

static int by_place(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }

/* the edges of the song's parts, in steps; the first is 0. out has room for `steps`. -1: no memory */
static int groups(const uint8_t *f, const float *quick, int n, int *out)
{
    enum { D = SP_FEATS };
    const float same = 0.25f, cost = 9, temper = 8;
    const int fewest = 8;
    sp_mem_t m = { 0 };
    int edges = -1, blocks = 0, k = 0;
    float *v = sp_get(&m, (size_t)(n + 1) * sizeof *v), *jump = sp_get(&m, (size_t)n * sizeof *jump);
    int *b = sp_get(&m, (BLOCKS + 2) * sizeof *b), *now = sp_get(&m, (size_t)n * sizeof *now), *was = sp_get(&m, (size_t)n * sizeof *was);
    if (m.no) goto out;

    /* the moments of greatest change, none within 6 steps of a greater one */
    change(f, n, v);
    b[blocks++] = 0;
    for (int i = 0, end = least(most(3, n / 12), BLOCKS); i < end; i++) {
        int at = 0;
        for (int t = 1; t <= n; t++) if (v[t] > v[at]) at = t;
        if (!(v[at] > 0)) break;
        for (int t = most(0, at - 6); t <= least(n, at + 6); t++) v[t] = 0;
        if (at > 5 && at < n - 5) b[blocks++] = at;
    }
    qsort(b, (size_t)blocks, sizeof *b, by_place);
    b[blocks] = n;

    double sum[D] = { 0 }, sq[D] = { 0 };
    float mean[D], var[D];
    float *c = sp_get(&m, (size_t)blocks * D * sizeof *c), *w = sp_get(&m, (size_t)blocks * sizeof *w);
    float *far = sp_get(&m, (size_t)blocks * (size_t)blocks * sizeof *far);
    int *in = sp_get(&m, (size_t)blocks * sizeof *in);
    if (m.no) goto out;
    double inside[D] = { 0 };
    for (int j = 0; j < blocks; j++) {
        double s[D] = { 0 }, q[D] = { 0 };
        w[j] = (float)(b[j + 1] - b[j]);
        in[j] = j;
        for (int t = b[j]; t < b[j + 1]; t++) for (int i = 0; i < D; i++) { const double x = f[t * D + i]; s[i] += x; q[i] += x * x; }
        for (int i = 0; i < D; i++) { sum[i] += s[i]; sq[i] += q[i]; inside[i] += q[i] - s[i] * s[i] / w[j]; c[j * D + i] = (float)(s[i] / w[j]); }
    }
    for (int i = 0; i < D; i++) {
        mean[i] = (float)(sum[i] / n);
        var[i] = (float)(inside[i] / n + 0.05 * (sq[i] / n - sum[i] / n * (sum[i] / n)) + 1e-3);
    }
    double apart = 0;
    for (int j = 0; j < blocks; j++) for (int i = 0; i < D; i++) {
        float *x = &c[j * D + i];
        *x = (*x - mean[i]) / sqrtf(var[i]);
        apart += (double)*x * *x * w[j] / n;
    }

    /* the two that are nearest become one, while they are nearer than a share of how far apart things are in this song */
    #define FAR(i, j) (d_ * (w[i] * w[j]) / (w[i] + w[j]) / fminf(w[i], w[j]))
    k = blocks;
    for (int i = 0; i < k; i++) for (int j = i + 1; j < k; j++) {
        float d_ = 0;
        for (int x = 0; x < D; x++) { const float y = c[i * D + x] - c[j * D + x]; d_ += y * y; }
        far[i * blocks + j] = FAR(i, j);
    }
    while (k > 1) {
        int p = 0, q = 1;
        for (int i = 0; i < k; i++) for (int j = i + 1; j < k; j++) if (far[i * blocks + j] < far[p * blocks + q]) { p = i; q = j; }
        if (far[p * blocks + q] > same * 2 * apart) break;
        for (int x = 0; x < D; x++) c[p * D + x] = (c[p * D + x] * w[p] + c[q * D + x] * w[q]) / (w[p] + w[q]);
        w[p] += w[q];
        for (int i = 0; i < blocks; i++) in[i] = in[i] == q ? p : in[i] > q ? in[i] - 1 : in[i];
        memmove(c + q * D, c + (q + 1) * D, (size_t)(k - q - 1) * D * sizeof *c);
        memmove(w + q, w + q + 1, (size_t)(k - q - 1) * sizeof *w);
        for (int i = 0; i < k; i++) memmove(&far[i * blocks + q], &far[i * blocks + q + 1], (size_t)(k - q - 1) * sizeof *far);
        memmove(&far[q * blocks], &far[(q + 1) * blocks], (size_t)(k - q - 1) * (size_t)blocks * sizeof *far);
        k--;
        for (int i = 0; i < k; i++) if (i != p) {
            float d_ = 0;
            for (int x = 0; x < D; x++) { const float y = c[i * D + x] - c[p * D + x]; d_ += y * y; }
            far[least(i, p) * blocks + most(i, p)] = FAR(i, p);
        }
    }
    #undef FAR

    /* every moment goes to the group it is like. best: where one comes from who changes over; stay: who doesn't, a bit for each */
    const int bytes = (k + 7) / 8;
    float *fit = sp_get(&m, (size_t)k * sizeof *fit), *one = sp_get(&m, (size_t)k * sizeof *one);
    double *add = sp_get(&m, (size_t)k * D * sizeof *add);
    int *many = sp_get(&m, (size_t)k * sizeof *many), *best = sp_get(&m, (size_t)n * sizeof *best);
    uint8_t *stay = sp_get(&m, (size_t)n * (size_t)bytes);
    if (m.no) goto out;
    for (int j = 0; j < blocks; j++) for (int t = b[j]; t < b[j + 1]; t++) now[t] = in[j];
    for (int t = 0; t < n; t++) jump[t] = fmaxf(cost - 2 * logf(within(quick[t], 0.4f, 4)), 1);
    int g = k;
    for (int round = 0; round < 6; round++) {
        memset(add, 0, (size_t)k * D * sizeof *add);
        memset(many, 0, (size_t)k * sizeof *many);
        for (int t = 0; t < n; t++) { many[now[t]]++; for (int i = 0; i < D; i++) add[now[t] * D + i] += f[t * D + i]; }
        int left = 0;
        for (int j = 0; j < g; j++) if (many[j] >= (round ? fewest : 1)) { for (int i = 0; i < D; i++) c[left * D + i] = (float)(add[j * D + i] / many[j]); left++; }
        if (!left) { for (int i = 0; i < D; i++) c[i] = mean[i]; left = 1; }
        g = left;
        for (int t = 0; t < n; t++) {
            int top = 0;
            for (int j = 1; j < g; j++) if (fit[j] > fit[top]) top = j;
            const float over = fit[top] - jump[t];
            best[t] = top;
            memset(stay + t * bytes, 0, (size_t)bytes);
            for (int j = 0; j < g; j++) {
                float d = 0;
                for (int i = 0; i < D; i++) { const float x = (float)f[t * D + i] - c[j * D + i]; d += x * x / var[i]; }
                d *= -0.5f / temper;
                if (!t) { one[j] = d; continue; }
                if (fit[j] >= over) stay[t * bytes + j / 8] |= (uint8_t)(1 << j % 8);
                one[j] = (fit[j] >= over ? fit[j] : over) + d;
            }
            memcpy(fit, one, (size_t)g * sizeof *fit);
        }
        int at = 0;
        for (int j = 1; j < g; j++) if (fit[j] > fit[at]) at = j;
        memcpy(was, now, (size_t)n * sizeof *was);
        for (int t = n - 1; t >= 0; t--) { now[t] = at; if (t && !(stay[t * bytes + at / 8] >> at % 8 & 1)) at = best[t]; }
        memset(fit, 0, (size_t)k * sizeof *fit);
        if (round && !memcmp(was, now, (size_t)n * sizeof *was)) break;
    }
    edges = 0;
    for (int t = 0; t < n; t++) if (!t || now[t] != now[t - 1]) out[edges++] = t;
out:
    sp_drop(&m);
    return edges;
}

/* the song every 0.12 s: 36 tones, and how loud it is, which prints leave out. That counts as much as 4 tones */
#define COLS 37
#define PART(i) ((i) == TONES ? 4.0f : 1.0f)
#define ALL  40.0f
typedef struct { const uint8_t *step; const float *loud; int n; float var[COLS]; } fine_t;
static void row(const fine_t *z, int t, float out[COLS])
{
    const uint8_t *s = z->step + t * PRINT_STEP;
    for (int i = 0; i < PRINT_STEP; i++) { out[2 * i] = s[i] & 15; out[2 * i + 1] = s[i] >> 4; }
    out[TONES] = z->loud[t];
}
static int some(const fine_t *z, int a, int b, float mean[COLS], float var[COLS])
{
    double s[COLS] = { 0 }, q[COLS] = { 0 };
    float x[COLS];
    a = most(a, 0);
    b = least(b, z->n);
    for (int t = a; t < b; t++) { row(z, t, x); for (int i = 0; i < COLS; i++) { s[i] += x[i]; q[i] += (double)x[i] * x[i]; } }
    const int n = most(b - a, 0);
    for (int i = 0; i < COLS; i++) { mean[i] = n ? (float)(s[i] / n) : 0; var[i] = n ? (float)fmax(q[i] / n - s[i] / n * (s[i] / n), 0) : 0; }
    return n;
}

/* a change that is known to a step: where in the finer prints what was before turns into what comes after. In seconds */
static float exact(const fine_t *z, int step)
{
    const int k = step * TONES_STEP, a = most(0, k - TONES_STEP - 1), b = least(z->n, k + TONES_STEP + 1);
    float l[COLS], r[COLS], vl[COLS], vr[COLS], x[COLS];
    if (some(z, a - 10 * TONES_STEP, a, l, vl) < 3 * TONES_STEP || some(z, b, b + 10 * TONES_STEP, r, vr) < 3 * TONES_STEP) return (float)step * SP_T;
    double s = 0, top = 0;
    int at = 0;
    for (int t = a; t < b; t++) {
        row(z, t, x);
        for (int i = 0; i < TONES; i++)
            s += ((x[i] - r[i]) * (x[i] - r[i]) - (x[i] - l[i]) * (x[i] - l[i])) / (0.5f * (vl[i] + vr[i]) + 0.05f * z->var[i] + 1e-3f);
        if (s > top) { top = s; at = t + 1 - a; }
    }
    return (float)(a + at) * SP_HOP + LOOK;
}

/* how much the sound changes at each moment, within less than a second; out has n + 1 */
static bool jumps(const fine_t *z, float *out)
{
    enum { W = 6 };
    const int n = z->n;
    for (int t = 0; t <= n; t++) out[t] = 1;
    if (n < 2 * W) return true;
    float *copy = malloc((size_t)(n + 1) * sizeof *copy), by[COLS], x[COLS];
    if (!copy) return false;
    for (int i = 0; i < COLS; i++) by[i] = 1 / (sqrtf(z->var[i]) + 0.3f);
    for (int t = W; t <= n - W; t++) {
        float s[COLS] = { 0 }, d = 0;
        for (int k = 0; k < W; k++) {
            row(z, t + k, x);
            for (int i = 0; i < COLS; i++) s[i] += x[i];
            row(z, t - 1 - k, x);
            for (int i = 0; i < COLS; i++) s[i] -= x[i];
        }
        for (int i = 0; i < COLS; i++) d += s[i] * by[i] * s[i] * by[i] * PART(i);
        copy[t - W] = out[t] = sqrtf(d) / W;
    }
    const float usual = median(copy, n - 2 * W + 1) + 1e-6f;
    for (int t = W; t <= n - W; t++) out[t] /= usual;
    free(copy);
    return true;
}

/* For each change where the old part ends and where the new one has begun, the same twice if it is sudden. Until the old one ends each
 * moment costs what it differs from it, from the new one's beginning on what it differs from that, and between them a fixed price: only what is
 * clearly neither is worth it. at: n edges in seconds; out: pairs, in seconds. Returns how many, -1: no memory */
static int spans(const fine_t *z, const float *at, int n, float (*out)[2])
{
    enum { MOST = 37, FAR = 200, ROUNDS = 5, ROOM = 1000 };
    const float theta = 0.8f, share = 0.4f;
    typedef struct { int a, b; } span_t;
    sp_mem_t m = { 0 };
    int count = -1, g = 0;
    int *k = sp_get(&m, (size_t)(n + 2) * sizeof *k);
    span_t *e = sp_get(&m, (size_t)(n + 2) * sizeof *e);
    float *q = sp_get(&m, (size_t)(z->n + 1) * sizeof *q), *cx = sp_get(&m, ROOM * sizeof *cx), *cz = sp_get(&m, ROOM * sizeof *cz);
    if (m.no || !jumps(z, q)) goto out;
    for (int t = 0; t <= z->n; t++) q[t] = 8 * logf(within(q[t], 0.4f, 6));
    k[0] = 0;
    for (int i = 0; i < n; i++) k[i + 1] = least((int)lrintf(at[i] / SP_HOP), z->n);
    k[n + 1] = z->n;
    e[g++] = (span_t){ 0, 0 };
    for (int i = 1; i <= n; ) {                              /* a short piece between two much longer ones is on the way from one to the other */
        const int w = k[i + 1] - k[i];
        if (i < n && (float)w * SP_HOP < 5.2f && (float)least(k[i] - k[i - 1], k[i + 2] - k[i + 1]) >= 1.7f * (float)w) { e[g++] = (span_t){ k[i], k[i + 1] }; i += 2; }
        else { e[g++] = (span_t){ k[i], k[i] }; i++; }
    }
    e[g++] = (span_t){ z->n, z->n };
    count = 0;
    for (int i = 1; i < g - 1; i++) {
        const int k1 = e[i].a, k2 = e[i].b, before = e[i - 1].b, after = e[i + 1].a, lo = most(before, k1 - FAR), hi = least(after, k2 + FAR);
        int a0 = most((before + k1) / 2, k1 - MOST), b0 = least((k2 + after) / 2, k2 + MOST), a = k1, b = k2;
        if (a0 - lo < 8 || hi - b0 < 8) { a0 = most(a0, least(k1, lo + 8)); b0 = least(b0, most(k2, hi - 8)); }
        const int len = b0 - a0;
        if (len < 4 || len >= ROOM) { out[count][0] = (float)k1 * SP_HOP; out[count++][1] = (float)k2 * SP_HOP; continue; }
        for (int round = 0; round < ROUNDS; round++) {
            float l[COLS], r[COLS], vl[COLS], vr[COLS], v[COLS], x[COLS], d = 0, own_l = 0, own_r = 0;
            const int nl = some(z, lo, most(a - 4, lo + 6), l, vl), nr = some(z, least(b + 4, hi - 6), hi, r, vr);
            for (int c = 0; c < COLS; c++) {
                v[c] = (vl[c] * (float)nl + vr[c] * (float)nr) / (float)most(nl + nr, 1) + 0.08f * z->var[c] + 1e-3f;
                d += PART(c) * (l[c] - r[c]) * (l[c] - r[c]) / v[c] / ALL;
                own_l += PART(c) * vl[c] / v[c] / ALL;
                own_r += PART(c) * vr[c] / v[c] / ALL;
            }
            const float th = fminf(theta, share * d);
            cx[0] = cz[0] = 0;
            for (int t = 0; t < len; t++) {
                float fl = 0, fr = 0;
                row(z, a0 + t, x);
                for (int c = 0; c < COLS; c++) { fl += PART(c) * (x[c] - l[c]) * (x[c] - l[c]) / v[c]; fr += PART(c) * (x[c] - r[c]) * (x[c] - r[c]) / v[c]; }
                cx[t + 1] = cx[t] + fl / ALL - own_l;
                cz[t + 1] = cz[t] + fr / ALL - own_r;
            }
            float low = INFINITY, two = INFINITY, one = INFINITY;
            int where = 0, from = 0, to = 0, p = 0;
            for (int t = 0; t <= len; t++) {
                const float u = q[a0 + t], x1 = cx[t] - th * (float)t - u;
                if (x1 <= low) { low = x1; where = t; }
                const float x2 = low + th * (float)t - cz[t] - u + 4 * th, x3 = cx[t] - cz[t] - u;
                if (x2 < two) { two = x2; from = where; to = t; }
                if (x3 < one) { one = x3; p = t; }
            }
            if (!(two < one && (float)(to - from) * SP_HOP <= 6.5f)) from = to = p;
            if (a0 + from == a && a0 + to == b) break;
            a = a0 + from;
            b = a0 + to;
        }
        out[count][0] = (float)a * SP_HOP + LOOK;
        out[count++][1] = (float)((float)(b - a) * SP_HOP >= 0.8f ? b : a) * SP_HOP + LOOK;
    }
out:
    sp_drop(&m);
    return count;
}

/* ---- fades ---- */

/* How loud it is around each moment, in dB: the loudest third of a second within one second to both sides, so that a beat isn't a dip */
static void around(const float *energy, int n, float *out, float *some_)
{
    for (int i = 0; i < n; i++) {
        float x = 0;
        int k = 0;
        for (int j = most(0, i - 1); j <= least(n - 1, i + 1); j++, k++) x += energy[j];
        some_[i] = 10 * log10f(x / (float)k + 1e-9f);
    }
    for (int i = 0; i < n; i++) {
        out[i] = some_[i];
        for (int j = most(0, i - 8); j <= least(n - 1, i + 8); j++) out[i] = fmaxf(out[i], some_[j]);
    }
}

/* From a quiet moment on, in direction d, as long as it gets louder: where it is nearly as loud as it gets. top: how loud that is.
 * It has got as loud as it gets when nothing louder comes for 4 s */
static int climb(const float *v, int n, int from, int d, float *top)
{
    int at = from;
    *top = v[from];
    for (int i = from; i >= 0 && i < n && abs(i - at) < 33; i += d) if (v[i] > *top + 0.5f) { *top = v[i]; at = i; }
    while (at != from && v[at - d] > *top - FADED) at -= d;
    return at;
}

/* What is within a to b is no part of the song */
static int leave_out(songparts_piece_t *p, int n, int room, float a, float b, float shortest)
{
    for (int i = 0; i < n; i++) {
        if (p[i].to <= a || p[i].from >= b) continue;
        const songparts_piece_t l = { p[i].from, a }, r = { b, p[i].to };
        const bool left = l.to - l.from >= shortest, right = r.to - r.from >= shortest;
        if (left && right) {
            if (n >= room) continue;
            memmove(p + i + 1, p + i, (size_t)(n - i) * sizeof *p);
            p[i++] = l;
            p[i] = r;
            n++;
        } else if (left) p[i] = l;
        else if (right) p[i] = r;
        else if (n > 1) { memmove(p + i, p + i + 1, (size_t)(n - i - 1) * sizeof *p); n--; i--; }
    }
    return n;
}

/* The pieces without the fades: at both ends, around silences, and in a dip between two songs. One song that comes in while another goes, with
 * no dip between them, isn't found: tried, and it can't be told from music that changes by and by */
static int fades(const float *energy, int values, songparts_piece_t *p, int n, int room, float shortest)
{
    float *v = malloc((size_t)(values + 1) * sizeof *v), *some_ = malloc((size_t)(values + 1) * sizeof *some_);
    if (!v || !some_) { free(v); free(some_); return -1; }
    around(energy, values, v, some_);
    const float hush = 20 * log10f(SONGPARTS_HUSH);
    for (int i = 0; i < values; ) {                          /* every moment that is the quietest for a while, or the end */
        int a = i, z_ = i;
        float low = v[i], up1 = -99, up2 = -99;
        const bool edge = !i || v[i] < hush;
        if (!edge) {
            bool lowest = true;
            for (int j = most(0, i - 40); lowest && j <= least(values - 1, i + 40); j++) lowest = v[j] > low || (v[j] >= low && j >= i);
            if (!lowest && i != values - 1) { i++; continue; }
        }
        const int far = low < hush ? values : 60;            /* a dip is short, a silence may be long */
        while (z_ + 1 < values && z_ - i < far && (v[z_ + 1] < hush || v[z_ + 1] < low + 3)) z_++;       /* it stays that quiet up to there */
        while (a > 0 && i - a < far && v[a - 1] < low + 3) a--;
        const int left = climb(v, values, a, -1, &up1), right = climb(v, values, z_, 1, &up2);
        const bool at_start = a == 0, at_end = z_ == values - 1, silent = low < hush;
        const bool l = !at_start && up1 - low >= (at_end ? 15 : DEEP) && (at_end || silent || (up2 - low >= DEEP && z_ - a < 60));
        const bool r = !at_end && up2 - low >= (at_start ? 15 : DEEP) && (at_start || silent || (up1 - low >= DEEP && z_ - a < 60));
        if (l && (float)(a - left) * SP_HOP >= 2) n = leave_out(p, n, room, (float)left * SP_HOP, (float)(silent || !r ? a : z_) * SP_HOP + (at_end ? 99 : 0), shortest);
        if (r && (float)(right - z_) * SP_HOP >= 2) n = leave_out(p, n, room, at_start ? 0 : (float)(silent || !l ? z_ : a) * SP_HOP, (float)right * SP_HOP, shortest);
        i = silent ? z_ + 1 : i + 1;
    }
    free(v);
    free(some_);
    return n;
}

int sp_cuts(const uint8_t *fine, const float *energy, int values, const uint8_t *feats, const float *quick, int steps, float secs,
            songparts_piece_t *out, int room)
{
    const float shortest = 2.5f;                             /* seconds of a piece */
    sp_mem_t m = { 0 };
    int n = 0, edges = 0;
    float at = 0;
    if (steps > 40 && room > 1) {
        fine_t z = { .step = fine, .n = values / TONES_STEP * TONES_STEP };
        int *e = sp_get(&m, (size_t)steps * sizeof *e);
        float *loud = sp_get(&m, (size_t)(values + 1) * sizeof *loud), *copy = sp_get(&m, (size_t)(values + 1) * sizeof *copy);
        float *t = sp_get(&m, (size_t)steps * sizeof *t), (*to)[2] = sp_get(&m, (size_t)steps * sizeof *to), mean[COLS];
        if (m.no || (edges = groups(feats, quick, steps, e)) < 0) { sp_drop(&m); return -1; }
        int k = 0;
        for (int i = 1; i < edges; i++) if (e[i] >= 6 && e[i] <= steps - 6) e[k++] = e[i];
        while (k > 1) {                                      /* none nearer than 3 s to the next: the more sudden one stays */
            int i = 0;
            for (int j = 1; j < k - 1; j++) if (e[j + 1] - e[j] < e[i + 1] - e[i]) i = j;
            if (e[i + 1] - e[i] >= 7) break;
            if (!(quick[e[i]] < quick[e[i + 1]])) i++;
            memmove(e + i, e + i + 1, (size_t)(k - i - 1) * sizeof *e);
            k--;
        }
        if (k) {
            /* how loud, against what is usual in the song; as wide as the tones are */
            double s = 0, q = 0;
            for (int i = 0; i < z.n; i++) for (int j = 0; j < PRINT_STEP; j++) {
                const int x = fine[i * PRINT_STEP + j] & 15, y = fine[i * PRINT_STEP + j] >> 4;
                s += x + y;
                q += x * x + y * y;
            }
            const double c = (double)z.n * TONES;
            const float wide = (float)sqrt(fmax(q / c - s / c * (s / c), 0));
            for (int i = 0; i < z.n; i++) {
                float x = 0;
                for (int j = 0; j < TONES_STEP && i + j < values; j++) x += energy[i + j] / TONES_STEP;
                copy[i] = loud[i] = 10 * log10f(x + 1e-7f);
            }
            const float usual = median(copy, z.n);
            for (int i = 0; i < z.n; i++) loud[i] = within((loud[i] - usual) / 6, -6, 3) * wide;
            z.loud = loud;
            some(&z, 0, z.n, mean, z.var);
            for (int i = 0; i < k; i++) t[i] = exact(&z, e[i]);
            if ((k = spans(&z, t, k, to)) < 0) { sp_drop(&m); return -1; }
            for (int i = 0; i < k && n < room - 1; i++) {
                float a = to[i][0], b = to[i][1];
                if (a - at < shortest) a = b;                /* too little would be left of the part before it */
                if (a - at < shortest || secs - b < shortest) continue;
                out[n++] = (songparts_piece_t){ at, a };
                at = b;
            }
        }
    }
    if (n < room) out[n++] = (songparts_piece_t){ at, secs };
    if (steps > 40) n = fades(energy, values, out, n, room, shortest);
    sp_drop(&m);
    return n;
}
