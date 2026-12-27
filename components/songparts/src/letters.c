/* Which parts of a song are the same sound again. Every piece is compared with every other one, wherever they are: what counts as alike goes by
 * the song, since in some songs everything is. Then a part's letter only changes where that is worth it: easily where the sound changes suddenly. */
#include "inside.h"

#define GAP   30.0f                                          /* so much silence, */
#define ALONE 20.0f                                          /* and so much sound on both sides of it, make two songs of one file */

typedef struct { float from, to, secs, cost; bool seen; } bit_t;                /* a piece; long ones are cut at each listen as well */
typedef struct { float from, to; } hush_t;

static float dot(const float *a, const float *b, int n) { double s = 0; for (int i = 0; i < n; i++) s += (double)a[i] * b[i]; return (float)s; }
static void  unit(float *a, int n) { const float l = fmaxf(sqrtf(dot(a, a, n)), 1e-9f); for (int i = 0; i < n; i++) a[i] /= l; }
static void  add(float *to, const float *a, float w, int n) { for (int i = 0; i < n; i++) to[i] += a[i] * w; }

/* how alike the song's pieces are on average */
static float usual(const float *like, const bit_t *b, int n)
{
    double s = 0, w = 0;
    for (int i = 0; i < n; i++) for (int j = 0; j < i; j++) { const double x = (double)b[i].secs * b[j].secs; s += x * like[i * n + j]; w += x; }
    return (float)(s / fmax(w, 1e-9));
}

/* the kind of each piece. like: n x n. False: no memory */
static bool kinds(const float *p, const float *like, const bit_t *b, int n, int dim, float same, int *kind)
{
    const float shortest = 8;                                /* seconds of a kind, all in all */
    sp_mem_t m = { 0 };
    bool ok = false;
    double *s = sp_get(&m, (size_t)n * (size_t)n * sizeof *s), *w = sp_get(&m, (size_t)n * sizeof *w), total = 0;
    int *in = sp_get(&m, (size_t)n * sizeof *in), k = 0;
    bool *on = sp_get(&m, (size_t)n);
    if (m.no) goto out;
    for (int i = 0; i < n; i++) {
        total += w[i] = b[i].secs;
        in[i] = i;
        on[i] = true;
        for (int j = 0; j < n; j++) s[i * n + j] = (double)like[i * n + j] * b[i].secs * b[j].secs;
    }
    for (;;) {                                               /* the two that are most alike become one */
        int x = -1, y = -1;
        double top = same;
        for (int i = 0; i < n; i++) if (on[i]) for (int j = i + 1; j < n; j++) if (on[j]) {
            const double a = s[i * n + j] / (w[i] * w[j]);
            if (a > top || (x < 0 && a >= top)) { top = a; x = i; y = j; }
        }
        if (x < 0) break;
        for (int i = 0; i < n; i++) s[x * n + i] += s[y * n + i];
        for (int i = 0; i < n; i++) s[i * n + x] += s[i * n + y];
        w[x] += w[y];
        on[y] = false;
        for (int i = 0; i < n; i++) if (in[i] == y) in[i] = x;
    }
    for (int i = 0; i < n; i++) if (on[i]) { for (int j = 0; j < n; j++) if (in[j] == i) kind[j] = k; k++; }

    const int bytes = (k + 7) / 8;
    float *c = sp_get(&m, (size_t)k * (size_t)dim * sizeof *c), *next = sp_get(&m, (size_t)k * (size_t)dim * sizeof *next);
    float *fit = sp_get(&m, (size_t)k * sizeof *fit), *secs = sp_get(&m, (size_t)k * sizeof *secs);
    int *best = sp_get(&m, (size_t)n * sizeof *best);
    uint8_t *stay = sp_get(&m, (size_t)n * (size_t)bytes);
    if (m.no) goto out;
    for (int i = 0; i < n; i++) add(c + kind[i] * dim, p + i * dim, b[i].secs, dim);
    for (int j = 0; j < k; j++) unit(c + j * dim, dim);
    for (int round = 0; round < 8; round++) {
        for (int i = 0; i < n; i++) {
            int top = 0;
            for (int j = 1; j < k; j++) if (fit[j] > fit[top]) top = j;
            const float over = fit[top] - b[i].cost;
            best[i] = top;
            memset(stay + i * bytes, 0, (size_t)bytes);
            for (int j = 0; j < k; j++) {
                const float f = dot(p + i * dim, c + j * dim, dim) * b[i].secs;
                if (!i) { fit[j] = f; continue; }
                if (fit[j] >= over) stay[i * bytes + j / 8] |= (uint8_t)(1 << j % 8); else fit[j] = over;
                fit[j] += f;
            }
        }
        int at = 0;
        for (int j = 1; j < k; j++) if (fit[j] > fit[at]) at = j;
        for (int i = n - 1; i >= 0; i--) { kind[i] = at; if (i && !(stay[i * bytes + at / 8] >> at % 8 & 1)) at = best[i]; }
        memset(secs, 0, (size_t)k * sizeof *secs);
        for (int i = 0; i < n; i++) secs[kind[i]] += b[i].secs;
        const float need = fminf(shortest, (float)total / 2);
        int longest = 0, drop = -1;
        for (int j = 1; j < k; j++) if (secs[j] > secs[longest]) longest = j;
        for (int j = 0; j < k; j++) if (secs[j] < need && j != longest) if (drop < 0 || secs[j] < secs[drop]) drop = j;
        if (drop >= 0) {                                     /* the shortest kind goes, and its pieces find another */
            memmove(c + drop * dim, c + (drop + 1) * dim, (size_t)(k - drop - 1) * (size_t)dim * sizeof *c);
            k--;
            continue;
        }
        memset(next, 0, (size_t)k * (size_t)dim * sizeof *next);
        for (int i = 0; i < n; i++) add(next + kind[i] * dim, p + i * dim, b[i].secs, dim);
        bool settled = true;
        for (int j = 0; j < k; j++) unit(next + j * dim, dim);
        for (int i = 0; settled && i < k * dim; i++) settled = fabsf(next[i] - c[i]) <= 1e-4f;
        if (settled) break;
        memcpy(c, next, (size_t)k * (size_t)dim * sizeof *c);
    }
    ok = true;
out:
    sp_drop(&m);
    return ok;
}

/* how much more alike than usual a part has to be to one before it, by its length, to be the same and not a changed one: nine in ten halves of
 * an unbroken part are. Short ones differ more anyway */
static float enough(float secs)
{
    static const float x[4] = { 5, 12, 24, 45 }, y[4] = { -0.1f, 0.32f, 0.52f, 0.67f };
    if (secs <= x[0]) return y[0];
    for (int i = 1; i < 4; i++) if (secs < x[i]) return y[i - 1] + (y[i] - y[i - 1]) * (secs - x[i - 1]) / (x[i] - x[i - 1]);
    return y[3];
}

typedef struct { int first, end; } run_t;

/* Where exactly each part begins, in seconds: by what the two on both sides of it sound like in the whole song. Only those the prints didn't
 * see are moved, by 5 s at most. False: no memory */
static bool place(const sp_song_t *s, const bit_t *b, songparts_part_t *part, const run_t *run, int n)
{
    enum { D = SP_FEATS, REACH = 10 };
    const int all = s->steps;
    if (n < 2 || all < 4) return true;
    sp_mem_t m = { 0 };
    bool ok = false;
    int *e = sp_get(&m, (size_t)(n + 1) * sizeof *e), *many = sp_get(&m, (size_t)n * sizeof *many);
    float *mean = sp_get(&m, (size_t)n * D * sizeof *mean);
    if (m.no) goto out;
    ok = true;
    for (int i = 0; i < n; i++) { const int t = (int)lrintf(part[i].from / SP_T); e[i] = t < all ? t : all - 1; }
    e[n] = all;
    for (int i = 0; i < n; i++) if (e[i + 1] - e[i] < 4) goto out;
    double sum[D] = { 0 }, sq[D] = { 0 }, inside[D] = { 0 };
    float var[D];
    int count = 0;
    for (int t = 0; t < all; t++) for (int i = 0; i < D; i++) { const double x = s->feats[t * D + i]; sum[i] += x; sq[i] += x * x; }
    for (int k = 0; k < n; k++) {
        const int off = (e[k + 1] - e[k]) / 4 < 6 ? (e[k + 1] - e[k]) / 4 : 6, a = e[k] + off, z = e[k + 1] - off > a ? e[k + 1] - off : a + 1;
        double x[D] = { 0 }, q[D] = { 0 };
        many[k] = z - a;
        count += z - a;
        for (int t = a; t < z; t++) for (int i = 0; i < D; i++) { const double y = s->feats[t * D + i]; x[i] += y; q[i] += y * y; }
        for (int i = 0; i < D; i++) { mean[k * D + i] = (float)(x[i] / (z - a)); inside[i] += q[i] - x[i] * x[i] / (z - a); }
    }
    for (int i = 0; i < D; i++) var[i] = (float)(inside[i] / count + 0.05 * (sq[i] / all - sum[i] / all * (sum[i] / all)) + 1e-3);
    for (int k = 1; k < n; k++) {
        if (b[run[k].first].seen) continue;
        const int a = e[k] - REACH > (e[k - 1] + e[k]) / 2 + 1 ? e[k] - REACH : (e[k - 1] + e[k]) / 2 + 1;
        const int z = e[k] + REACH < (e[k] + e[k + 1]) / 2 - 1 ? e[k] + REACH : (e[k] + e[k + 1]) / 2 - 1;
        if (z <= a) continue;
        float two[2][D];                                     /* half what this part is like, half what all of its kind are */
        for (int side = 0; side < 2; side++) {
            const int own = k - 1 + side;
            double x[D] = { 0 }, w = 0;
            for (int j = 0; j < n; j++) if (part[j].letter == part[own].letter && part[j].form == part[own].form) { w += many[j]; for (int i = 0; i < D; i++) x[i] += (double)mean[j * D + i] * many[j]; }
            for (int i = 0; i < D; i++) two[side][i] = 0.5f * mean[own * D + i] + 0.5f * (float)(x[i] / w);
        }
        double g = 0, top = -INFINITY;
        int at = a;
        for (int t = a; t <= z; t++) {
            const double x = g + 3 * log(fmax(s->quick[t], 0.3));
            if (x > top) { top = x; at = t; }
            if (t < z) for (int i = 0; i < D; i++) {
                const float y = s->feats[t * D + i], r = y - two[1][i], l = y - two[0][i];
                g += (r * r - l * l) / var[i] / 8;
            }
        }
        if (at != e[k]) part[k].from = (float)at * SP_T;
    }
out:
    sp_drop(&m);
    return ok;
}

/* The parts of one song: its pieces b, and p, the sound of each. Returns how many, -1: no memory */
static int one(const sp_song_t *s, bit_t *b, const float *p, int n, int song, songparts_part_t *out, int *in)
{
    sp_mem_t m = { 0 };
    int parts = -1;
    float *like = sp_get(&m, (size_t)n * (size_t)n * sizeof *like), *v = sp_get(&m, (size_t)n * (size_t)s->dim * sizeof *v), *secs = sp_get(&m, (size_t)n * sizeof *secs);
    int *kind = sp_get(&m, (size_t)n * sizeof *kind), *order = sp_get(&m, (size_t)n * sizeof *order), *base = sp_get(&m, (size_t)n * sizeof *base);
    run_t *run = sp_get(&m, (size_t)n * sizeof *run);
    if (m.no) goto out;
    for (int i = 0; i < n; i++) for (int j = 0; j <= i; j++) like[i * n + j] = like[j * n + i] = dot(p + i * s->dim, p + j * s->dim, s->dim);
    const float common = usual(like, b, n), same = fmaxf(0.5f, common + 0.15f * (1 - common));
    for (int i = 0; i < n; i++) {
        const int at = (int)lrintf(b[i].from / SP_T);
        float how = 0;
        for (int t = at - 3 > 0 ? at - 3 : 0; t <= at + 3 && t <= s->steps; t++) how = fmaxf(how, s->quick[t]);
        b[i].cost = expf(fminf(fmaxf((1.35f - how) * 4, -0.3f), 1.8f));      /* a sudden change easily begins a part, a slow one only with much to say for it */
    }
    if (!kinds(p, like, b, n, s->dim, same, kind)) goto out;
    int known = 0, runs = 0;
    for (int i = 0; i < n; i++) order[i] = -1;
    for (int i = 0; i < n; i++) {
        if (order[kind[i]] < 0) order[kind[i]] = known++;
        if (!i || kind[i] != kind[i - 1]) run[runs++].first = i;
        run[runs - 1].end = i + 1;
    }
    /* v, secs: of each part that was the first of its form; base: which letter it is */
    int firsts = 0;
    for (int r = 0; r < runs; r++) {
        const int letter = order[kind[run[r].first]];
        float *mine = v + firsts * s->dim;
        memset(mine, 0, (size_t)s->dim * sizeof *mine);
        float long_ = 0;
        for (int i = run[r].first; i < run[r].end; i++) { add(mine, p + i * s->dim, b[i].secs, s->dim); long_ += b[i].secs; }
        unit(mine, s->dim);
        int forms = 0, form = -1;
        float top = 0;
        for (int f = 0; f < firsts; f++) if (base[f] == letter) {
            const float fit = (dot(mine, v + f * s->dim, s->dim) - common) / fmaxf(1 - common, 1e-6f) - enough(fminf(long_, secs[f]));
            if (fit >= 0 && (form < 0 || fit > top)) { form = forms; top = fit; }
            forms++;
        }
        if (form < 0) { form = forms; base[firsts] = letter; secs[firsts++] = long_; }
        out[r] = (songparts_part_t){ .from = b[run[r].first].from, .letter = letter, .form = form, .song = song };
        for (int i = run[r].first; i < run[r].end; i++) in[i] = r;
    }
    if (!place(s, b, out, run, runs)) goto out;
    for (int r = 0; r < runs; r++) {                         /* it ends where the next one begins, or before that with the last sound that was its own */
        const int z = run[r].end;
        out[r].to = z == n || b[z - 1].to < b[z].from - 0.01f ? b[z - 1].to : out[r + 1].from;
    }
    parts = runs;
out:
    sp_drop(&m);
    return parts;
}

int sp_letters(const sp_song_t *s, songparts_part_t **parts, int *of, float *w)
{
    sp_mem_t m = { 0 };
    const int n = s->listens, dim = s->dim;
    const songparts_listen_t *l = s->listen;
    int total = -1, bits = 0, hushes = 0, songs = 0, done = 0;
    bool any = false;
    bit_t *b = sp_get(&m, (size_t)(n + 1) * sizeof *b), *b1 = sp_get(&m, (size_t)(n + 1) * sizeof *b1);
    int *in = sp_get(&m, (size_t)(n + 1) * sizeof *in), *in1 = sp_get(&m, (size_t)(n + 1) * sizeof *in1), *got = sp_get(&m, (size_t)(n + 1) * sizeof *got);
    hush_t *hush = sp_get(&m, (size_t)(n + 1) * sizeof *hush), *song = sp_get(&m, (size_t)(n + 2) * sizeof *song);
    float *p = sp_get(&m, (size_t)(n + 1) * (size_t)dim * sizeof *p), *x = sp_get(&m, (size_t)dim * sizeof *x);
    songparts_part_t *out = calloc((size_t)n + 1, sizeof *out);
    if (m.no || !out) goto out;

    /* Long pieces, in which the prints saw no change, are cut at every listen as well, where two of them meet: the model may hear one, and an
     * average of all would hide it */
    for (int i = 0; i < n; ) {
        int end = i;
        const songparts_piece_t q = s->piece[l[i].piece];
        while (end < n && l[end].piece == l[i].piece) end++;
        if (q.to - q.from >= 15 && end - i > 1) for (int j = i; j < end; j++) {
            #define MID(j) (l[j].from + l[j].secs / 2)
            b[bits].from = j == i ? q.from : (MID(j - 1) + MID(j)) / 2;
            b[bits].to = j == end - 1 ? q.to : (MID(j) + MID(j + 1)) / 2;
            b[bits].seen = j == i;
            in[j] = bits++;
        } else {
            b[bits] = (bit_t){ .from = q.from, .to = q.to, .seen = true };
            for (int j = i; j < end; j++) in[j] = bits;
            bits++;
        }
        i = end;
    }

    /* Silence is no part of a song, and what comes after a long one is a song of its own, a hidden track */
    bool was = false;
    for (int j = 0; j < n; j++) {
        if (l[j].loud >= SONGPARTS_HUSH) { was = false; any = true; continue; }
        if (was) hush[hushes - 1].to = fmaxf(hush[hushes - 1].to, l[j].from + l[j].secs);
        else hush[hushes++] = (hush_t){ l[j].from, l[j].from + l[j].secs };
        was = true;
    }
    float at = 0;
    const float end = n ? s->piece[s->pieces - 1].to : 0;
    if (any) for (int h = 0; h < hushes; h++) {
        float before = 0, after = 0;
        if (hush[h].to - hush[h].from < GAP) continue;
        for (int j = 0; j < n; j++) if (l[j].loud >= SONGPARTS_HUSH) {
            if (l[j].from >= at - 0.01f && l[j].from < hush[h].from) before += l[j].secs;
            if (l[j].from >= hush[h].to - 0.01f) after += l[j].secs;
        }
        if (before >= ALONE && after >= ALONE) { song[songs++] = (hush_t){ at, hush[h].from }; at = hush[h].to; }
    }
    song[songs++] = (hush_t){ at, end + 1 };

    for (int j = 0; j < n; j++) { of[j] = -1; w[j] = 0; }
    for (int k = 0; k < songs; k++) {
        int count = 0, last = -1;
        #define COUNTS(j) ((!hushes || !any || l[j].loud >= SONGPARTS_HUSH) && l[j].from >= song[k].from - 0.01f && l[j].from < song[k].to)
        for (int j = 0; j < n; j++) if (COUNTS(j)) {
            if (in[j] != last) {
                last = in[j];
                b1[count] = b[last];
                memset(p + count * dim, 0, (size_t)dim * sizeof *p);
                if (hushes && any) {
                    float lo = l[j].from, hi = l[j].from;    /* the piece begins after the silence before it and ends where the next one starts */
                    for (int i = j; i < n && in[i] == last; i++) if (COUNTS(i)) hi = l[i].from;
                    for (int h = 0; h < hushes; h++) {
                        if (hush[h].to <= lo + 0.01f && hush[h].to >= b1[count].from) { b1[count].from = hush[h].to; b1[count].seen = true; }
                        if (hush[h].from >= hi + 0.01f) b1[count].to = fminf(b1[count].to, hush[h].from);
                    }
                }
                b1[count].secs = fmaxf(b1[count].to - b1[count].from, 0.1f);
                count++;
            }
            w[j] = (l[j].loud > SONGPARTS_HUSH ? l[j].secs : 0) + 1e-4f;
            in1[j] = count - 1;
            for (int i = 0; i < dim; i++) x[i] = s->vec[j * dim + i] - (s->mean ? s->mean[i] : 0);
            unit(x, dim);
            add(p + (count - 1) * dim, x, w[j], dim);
        }
        if (!count) continue;
        for (int i = 0; i < count; i++) unit(p + i * dim, dim);
        const int r = one(s, b1, p, count, k, out + done, got);
        if (r < 0) goto out;
        /* a listen counts by the seconds of its piece: that is how the letters were found, too */
        for (int i = 0; i < count; i++) {
            float all = 0;
            for (int j = 0; j < n; j++) if (COUNTS(j) && in1[j] == i) all += w[j];
            for (int j = 0; j < n; j++) if (COUNTS(j) && in1[j] == i) { of[j] = done + got[i]; w[j] *= b1[i].secs / fmaxf(all, 1e-9f); }
        }
        done += r;
    }
    total = done;
out:
    sp_drop(&m);
    if (total >= 0) *parts = out; else free(out);
    return total;
}
