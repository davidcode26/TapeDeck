#include "audioprints/print.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "soc/soc_caps.h"
/* The memory in the chip is faster, but may not have so much in one piece */
static void *alloc(size_t n)
{
    void *p = heap_caps_aligned_calloc(16, 1, n, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    return p ? p : heap_caps_aligned_calloc(16, 1, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}
#define ALLOC(n) alloc(n)
#define FREE(p)  heap_caps_free(p)
#define ALLOC_BIG(n) heap_caps_aligned_alloc(16, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#else
#define ALLOC(n) aligned_alloc(16, ((n) + 15) / 16 * 16)
#define FREE(p)  free(p)
#define ALLOC_BIG(n) aligned_alloc(16, ((n) + 15) / 16 * 16)
#endif

#define WIDE    48                          /* a step while comparing: 36 values and 12 zeros, three SIMD vectors */
#define PHASES  TONES_STEP
#define WINDOW  (PRINT_LONG + 64)           /* steps of the song at hand */
#define RANGE   0.5f
#define SAME    0.8f                        /* a room and a speaker make some tones louder all the time: so much of each tone's */
#define GAIN    244.0f                      /* average is taken out of what is heard */
#define EARLY   (PRINT_FIRST * PHASES)

typedef struct { int32_t score; uint32_t song; int16_t at; uint8_t phase, upto; } spot_t;

struct print_find {
    _Alignas(16) int8_t clip[PHASES][PRINT_LONG * WIDE + 16]; /* each phase begins 0.12 s later: one fits the song's steps to 0.06 s */
    _Alignas(16) int8_t song[WINDOW * WIDE + 16];
    float    early[EARLY][TONES];
    float    sum[TONES];
    double   square[PRINT_LONG + 1];        /* of the first phase, up to each step */
    int      heard;                         /* values in all */
    int      len;                           /* steps that this part compares, but for the first `old` */
    int      old;
    int      have;                          /* steps in song[] */
    int      from;                          /* the first of them */
    bool     open, all;
    uint32_t id;
    spot_t   each[PRINT_EACH];              /* of the song at hand, best first */
    int      eachs;
    spot_t   spot[PRINT_SPOTS];             /* a heap: the worst is the first */
    int      spots, keep;
};

/* 16 levels: -15, -13 ... 15 */
static int level(float v)
{
    const int q = (int)floorf((v + RANGE) * (16 / (2 * RANGE)));
    return q < 0 ? 0 : q > 15 ? 15 : q;
}

void print_pack(const float v[TONES], uint8_t out[PRINT_STEP])
{
    for (int i = 0; i < PRINT_STEP; i++) out[i] = (uint8_t)(level(v[2 * i]) | level(v[2 * i + 1]) << 4);
}

int32_t print_sum_plain(const int8_t *a, const int8_t *b, int n)
{
    int32_t s = 0;
    for (int i = 0; i < n * 16; i++) s += a[i] * b[i];
    return s;
}

#if defined(ESP_PLATFORM) && SOC_CPU_HAS_PIE
static int32_t sum_simd(const int8_t *a, const int8_t *b, int n)
{
    register const int8_t *pa __asm__("a0") = a;
    register const int8_t *pb __asm__("a1") = b;
    register int left __asm__("a2") = n;
    register int32_t s __asm__("a3");
    __asm__ volatile(
        "esp.zero.xacc\n"
        "esp.vld.128.ip q0, a0, 16\n"
        "esp.vld.128.ip q1, a1, 16\n"
        "1:\n"
        "esp.vmulas.s8.xacc.ld.ip q0, a0, 16, q0, q1\n"      /* adds the products of what is loaded, then loads the next */
        "esp.vld.128.ip q1, a1, 16\n"
        "addi a2, a2, -1\n"
        "bnez a2, 1b\n"
        "esp.movx.r.xacc.l a3\n"
        : "+r"(pa), "+r"(pb), "+r"(left), "=r"(s) : : "memory");
    return s;
}

/* -1: not known yet. The SIMD way is used only if it gives what plain C gives. */
static int s_simd = -1;

static bool simd(void)
{
    if (xPortGetCoreID() != 1) return false;
    if (s_simd < 0) {
        static _Alignas(16) int8_t a[4 * 16], b[4 * 16];
        for (int i = 0; i < 64; i++) { a[i] = (int8_t)(i * 7 % 31 - 15); b[i] = (int8_t)(i * 11 % 31 - 15); }
        s_simd = sum_simd(a, b, 3) == print_sum_plain(a, b, 3) && sum_simd(a, a, 1) == print_sum_plain(a, a, 1);
        ESP_LOGI("print", "comparing with %s", s_simd ? "SIMD" : "plain C: SIMD gives something else");
    }
    return s_simd;
}

int32_t print_sum(const int8_t *a, const int8_t *b, int n) { return simd() ? sum_simd(a, b, n) : print_sum_plain(a, b, n); }
#elif defined(__APPLE__) && defined(__aarch64__)              /* every Mac with Apple's chip, and iPhones since the A11 */
#include <arm_neon.h>
__attribute__((target("dotprod"))) int32_t print_sum(const int8_t *a, const int8_t *b, int n)
{
    int32x4_t s = vdupq_n_s32(0);
    for (; n; n--, a += 16, b += 16) s = vdotq_s32(s, vld1q_s8(a), vld1q_s8(b));
    return vaddvq_s32(s);
}
#else
int32_t print_sum(const int8_t *a, const int8_t *b, int n) { return print_sum_plain(a, b, n); }
#endif

print_find_t *print_find_create(void)
{
    print_find_t *f = ALLOC(sizeof *f);
    if (f) print_find_start(f);
    return f;
}

void print_find_destroy(print_find_t *f) { if (f) FREE(f); }

void print_find_start(print_find_t *f)
{
    memset(f, 0, sizeof *f);
    f->keep = PRINT_SPOTS;
}

void print_find_old(print_find_t *f, int steps) { f->old = steps > 0 ? steps : 0; }

int print_find_steps(const print_find_t *f) { return f->heard < EARLY ? 0 : f->heard / PHASES; }

static void put_down(print_find_t *f, int n, const float v[TONES], int heard)
{
    int8_t *o = f->clip[n % PHASES] + n / PHASES * WIDE;
    int square = 0;
    for (int i = 0; i < TONES; i++) {
        const float x = (v[i] - SAME * f->sum[i] / (float)heard) * GAIN;
        o[i] = (int8_t)(x > 127 ? 127 : x < -127 ? -127 : lrintf(x));
        square += o[i] * o[i];
    }
    if (n % PHASES == 0) f->square[n / PHASES + 1] = f->square[n / PHASES] + square;
}

/* The average must be known first, so the first values wait */
void print_find_heard(print_find_t *f, const float v[TONES])
{
    const int n = f->heard;
    if (n >= PRINT_LONG * PHASES) return;
    for (int i = 0; i < TONES; i++) f->sum[i] += v[i];
    f->heard++;
    if (n >= EARLY) { put_down(f, n, v, n + 1); return; }
    memcpy(f->early[n], v, sizeof f->early[n]);
    if (n == EARLY - 1) for (int i = 0; i < EARLY; i++) put_down(f, i, f->early[i], EARLY);
}

/* ---- the places that are kept ---- */

static void sink(spot_t *h, int n, int i)
{
    const spot_t s = h[i];
    for (int c; (c = 2 * i + 1) < n; i = c) {
        if (c + 1 < n && h[c + 1].score < h[c].score) c++;
        if (h[c].score >= s.score) break;
        h[i] = h[c];
    }
    h[i] = s;
}

static void keep(print_find_t *f, const spot_t *s)
{
    spot_t *h = f->spot;
    if (f->spots < f->keep) {
        int i = f->spots++;
        for (; i && h[(i - 1) / 2].score > s->score; i = (i - 1) / 2) h[i] = h[(i - 1) / 2];
        h[i] = *s;
    } else if (s->score > h[0].score) {
        h[0] = *s;
        sink(h, f->spots, 0);
    }
}

static int by_place(const void *a, const void *b)
{
    const spot_t *x = a, *y = b;
    return x->song != y->song ? (x->song < y->song ? -1 : 1) : x->at != y->at ? x->at - y->at : x->phase - y->phase;
}

static int by_score(const void *a, const void *b)
{
    const spot_t *x = a, *y = b;
    return x->score != y->score ? (x->score < y->score ? -1 : 1) : by_place(a, b);
}

static void unpack(int8_t *o, const uint8_t *step)
{
    for (int i = 0; i < PRINT_STEP; i++) {
        o[2 * i] = (int8_t)(2 * (step[i] & 15) - 15);
        o[2 * i + 1] = (int8_t)(2 * (step[i] >> 4) - 15);
    }
    memset(o + TONES, 0, WIDE - TONES);
}

static void finish(print_find_t *f);

bool print_find_part(print_find_t *f, print_read_t read, void *arg)
{
    finish(f);
    const int len = print_find_steps(f);
    if (len < PRINT_FIRST) return false;
    if (len == f->len) return true;
    f->len = len;
    qsort(f->spot, (size_t)f->spots, sizeof *f->spot, by_place);          /* the card is read from front to back */
    uint8_t raw[8 * PRINT_STEP];
    _Alignas(16) int8_t wide[8 * WIDE + 16];
    for (int i = 0; i < f->spots; i++) {
        spot_t *s = &f->spot[i];
        while (s->upto < len) {
            const int at = s->at + s->upto;
            int n = len - s->upto < 8 ? len - s->upto : 8;
            if (at < 0) {                                                 /* silence before the song */
                s->upto += (uint8_t)(n < -at ? n : -at);
                continue;
            }
            n = read(arg, s->song, at, n, raw);
            if (n <= 0) break;                                            /* and after it */
            for (int k = 0; k < n; k++) unpack(wide + k * WIDE, raw + k * PRINT_STEP);
            s->score += print_sum(f->clip[s->phase] + s->upto * WIDE, wide, n * (WIDE / 16));
            s->upto += (uint8_t)n;
        }
        s->upto = (uint8_t)len;
    }
    if (f->all) f->keep = f->keep / 2 < PRINT_FEW ? PRINT_FEW : f->keep / 2;
    qsort(f->spot, (size_t)f->spots, sizeof *f->spot, by_score);          /* worst first: that is a heap */
    if (f->spots > f->keep) {
        memmove(f->spot, f->spot + f->spots - f->keep, (size_t)f->keep * sizeof *f->spot);
        f->spots = f->keep;
    }
    return true;
}

void print_find_all(print_find_t *f) { finish(f); f->all = f->len > 0; }

/* ---- a song from its beginning to its end ---- */

/* the places that lie wholly in song[] */
static void compare(print_find_t *f)
{
    const int n = f->len - f->old;
    int at = 0;
    for (; at + n <= f->have; at++)
        for (int p = 0; p < PHASES; p++) {
            const int32_t s = print_sum(f->clip[p] + f->old * WIDE, f->song + at * WIDE, n * (WIDE / 16));
            if (s <= 0 || (f->eachs == PRINT_EACH && s <= f->each[PRINT_EACH - 1].score)) continue;
            int i = f->eachs < PRINT_EACH ? f->eachs++ : PRINT_EACH - 1;
            for (; i && f->each[i - 1].score < s; i--) f->each[i] = f->each[i - 1];
            f->each[i] = (spot_t){ s, f->id, (int16_t)(f->from + at - f->old), (uint8_t)p, (uint8_t)f->len };
        }
    f->have -= at;
    f->from += at;
    memmove(f->song, f->song + at * WIDE, (size_t)f->have * WIDE);
}

/* silence before and after the song: what is heard may hang over its ends */
static void silence(print_find_t *f, int n)
{
    while (n-- > 0) {
        if (f->have == WINDOW) compare(f);
        memset(f->song + f->have++ * WIDE, 0, WIDE);
    }
}

static void finish(print_find_t *f)
{
    if (!f->open) return;
    f->open = false;
    silence(f, f->len - f->old - PRINT_LEAST);
    compare(f);
    for (int i = 0; i < f->eachs; i++) keep(f, &f->each[i]);
}

void print_find_song(print_find_t *f, uint32_t song)
{
    finish(f);
    if (!f->len) return;
    f->open = true;
    f->id = song;
    f->eachs = f->have = 0;
    f->from = PRINT_LEAST - (f->len - f->old);
    silence(f, f->len - f->old - PRINT_LEAST);
}

void print_find_look(print_find_t *f, const uint8_t *steps, size_t n)
{
    if (!f->open) return;
    for (; n; n--, steps += PRINT_STEP) {
        if (f->have == WINDOW) compare(f);
        unpack(f->song + f->have++ * WIDE, steps);
    }
}

/* ---- the answer ---- */

static float weight(int len) { return sqrtf((float)(len < PRINT_FULL ? len : PRINT_FULL) / 20); }     /* an early lead is worth less than a late one */
/* A library of a few songs has no good rivals: then what the best of a thousand wrong songs usually reaches */
static float nobody(int len) { return 0.4f * powf((float)PRINT_FIRST / (float)len, 0.27f); }

int print_find_best(print_find_t *f, print_hit_t out[PRINT_BEST], float *sure, print_kin_t kin, void *arg)
{
    finish(f);
    int n = 0;
    const double all = f->len ? sqrt((f->len - f->old) * (f->square[f->len] - f->square[f->old])) * 30 : 0;   /* a step of a print is about 30 long */
    for (int i = 0; i < f->spots && all > 0; i++) {
        const spot_t *s = &f->spot[i];
        const float like = (float)(s->score / all);
        int k = 0;
        while (k < n && out[k].song != s->song) k++;
        if (k < n && out[k].like >= like) continue;
        if (k == n) {
            if (n < PRINT_BEST) n++;
            else if (out[--k].like >= like) continue;
        }
        for (; k && out[k - 1].like < like; k--) out[k] = out[k - 1];
        out[k] = (print_hit_t){ s->song, like, s->at, f->old, s->phase };
    }
    if (!sure) return n;
    *sure = 0;
    if (!n) return 0;
    float rival = nobody(f->len - f->old);
    for (int i = 1; i < n; i++)
        if (!kin || !kin(arg, out[0].song, out[i].song)) { if (out[i].like > rival) rival = out[i].like; break; }
    *sure = (out[0].like - rival) * weight(f->len - f->old);
    return n;
}

/* The other end: goes back into the older sound as far as that helps this song. What it is worth then: like, by how long that is */
static float back(const print_find_t *f, print_hit_t *h, print_read_t read, void *arg)
{
    const double end = f->square[f->len], had = end - f->square[f->old];
    double score = h->like * sqrt((f->len - f->old) * had), best = had > 0 ? score / sqrt(had) : 0;
    for (int t = f->old - 1; read && t >= 0 && h->at + t >= 0; t--) {
        uint8_t raw[PRINT_STEP];
        _Alignas(16) int8_t wide[WIDE + 16];
        if (read(arg, h->song, h->at + t, 1, raw) != 1) break;
        unpack(wide, raw);
        score += print_sum(f->clip[h->phase] + t * WIDE, wide, WIDE / 16) / 30.0;
        const double now = end > f->square[t] ? score / sqrt(end - f->square[t]) : 0;
        if (now > best) { best = now; h->from = t; }
    }
    h->like = (float)(best / sqrt(f->len - h->from));
    return h->like * weight(f->len - h->from);
}

/* How alike two prints are where these two places are, a step more or less */
static float beside(const print_find_t *f, const print_hit_t *a, const print_hit_t *b, print_read_t read, void *arg)
{
    uint8_t x[PRINT_LONG * PRINT_STEP], y[(PRINT_LONG + 2) * PRINT_STEP];
    int from = a->from;
    if (a->at + from < 0) from = -a->at;                     /* silence before the song */
    if (b->at + from < 1) from = 1 - b->at;
    const int len = f->len - from;
    if (len < PRINT_FIRST) return 0;
    const int n = read(arg, a->song, a->at + from, len, x), m = read(arg, b->song, b->at + from - 1, len + 2, y);
    float most = 0;
    for (int by = 0; by < 3; by++) {
        const int t = n < m - by ? n : m - by;
        int64_t xy = 0, xx = 1, yy = 1;
        for (int i = 0; i < t; i++) {
            int8_t p[WIDE], q[WIDE];
            unpack(p, x + i * PRINT_STEP);
            unpack(q, y + (i + by) * PRINT_STEP);
            for (int k = 0; k < TONES; k++) { xy += p[k] * q[k]; xx += p[k] * p[k]; yy += q[k] * q[k]; }
        }
        const float like = (float)((double)xy / sqrt((double)xx * (double)yy));
        if (t >= PRINT_FIRST && like > most) most = like;
    }
    return most;
}

/* Unrelated songs have to be left well behind. One that is nearly the same recording, from another tape or in another mastering, never can
 * be: what the room does to one it does to the other. So a small lead says more, the more alike they are, and in the end any lead will do.
 * Remixes aren't that much alike. Of 2,168 clips from eight kinds of rooms this named 20 more, and none wrongly */
bool print_find_answer(print_find_t *f, print_hit_t *out, print_read_t read, print_kin_t kin, void *arg)
{
    print_hit_t best[PRINT_BEST];
    float worth[PRINT_BEST];
    if (!f->all) return false;
    const int n = print_find_best(f, best, NULL, NULL, NULL);
    for (int i = 0; i < n; i++) {
        print_hit_t h = best[i];
        const float w = back(f, &h, read, arg);
        int k = i;
        for (; k && worth[k - 1] < w; k--) { best[k] = best[k - 1]; worth[k] = worth[k - 1]; }
        best[k] = h;
        worth[k] = w;
    }
    if (!n) return false;
    const int len = f->len - best[0].from;
    if (!(worth[0] - nobody(len) * weight(len) > PRINT_SURE)) return false;
    for (int i = 1; i < n; i++) {
        const float lead = worth[0] - worth[i];
        if (lead > PRINT_SURE) break;                        /* and so are all others */
        if (kin && kin(arg, best[0].song, best[i].song)) continue;
        if (!read || len < 20 || !(lead > 0)) return false;
        const float like = beside(f, best, best + i, read, arg);
        if (like < PRINT_TWINS || (f->len < PRINT_FULL && !(lead > PRINT_SURE * sqrtf(1.02f - like)))) return false;
    }
    *out = best[0];
    return true;
}

int print_find_places(const print_find_t *f, const print_hit_t *best, const uint8_t *its, int steps, int at[PRINT_PLACES])
{
    const int len = f->len, from = best->from, first = -(len - 1), n = steps + len;       /* score[i]: with the listening's begin at step first + i */
    int32_t like[PRINT_PLACES];
    int k = 1;
    at[0] = best->at;
    int32_t *score = n > len && from < len ? ALLOC((size_t)n * sizeof *score) : NULL;
    if (!score) return k;
    memset(score, 0, (size_t)n * sizeof *score);
    for (int s = 0; s < steps; s++) {
        _Alignas(16) int8_t wide[WIDE + 16];
        unpack(wide, its + s * PRINT_STEP);
        for (int t = from; t < len; t++) score[s - t - first] += print_sum(f->clip[best->phase] + t * WIDE, wide, WIDE / 16);
    }
    const int b = best->at - first;
    like[0] = b >= 0 && b < n ? score[b] : 0;
    for (int i = 0; i < n && like[0] > 0; i++) {
        const int32_t v = score[i];
        if ((float)v < PRINT_ABOUT * (float)like[0] || abs(first + i - at[0]) < 2) continue;
        if ((i && score[i - 1] > v) || (i + 1 < n && score[i + 1] >= v)) continue;        /* it is better beside it */
        int j = k;
        while (j > 1 && like[j - 1] < v) j--;
        if (j == PRINT_PLACES) continue;
        if (k < PRINT_PLACES) k++;
        for (int m = k - 1; m > j; m--) { like[m] = like[m - 1]; at[m] = at[m - 1]; }
        like[j] = v;
        at[j] = first + i;
    }
    FREE(score);
    return k;
}

void print_go_start(print_go_t *g, const print_find_t *f)
{
    memset(g, 0, sizeof *g);
    g->n = f->heard;
    for (int i = 0; i < TONES && g->n; i++) g->mean[i] = f->sum[i] / (float)g->n;
}

float print_go(print_go_t *g, const float v[TONES], const uint8_t step[PRINT_STEP], uint32_t t)
{
    const float keep = 1 - 1 / 12.0f, slow = g->n < PRINT_FULL * PHASES ? 1 / (float)++g->n : 1.0f / (PRINT_FULL * PHASES);
    int8_t w[WIDE];
    float xy = 0, xx = 0, yy = 0, best = 0;
    unpack(w, step);
    for (int i = 0; i < TONES; i++) {
        g->mean[i] += (v[i] - g->mean[i]) * slow;
        const float x = (v[i] - SAME * g->mean[i]) * GAIN;
        xy += x * w[i];
        xx += x * x;
        yy += (float)(w[i] * w[i]);
    }
    const uint32_t p = t % PHASES;                           /* each moment counts the same, however loud a voice was in it */
    g->both[p] = g->both[p] * keep + (xx > 0 ? xy / sqrtf(xx) : 0);
    g->heard[p] = g->heard[p] * keep + 1;
    g->song[p] = g->song[p] * keep + yy;
    for (int i = 0; i < PHASES; i++) {
        const float all = sqrtf(g->heard[i] * g->song[i]), like = all > 0 ? g->both[i] / all : 0;
        if (like > best) best = like;
    }
    return best;
}

/* ---- two whole songs ---- */

#define PIECE 20                                             /* steps */
#define HOP   10
#define SHIFT 23
#define FITS  0.8f
#define FAR   4                                              /* steps: quite another shift */
#define CLEAR 0.6f
#define UNIT  100.0f                                         /* the length every step is given */

/* the steps of a song, as they would be if it had begun `part` quarters of a step later */
static void lay(int8_t *o, const uint8_t *s, int n, int part)
{
    int8_t x[2][WIDE];
    unpack(x[0], s);
    for (int t = 0; t < n; t++) {
        int8_t *a = x[t & 1], *b = x[~t & 1];
        if (t + 1 < n) unpack(b, s + (t + 1) * PRINT_STEP);
        else memcpy(b, a, sizeof x[0]);
        int v[TONES], all = 0;
        for (int i = 0; i < TONES; i++) { v[i] = a[i] * (PHASES - part) + b[i] * part; all += v[i] * v[i]; }
        const float k = all ? UNIT / sqrtf((float)all) : 0;
        for (int i = 0; i < TONES; i++) o[t * WIDE + i] = (int8_t)lrintf((float)v[i] * k);
        memset(o + t * WIDE + TONES, 0, WIDE - TONES);
    }
}

float print_same(const uint8_t *a, int na, const uint8_t *b, int nb)
{
    if (na < PIECE || nb < PIECE) return 0;
    enum { SHIFTS = 2 * SHIFT + 1 };
    const int most = ((na > nb ? na : nb) - PIECE) / HOP + 1;
    int8_t *x = ALLOC_BIG((size_t)na * WIDE + 16), *y = ALLOC_BIG((size_t)nb * WIDE + 16);
    int32_t *sum = malloc((size_t)(na + 1) * sizeof *sum);
    float like[SHIFTS] = { 0 }, other = 0;                   /* how alike they are at each shift, all in all */
    int best = x && y && sum ? 0 : -1, at = 0;
    if (!best) lay(x, a, na, 0);
    for (int part = 0; part < PHASES && best >= 0; part++) {
        lay(y, b, nb, part);
        for (int s = -SHIFT; s <= SHIFT; s++) {
            const int from = s < 0 ? -s : 0, to = nb - s < na ? nb - s : na;
            if (to - from < PIECE) continue;
            int fit = 0, seen = 0, t = from;
            sum[from] = 0;
            for (; t < to; t++) {
                sum[t + 1] = sum[t] + print_sum(x + t * WIDE, y + (t + s) * WIDE, WIDE / 16);
                const int e = t + 1 - from;
                if (e < PIECE || (e - PIECE) % HOP) continue;
                seen++;
                fit += (float)(sum[t + 1] - sum[t + 1 - PIECE]) > FITS * PIECE * UNIT * UNIT;
                if (seen >= most / 4 + 2 && fit * 4 < seen) break;       /* little of the first quarter fits: no use going on */
            }
            if (t < to) continue;
            const float l = (float)sum[to] / ((float)(to - from) * UNIT * UNIT);
            if (l > like[s + SHIFT]) like[s + SHIFT] = l;
            if (fit > best || (fit == best && l > like[at])) { best = fit; at = s + SHIFT; }
        }
    }
    FREE(x);
    FREE(y);
    free(sum);
    if (best < 0) return -1;
    for (int i = 0; i < SHIFTS; i++) if (abs(i - at) >= FAR && like[i] > other) other = like[i];
    return other > 0.98f || 1 - like[at] > CLEAR * (1 - other) ? 0 : (float)best / (float)most;
}

void print_whole(const uint8_t *steps, int n, uint8_t out[PRINT_STEP])
{
    int32_t sum[TONES] = { 0 };
    float v[TONES], all = 0;
    int8_t x[WIDE];
    for (int t = 0; t < n; t++) {
        unpack(x, steps + t * PRINT_STEP);
        for (int i = 0; i < TONES; i++) sum[i] += x[i];
    }
    for (int i = 0; i < TONES; i++) all += (float)sum[i] * (float)sum[i];
    for (int i = 0; i < TONES; i++) v[i] = all > 0 ? (float)sum[i] / sqrtf(all) : 0;
    print_pack(v, out);
}

float print_alike(const uint8_t a[PRINT_STEP], const uint8_t b[PRINT_STEP])
{
    int8_t x[WIDE], y[WIDE];
    int xx = 0, yy = 0, xy = 0;
    unpack(x, a);
    unpack(y, b);
    for (int i = 0; i < TONES; i++) { xx += x[i] * x[i]; yy += y[i] * y[i]; xy += x[i] * y[i]; }
    return xx && yy ? (float)xy / sqrtf((float)xx * (float)yy) : 0;
}
