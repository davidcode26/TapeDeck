/* The model on the processor: songparts/net.h. A stretch of 10 s is 64 x 64 places of 4 x 4 numbers each. In each block every place looks at the 63 others
 * in its window of 8 x 8, and then thinks for itself; every other block the windows stand half a window further. Between the stages four places become one */
#define _GNU_SOURCE
#include "songparts/net.h"

#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#define DIM    512
#define KEPT   256                                           /* of a record */
#define WIN    8
#define PLACES (WIN * WIN)                                   /* of a window. So many are worked on at once everywhere */
#define HEAD   32                                            /* numbers that one head looks at */
#define WIDE   16                                            /* results at once: four registers of an ARM */
#define ROWS_FEW 8                                           /* not worth turning them for the matrix unit */
#define MOST   4096                                          /* numbers of a place, at most: inside the last blocks */

typedef float  wide_t __attribute__((vector_size(WIDE * 4)));
typedef float  wide_any_t __attribute__((vector_size(WIDE * 4), aligned(4)));
typedef int    wide_int_t __attribute__((vector_size(WIDE * 4)));
typedef int8_t wide_byte_t __attribute__((vector_size(WIDE), aligned(1)));

typedef struct { const float *scale; const int8_t *w; int out, in; } weight_t;      /* w: WIDE rows at a time, column by column */
typedef struct { const float *by, *plus; } norm_t;
typedef struct { weight_t w; const float *plus; } linear_t;
typedef struct { norm_t before, after; linear_t q, k, v, o, up, down; const float *near; } block_t;
typedef struct {
    void          *map;
    size_t         mapped;
    const float   *mean, *by, *patch, *patch_plus;
    weight_t       stretch, join[3];
    norm_t         patch_norm, join_norm[3], last;
    block_t        block[18];
    linear_t       out[2];
    float         *ear;                                      /* DIM, and KEPT * DIM behind them */
    songparts_model_t m;
} net_t;
static const int BLOCKS[4] = { 2, 2, 12, 2 };

/* ---- numbers ---- */
static wide_t all(float x) { return (wide_t){ 0 } + x; }
static wide_t pick(wide_int_t is, wide_t a, wide_t b) { return (wide_t)((is & (wide_int_t)a) | (~is & (wide_int_t)b)); }
static wide_t wide_exp(wide_t x)
{
    x = pick(x < -87.f, all(-87), pick(x > 88.f, all(88), x));
    const wide_int_t n = __builtin_convertvector(x * 1.44269504f + pick(x < 0.f, all(-.5f), all(.5f)), wide_int_t);
    const wide_t k = __builtin_convertvector(n, wide_t), r = x - k * .693359375f + k * 2.12194440e-4f;
    const wide_t p = ((((((1.9875691500e-4f * r + 1.3981999507e-3f) * r + 8.3334519073e-3f) * r + 4.1665795894e-2f) * r + 1.6666665459e-1f) * r + 5.0000001201e-1f) * r * r + r) + 1.f;
    return p * (wide_t)((n + 127) << 23);
}
/* x if it is much over 0, 0 if it is much under it: x times how much of a normal distribution is below it (Abramowitz and Stegun 7.1.28) */
static wide_t gelu(wide_t x)
{
    const wide_t a = pick(x < 0.f, -x, x) * .70710678f;
    wide_t d = 1.f + a * (.0705230784f + a * (.0422820123f + a * (.0092705272f + a * (.0001520143f + a * (.0002765672f + a * .0000430638f)))));
    d *= d; d *= d; d *= d; d *= d;
    const wide_t half = .5f / d;                             /* above |x| */
    return x * pick(x < 0.f, half, 1.f - half);
}

/* y = x w for WIDE columns of y: x has n rows, step apart, with `in` numbers each, and w the numbers for the WIDE columns one row after another */
static void times(const float *x, int step, int n, const float *w, int in, wide_t *y)
{
    int r = 0;
    for (; r + 4 <= n; r += 4, x += 4 * step) {
        wide_t a = { 0 }, b = { 0 }, c = { 0 }, d = { 0 };
        const float *p = w;
        for (int i = 0; i < in; i++, p += WIDE) {
            const wide_t k = *(const wide_any_t *)p;
            a += k * x[i]; b += k * x[step + i]; c += k * x[2 * step + i]; d += k * x[3 * step + i];
        }
        y[r] = a; y[r + 1] = b; y[r + 2] = c; y[r + 3] = d;
    }
    for (; r < n; r++, x += step) {
        wide_t a = { 0 };
        for (int i = 0; i < in; i++) a += *(const wide_any_t *)(w + i * WIDE) * x[i];
        y[r] = a;
    }
}
/* The same with 16-bit numbers, as Core ML has them: twice as many at once, on every ARM since about 2018. They lose what is small beside a large sum, so a
 * sum is kept in 32 bits and only GROUP products at a time are added up in 16. The weights are taken as 128ths, which keeps those sums far below 65504 */
#if defined(__aarch64__)
#include <arm_neon.h>
#define HALF __attribute__((target("arch=armv8.2-a+fp16")))
#define ROWS  8
#define GROUP 128
#if defined(__APPLE__)
static bool has_half(void) { return true; }
#else
#include <sys/auxv.h>
static bool has_half(void) { return getauxval(AT_HWCAP) & (1UL << 10); }       /* HWCAP_ASIMDHP */
#endif
#define PART  (4 * GROUP)                                    /* so many weights of each column are unpacked at a time: 16 KB, they stay close by */
/* y += x w / 128. x: ROWS rows of it, interleaved; y: ROWS x WIDE */
HALF static void times_half(const float16_t *x, const float16_t *w, int in, float *y)
{
    for (int from = 0; from < in; from += GROUP) {
        const int to = from + GROUP < in ? from + GROUP : in;
        float16x8_t a0 = vdupq_n_f16(0), a1 = a0, b0 = a0, b1 = a0, c0 = a0, c1 = a0, d0 = a0, d1 = a0, e0 = a0, e1 = a0, f0 = a0, f1 = a0, g0 = a0, g1 = a0, h0 = a0, h1 = a0;
        for (int i = from; i < to; i++) {
            const float16x8_t p = vld1q_f16(w + i * WIDE), q = vld1q_f16(w + i * WIDE + 8), v = vld1q_f16(x + i * ROWS);
            #define ROW(r, n) r##0 = vfmaq_laneq_f16(r##0, p, v, n); r##1 = vfmaq_laneq_f16(r##1, q, v, n);
            ROW(a, 0) ROW(b, 1) ROW(c, 2) ROW(d, 3) ROW(e, 4) ROW(f, 5) ROW(g, 6) ROW(h, 7)
            #undef ROW
        }
        const float16x8_t all_of[ROWS * 2] = { a0, a1, b0, b1, c0, c1, d0, d1, e0, e1, f0, f1, g0, g1, h0, h1 };
        for (int k = 0; k < ROWS * 2; k++) {
            float *o = y + k * 8;
            vst1q_f32(o, vaddq_f32(vld1q_f32(o), vcvt_f32_f16(vget_low_f16(all_of[k]))));
            vst1q_f32(o + 4, vaddq_f32(vld1q_f32(o + 4), vcvt_high_f32_f16(all_of[k])));
        }
    }
}
HALF static void linear_half(const weight_t *w, const float *plus, const float *x, int step, int n, float *y, int step_y, float *room)
{
    float16_t *rows = (float16_t *)room, near[PART * WIDE];  /* x, ROWS rows at a time; those that are missing are 0 */
    const int in = w->in;
    for (int r = 0; r < n; r += ROWS) for (int k = 0; k < ROWS; k++) {
        float16_t *o = rows + r * in + k;
        if (r + k < n) for (int i = 0; i < in; i++) o[i * ROWS] = (float16_t)x[(r + k) * step + i];
        else for (int i = 0; i < in; i++) o[i * ROWS] = 0;
    }
    for (int o = 0; o < w->out; o += WIDE) {
        const int8_t *b = w->w + (size_t)o * (size_t)in;
        float part[(PLACES + ROWS) * WIDE];
        memset(part, 0, sizeof part);
        for (int from = 0; from < in; from += PART) {
            const int c = in - from < PART ? in - from : PART;
            for (int i = 0; i < c; i++) {
                const int8x16_t v = vld1q_s8(b + (from + i) * WIDE);
                vst1q_f16(near + i * WIDE, vcvtq_n_f16_s16(vmovl_s8(vget_low_s8(v)), 7));
                vst1q_f16(near + i * WIDE + 8, vcvtq_n_f16_s16(vmovl_high_s8(v), 7));
            }
            for (int r = 0; r < n; r += ROWS) times_half(rows + r * in + from * ROWS, near, c, part + r * WIDE);
        }
        const int c = w->out - o < WIDE ? w->out - o : WIDE;
        for (int r = 0; r < n; r++) for (int i = 0; i < c; i++) y[r * step_y + o + i] = part[r * WIDE + i] * 128 * w->scale[o + i] + (plus ? plus[o + i] : 0);
    }
}
#else
static bool has_half(void) { return false; }
#define linear_half(...) (void)0
#endif
/* The matrix unit of newer ARM processors (SME2): it adds the product of every one of 16 numbers with every one of 16 others to a tile at once, and has four
 * tiles. So 64 places and WIDE columns fit, and all of it is in 32 bits. The cores share one such unit, or a
 * few: whoever finds it taken calculates on its own core meanwhile. A Pixel 11 needs 108 ms for each stretch if four or six wait for the unit */
#if defined(__aarch64__) && defined(__clang__) && __clang_major__ >= 18 && !defined(SONGPARTS_NO_SME)
#include <arm_sme.h>
#if defined(__APPLE__) || __clang_major__ >= 20
#define WITH "sme2"
#define SVE  0                                               /* an Apple processor has SME2, but none of SVE outside of it */
#else
#define WITH "sve,sme2"                                      /* older ones want SVE named, and then begin with an instruction of it */
#define SVE  (1UL << 22)                                     /* HWCAP_SVE */
#endif
#if defined(__APPLE__)
#include <sys/sysctl.h>
static bool sme_there(void) { int is = 0; size_t n = sizeof is; return !sysctlbyname("hw.optional.arm.FEAT_SME2", &is, &n, NULL, 0) && is; }
#else
static bool sme_there(void) { return getauxval(AT_HWCAP2) >> 37 & 1 && (getauxval(AT_HWCAP) & SVE) == SVE; }      /* HWCAP2_SME2 */
#endif
#define TILES __arm_locally_streaming __arm_new("za") __attribute__((target(WITH), noinline))
__attribute__((target(WITH), noinline)) static bool sme_fits(void) { return svcntsw() == WIDE; }      /* its registers may have another size */
static bool s_sme;
static void find_sme(void) { s_sme = sme_there() && sme_fits(); }
#ifdef SONGPARTS_WAYS                                        /* for measuring: as if there were none */
bool songparts_net_plain;
static bool has_sme(void) { return s_sme && !songparts_net_plain; }
#else
static bool has_sme(void) { return s_sme; }
#endif
/* x: n rows, step apart, of `in` numbers. t: number by number, PLACES rows each; rows that are missing are 0 */
TILES static void turn_sme(const float *x, int step, int n, int in, float *t)
{
    const svbool_t on = svptrue_b32();
    for (int r = 0; r < PLACES; r += WIDE) for (int i = 0; i < in; i += WIDE) {
        const svbool_t some = svwhilelt_b32_s32(i, in);
        svzero_za();
        for (int k = 0; k < WIDE && r + k < n; k++) svld1_hor_za32(0, (uint32_t)k, some, x + (size_t)(r + k) * (size_t)step + i);
        for (int k = 0; k < WIDE && i + k < in; k++) svst1_ver_za32(0, (uint32_t)k, on, t + (size_t)(i + k) * PLACES + r);
    }
}
/* y = x w, for all PLACES rows and WIDE columns, times `by` and with `plus` if they are there. Only n rows and c columns of it are written */
#define ADD_SME(I, B) do { \
        const svfloat32x4_t a = svld1_x4(four, t + (size_t)(I) * PLACES); \
        const svfloat32_t b = B; \
        svmopa_za32_m(0, on, on, svget4(a, 0), b); svmopa_za32_m(1, on, on, svget4(a, 1), b); \
        svmopa_za32_m(2, on, on, svget4(a, 2), b); svmopa_za32_m(3, on, on, svget4(a, 3), b); \
    } while (0)
TILES static void times_bytes_sme(const float *t, const int8_t *w, int in, const float *by, const float *plus, float *y, int step_y, int n, int c)
{
    const svbool_t on = svptrue_b32(), some = svwhilelt_b32_s32(0, c);
    const svcount_t four = svptrue_c32();
    svzero_za();
    int i = 0;
    for (; i + 4 <= in; i += 4) {                            /* four rows of weights are unpacked at once */
        const svfloat32x4_t b4 = svcvt_f32_s32_x4(svunpk_s32_s16_x4(svunpk_s16_s8_x2(svld1_s8(svptrue_b8(), w + (size_t)i * WIDE))));
        ADD_SME(i, svget4(b4, 0)); ADD_SME(i + 1, svget4(b4, 1)); ADD_SME(i + 2, svget4(b4, 2)); ADD_SME(i + 3, svget4(b4, 3));
    }
    for (; i < in; i++) ADD_SME(i, svcvt_f32_x(on, svld1sb_s32(on, w + (size_t)i * WIDE)));
    const svfloat32_t f = svld1(some, by), p = plus ? svld1(some, plus) : svdup_f32(0);
    for (int r = 0; r < n; r++) {
        const uint32_t k = (uint32_t)r % WIDE;
        const svfloat32_t none = svundef_f32();
        svfloat32_t v;
        switch (r / WIDE) { case 0: v = svread_hor_za32_m(none, on, 0, k); break; case 1: v = svread_hor_za32_m(none, on, 1, k); break; case 2: v = svread_hor_za32_m(none, on, 2, k); break; default: v = svread_hor_za32_m(none, on, 3, k); }
        svst1(some, y + (size_t)r * (size_t)step_y, svmla_x(on, p, v, f));
    }
}
TILES static void times_sme(const float *t, const float *w, int step, int in, float *y, int step_y)      /* w: its rows are step apart */
{
    const svbool_t on = svptrue_b32();
    const svcount_t four = svptrue_c32();
    svzero_za();
    for (int i = 0; i < in; i++) ADD_SME(i, svld1(on, w + (size_t)i * (size_t)step));
    for (int r = 0; r < WIDE; r++) {
        svst1_hor_za32(0, (uint32_t)r, on, y + (size_t)r * (size_t)step_y);
        svst1_hor_za32(1, (uint32_t)r, on, y + (size_t)(r + WIDE) * (size_t)step_y);
        svst1_hor_za32(2, (uint32_t)r, on, y + (size_t)(r + 2 * WIDE) * (size_t)step_y);
        svst1_hor_za32(3, (uint32_t)r, on, y + (size_t)(r + 3 * WIDE) * (size_t)step_y);
    }
}
static void linear_sme(const weight_t *w, const float *plus, const float *x, int step, int n, float *y, int step_y, float *room)
{
    turn_sme(x, step, n, w->in, room);
    for (int o = 0; o < w->out; o += WIDE) times_bytes_sme(room, w->w + (size_t)o * (size_t)w->in, w->in, w->scale + o, plus ? plus + o : NULL, y + o, step_y, n, w->out - o < WIDE ? w->out - o : WIDE);
}
#else
static void find_sme(void) { }
static bool has_sme(void) { return false; }
static bool take(void) { return false; }
static void give(void) { }
#define linear_sme(...) (void)0
#define turn_sme(...)   (void)0
#define times_sme(...)  (void)0
#endif

/* n rows (PLACES at most) through w: y = x w + plus */
static void linear(const weight_t *w, const float *plus, const float *x, int step, int n, float *y, int step_y, float *room)
{
    if (n > ROWS_FEW && has_sme()) { linear_sme(w, plus, x, step, n, y, step_y, room); return; }
    if (has_half()) { linear_half(w, plus, x, step, n, y, step_y, room); return; }
    wide_t part[PLACES];
    for (int o = 0; o < w->out; o += WIDE) {
        const int8_t *b = w->w + (size_t)o * (size_t)w->in;
        for (int i = 0; i < w->in; i++) *(wide_any_t *)(room + i * WIDE) = __builtin_convertvector(*(const wide_byte_t *)(b + i * WIDE), wide_t);
        times(x, step, n, room, w->in, part);
        const int k = w->out - o < WIDE ? w->out - o : WIDE;
        wide_t s = { 0 }, p = { 0 };
        memcpy(&s, w->scale + o, (size_t)k * 4);
        if (plus) memcpy(&p, plus + o, (size_t)k * 4);
        for (int r = 0; r < n; r++) { const wide_t v = part[r] * s + p; memcpy(y + r * step_y + o, &v, (size_t)k * 4); }
    }
}
static void norm(const norm_t *m, const float *x, int c, float *y)       /* c: a multiple of WIDE */
{
    wide_t sum = { 0 }, sq = { 0 };
    float s = 0, q = 0;
    for (int i = 0; i < c; i += WIDE) sum += *(const wide_any_t *)(x + i);
    for (int k = 0; k < WIDE; k++) s += sum[k];
    const float mean = s / (float)c;
    for (int i = 0; i < c; i += WIDE) { const wide_t d = *(const wide_any_t *)(x + i) - mean; sq += d * d; }
    for (int k = 0; k < WIDE; k++) q += sq[k];
    const float f = 1 / sqrtf(q / (float)c + 1e-5f);
    for (int i = 0; i < c; i += WIDE) *(wide_any_t *)(y + i) = (*(const wide_any_t *)(x + i) - mean) * f * *(const wide_any_t *)(m->by + i) + *(const wide_any_t *)(m->plus + i);
}

/* ---- a block ---- */
typedef struct {
    float x[PLACES * MOST / 4], q[PLACES * MOST / 4], k[PLACES * MOST / 4], v[PLACES * MOST / 4], up[PLACES * MOST], room[PLACES * MOST];
} work_t;
/* Which of the four pieces a place is from, in a window that lies over the edge: those of another one aren't looked at. side: windows in a row */
static int piece(int at, int w, int side) { return w == side - 1 && at >= WIN / 2; }

static void look(const block_t *b, int c, int edge_y, int edge_x, work_t *w)      /* x: a window. What it has seen goes to up */
{
    linear(&b->q.w, b->q.plus, w->x, c, PLACES, w->q, c, w->room);
    linear(&b->k.w, b->k.plus, w->x, c, PLACES, w->k, c, w->room);
    linear(&b->v.w, b->v.plus, w->x, c, PLACES, w->v, c, w->room);
    const bool sme = has_sme();
    float *tq = w->room, *tk = w->room + PLACES * MOST / 4;
    (void)tq; (void)tk;                                      /* without a matrix unit */
    if (sme) { turn_sme(w->q, c, PLACES, c, tq); turn_sme(w->k, c, PLACES, c, tk); }
    for (int h = 0; h < c / HEAD; h++) {
        wide_t part[PLACES], sees[PLACES][PLACES / WIDE];
        float turned[PLACES * PLACES] __attribute__((aligned(64)));
        if (sme) {
            const float *near = b->near + h * PLACES * PLACES;
            for (int p = 0; p < PLACES / WIDE; p++) times_sme(tq + h * HEAD * PLACES, tk + h * HEAD * PLACES + p * WIDE, PLACES, HEAD, (float *)sees + p * WIDE, PLACES);
            for (int r = 0; r < PLACES; r++) for (int p = 0; p < PLACES / WIDE; p++) sees[r][p] = sees[r][p] * .17677669529f + *(const wide_any_t *)(near + r * PLACES + p * WIDE);
        }
        else for (int p = 0; p < PLACES / WIDE; p++) {
            for (int j = 0; j < WIDE; j++) { const float *k = w->k + (p * WIDE + j) * c + h * HEAD; for (int i = 0; i < HEAD; i++) turned[i * WIDE + j] = k[i]; }
            times(w->q + h * HEAD, c, PLACES, turned, HEAD, part);
            const float *near = b->near + h * PLACES * PLACES + p * WIDE;
            for (int r = 0; r < PLACES; r++) sees[r][p] = part[r] * .17677669529f + *(const wide_any_t *)(near + r * PLACES);
        }
        for (int r = 0; r < PLACES; r++) {
            float *s = (float *)sees[r], most = -1e9f, sum = 0;
            if (edge_y | edge_x) for (int j = 0; j < PLACES; j++)
                if ((edge_y && (r / WIN >= WIN / 2) != (j / WIN >= WIN / 2)) || (edge_x && (r % WIN >= WIN / 2) != (j % WIN >= WIN / 2))) s[j] -= 100;
            for (int j = 0; j < PLACES; j++) if (s[j] > most) most = s[j];
            wide_t all_of = { 0 };
            for (int p = 0; p < PLACES / WIDE; p++) all_of += sees[r][p] = wide_exp(sees[r][p] - most);
            for (int j = 0; j < WIDE; j++) sum += all_of[j];
            for (int p = 0; p < PLACES / WIDE; p++) sees[r][p] /= sum;
        }
        if (sme) {
            turn_sme((const float *)sees, PLACES, PLACES, PLACES, turned);
            for (int p = 0; p < HEAD / WIDE; p++) times_sme(turned, w->v + h * HEAD + p * WIDE, c, PLACES, w->q + h * HEAD + p * WIDE, c);
        }
        else for (int p = 0; p < HEAD / WIDE; p++) {
            for (int j = 0; j < PLACES; j++) memcpy(turned + j * WIDE, w->v + j * c + h * HEAD + p * WIDE, WIDE * 4);
            times((const float *)sees, PLACES, PLACES, turned, PLACES, part);
            for (int r = 0; r < PLACES; r++) memcpy(w->q + r * c + h * HEAD + p * WIDE, &part[r], sizeof part[r]);      /* the question of this head isn't needed any more */
        }
    }
    linear(&b->o.w, b->o.plus, w->q, c, PLACES, w->up, c, w->room);
}
static void block(const block_t *b, float *x, int side, int c, bool moved, work_t *w)      /* x: side x side places of c numbers */
{
    const int by = moved ? WIN / 2 : 0, wins = side / WIN;
    /* Both steps of a window one after the other wouldn't do: its places are other ones in the next block, but within a block each is in one window only */
    for (int wy = 0; wy < wins; wy++) for (int wx = 0; wx < wins; wx++) {
        float *at[PLACES];
        for (int i = 0; i < PLACES; i++) {
            at[i] = x + (size_t)(((wy * WIN + i / WIN + by) % side) * side + (wx * WIN + i % WIN + by) % side) * (size_t)c;
            norm(&b->before, at[i], c, w->x + i * c);
        }
        look(b, c, by && piece(WIN - 1, wy, wins), by && piece(WIN - 1, wx, wins), w);
        for (int i = 0; i < PLACES; i++) {
            for (int k = 0; k < c; k += WIDE) *(wide_any_t *)(at[i] + k) += *(const wide_any_t *)(w->up + i * c + k);
            norm(&b->after, at[i], c, w->x + i * c);
        }
        linear(&b->up.w, b->up.plus, w->x, c, PLACES, w->up, 4 * c, w->room);
        for (int i = 0; i < PLACES * 4 * c; i += WIDE) *(wide_any_t *)(w->up + i) = gelu(*(const wide_any_t *)(w->up + i));
        linear(&b->down.w, b->down.plus, w->up, 4 * c, PLACES, w->q, c, w->room);
        for (int i = 0; i < PLACES; i++) for (int k = 0; k < c; k += WIDE) *(wide_any_t *)(at[i] + k) += *(const wide_any_t *)(w->q + i * c + k);
    }
}

/* ---- all of it ---- */
#define BANDS 64
#define TIMES 1001
#define LONG  1024                                           /* they are stretched to */
static bool hear(void *arg, const float *spectrum, float *vector)
{
    const net_t *n = arg;
    work_t *w = NULL;
    float *x = NULL;
    if (posix_memalign((void **)&w, 64, sizeof *w) || posix_memalign((void **)&x, 64, 4096 * 128 * 4)) { free(w); return false; }
    /* band by band: how it goes through the time, stretched. The four quarters of the time then lie one under the other, 64 bands each: 256 x 256 */
    for (int b = 0; b < BANDS; b++) for (int t = 0; t < TIMES; t++) w->up[b * TIMES + t] = (spectrum[t * BANDS + b] - n->mean[b]) * n->by[b];
    linear(&n->stretch, NULL, w->up, TIMES, BANDS, w->q, LONG, w->room);
    for (int y = 0; y < 64; y++) for (int c = 0; c < 64; c++) {
        float in[16], *o = x + (y * 64 + c) * 128;
        for (int i = 0; i < 16; i++) { const int row = y * 4 + i / 4; in[i] = w->q[(row % BANDS) * LONG + row / BANDS * 256 + c * 4 + i % 4]; }
        for (int k = 0; k < 128; k++) { float s = n->patch_plus[k]; for (int i = 0; i < 16; i++) s += n->patch[k * 16 + i] * in[i]; w->x[k] = s; }
        norm(&n->patch_norm, w->x, 128, o);
    }
    int side = 64, c = 128;
    const block_t *b = n->block;
    for (int l = 0; l < 4; l++) {
        for (int i = 0; i < BLOCKS[l]; i++) block(b++, x, side, c, i % 2 && side > WIN, w);
        if (l == 3) break;
        side /= 2;
        for (int from = 0; from < side * side; from += PLACES) {      /* four become one; x is written behind where it is read */
            for (int i = 0; i < PLACES; i++) {
                const int y = (from + i) / side, z = (from + i) % side;
                for (int k = 0; k < 4; k++) memcpy(w->q + k * c, x + (size_t)((2 * y + k % 2) * 2 * side + 2 * z + k / 2) * (size_t)c, (size_t)c * 4);
                norm(&n->join_norm[l], w->q, 4 * c, w->up + i * 4 * c);
            }
            linear(&n->join[l], NULL, w->up, 4 * c, PLACES, w->v, 2 * c, w->room);
            memcpy(x + (size_t)from * (size_t)(2 * c), w->v, (size_t)(PLACES * 2 * c) * 4);
        }
        c *= 2;
    }
    memset(w->v, 0, (size_t)c * 4);
    for (int i = 0; i < PLACES; i++) { norm(&n->last, x + i * c, c, w->q); for (int k = 0; k < c; k++) w->v[k] += w->q[k] / PLACES; }
    linear(&n->out[0].w, n->out[0].plus, w->v, c, 1, w->q, DIM, w->room);
    for (int k = 0; k < DIM; k++) if (w->q[k] < 0) w->q[k] = 0;
    linear(&n->out[1].w, n->out[1].plus, w->q, DIM, 1, vector, DIM, w->room);
    float s = 0;
    for (int k = 0; k < DIM; k++) s += vector[k] * vector[k];
    s = sqrtf(s);
    for (int k = 0; k < DIM; k++) vector[k] /= s;
    free(x);
    free(w);
    return isfinite(s) && s > 0;
}

/* ---- its file ---- */
typedef struct { const uint8_t *d; size_t size; uint32_t n, all; bool ok; } read_t;
static const void *table(read_t *r, uint32_t kind, uint32_t rows, uint32_t cols)
{
    uint32_t h[4];
    if (r->n >= r->all) { r->ok = false; return r->d; }
    memcpy(h, r->d + 16 + 16 * (size_t)r->n++, sizeof h);
    const size_t takes = kind ? ((size_t)rows * 4 + 63) / 64 * 64 + (size_t)(rows + WIDE - 1) / WIDE * WIDE * cols : (size_t)rows * cols * 4;
    if (h[0] != kind || h[1] != rows || h[2] != cols || h[3] % 64 || h[3] > r->size || takes > r->size - h[3]) { r->ok = false; return r->d; }
    return r->d + h[3];
}
static weight_t weight(read_t *r, int out, int in)
{
    const float *s = table(r, 1, (uint32_t)out, (uint32_t)in);
    return (weight_t){ s, (const int8_t *)s + ((size_t)out * 4 + 63) / 64 * 64, out, in };
}
static const float *floats(read_t *r, int rows, int cols) { return table(r, 0, (uint32_t)rows, (uint32_t)cols); }
static linear_t both(read_t *r, int out, int in) { const weight_t w = weight(r, out, in); return (linear_t){ w, floats(r, 1, out) }; }
static norm_t norms(read_t *r, int c) { const float *by = floats(r, 1, c); return (norm_t){ by, floats(r, 1, c) }; }

static net_t *s_net;
static void gone(net_t *n)
{
    if (!n) return;
    if (n->map) munmap(n->map, n->mapped);
    free(n->ear);
    free(n);
}
void songparts_net_close(void) { gone(s_net); s_net = NULL; }
const char *songparts_net_uses(void) { return has_sme() ? "SME2" : has_half() ? "16-bit NEON" : "32 bits"; }
const songparts_model_t *songparts_net_open(const char *model, const char *ear, uint16_t version, char *why, size_t cap)
{
    const int a = model ? open(model, O_RDONLY | O_CLOEXEC, 0) : -1, b = ear ? open(ear, O_RDONLY | O_CLOEXEC, 0) : -1;
    struct stat sa, sb;
    const songparts_model_t *m = NULL;
    if (a < 0 || b < 0 || fstat(a, &sa) || fstat(b, &sb)) { if (why) snprintf(why, cap, "%s can't be read", a < 0 ? model ? model : "the model" : ear ? ear : "ear.bin"); }
    else m = songparts_net_open_at(a, 0, (size_t)sa.st_size, b, 0, (size_t)sb.st_size, version, why, cap);
    if (a >= 0) close(a);
    if (b >= 0) close(b);
    return m;
}
const songparts_model_t *songparts_net_open_at(int model, off_t from, size_t size, int ear, off_t ear_from, size_t ear_size, uint16_t version, char *why, size_t cap)
{
    #define NO(...) do { if (why) snprintf(why, cap, __VA_ARGS__); goto no; } while (0)
    songparts_net_close();
    find_sme();
    const size_t ears = (DIM + KEPT * DIM) * sizeof(float), skip = (size_t)from % (size_t)sysconf(_SC_PAGESIZE);
    net_t *n = calloc(1, sizeof *n);
    if (!n || !(n->ear = malloc(ears))) NO("no memory");
    if (ear_size != ears || pread(ear, n->ear, ears, ear_from) != (ssize_t)ears) NO("the mean and the directions can't be read");
    if (size < 4096) NO("the model can't be read");
    n->mapped = skip + size;
    n->map = mmap(NULL, n->mapped, PROT_READ, MAP_PRIVATE, model, from - (off_t)skip);
    if (n->map == MAP_FAILED) { n->map = NULL; NO("no room for the model"); }
    read_t r = { .d = (const uint8_t *)n->map + skip, .size = size };
    r.ok = !memcmp(r.d, "EARNET1", 8);
    memcpy(&r.all, r.d + 8, 4);
    if (!r.ok || r.all > 1000 || 16 + 16 * (size_t)r.all > r.size) NO("that is no such model");
    n->mean = floats(&r, 1, BANDS); n->by = floats(&r, 1, BANDS); n->stretch = weight(&r, LONG, TIMES);
    n->patch = floats(&r, 128, 16); n->patch_plus = floats(&r, 1, 128); n->patch_norm = norms(&r, 128);
    block_t *b = n->block;
    for (int l = 0, c = 128; l < 4; l++, c *= 2) {
        for (int i = 0; i < BLOCKS[l]; i++, b++) {
            b->before = norms(&r, c);
            b->q = both(&r, c, c); b->k = both(&r, c, c); b->v = both(&r, c, c);
            b->near = floats(&r, c / HEAD, PLACES * PLACES);
            b->o = both(&r, c, c); b->after = norms(&r, c); b->up = both(&r, 4 * c, c); b->down = both(&r, c, 4 * c);
        }
        if (l < 3) { n->join_norm[l] = norms(&r, 4 * c); n->join[l] = weight(&r, 2 * c, 4 * c); }
    }
    n->last = norms(&r, 1024); n->out[0] = both(&r, DIM, 1024); n->out[1] = both(&r, DIM, DIM);
    if (!r.ok || r.n != r.all) NO("that is another model");
    n->m = (songparts_model_t){ .hear = hear, .arg = n, .dim = DIM, .mean = n->ear, .base = n->ear + DIM, .version = version };
    s_net = n;
    return &n->m;
no:
    gone(n);
    return NULL;
}
