/*
 * WMA compatible decoder
 * Copyright (c) 2002 The FFmpeg Project
 *
 * This file is made from FFmpeg 8.1.4: libavcodec/wmadec.c, wma.c, wma_common.c and wma_freqs.c.
 *
 * FFmpeg is free software; you can redistribute it and/or modify it under the terms of the GNU Lesser General Public License as
 * published by the Free Software Foundation; either version 2.1 of the License, or (at your option) any later version.
 *
 * FFmpeg is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License along with FFmpeg; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 *
 * Changed for Tape Deck by David Donley, December 2026: one file that needs nothing else of FFmpeg, with a bit reader, code tables
 * and an inverse MDCT of its own; frames come out one at a time in 16 bits; less memory; what a damaged file says is checked before
 * it is used, and a frame that can't be read is silent.
 */
#include "wma/wma.h"
#include "wma_tables.h"
#include "wmadata.h"
#include "pow_tab.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
static void *big(size_t n) { return heap_caps_calloc(1, n, MALLOC_CAP_SPIRAM); }
static void  big_free(void *p) { heap_caps_free(p); }
#else
static void *big(size_t n) { return calloc(1, n); }
static void  big_free(void *p) { free(p); }
#endif

#define BLOCK_MIN_BITS 7
#define BLOCK_MAX_BITS 11
#define BLOCK_MAX_SIZE (1 << BLOCK_MAX_BITS)
#define BLOCK_NB_SIZES (BLOCK_MAX_BITS - BLOCK_MIN_BITS + 1)
#define HIGH_BAND_MAX_SIZE 25                /* as many as there are bands */
#define MAX_CHANNELS 2
#define NOISE_TAB_SIZE 8192
#define LSP_POW_BITS 7
#define SUPER_MAX 32768                      /* a frame that goes on through several blocks */
#define COUNT(a) ((int)(sizeof(a) / sizeof *(a)))
#define PI 3.14159265358979323846

static const uint16_t critical_freqs[25] = {
      100,   200,  300,  400,  510,  630,   770,   920,
     1080,  1270, 1480, 1720, 2000, 2320,  2700,  3150,
     3700,  4400, 5300, 6400, 7700, 9500, 12000, 15500,
    24500,
};

/* The scale factors' code of MPEG-4 AAC (ISO/IEC 14496-3, table 4.A.1): the exponents have the same */
static const uint32_t exp_code[121] = {
    0x3ffe8, 0x3ffe6, 0x3ffe7, 0x3ffe5, 0x7fff5, 0x7fff1, 0x7ffed, 0x7fff6, 0x7ffee, 0x7ffef, 0x7fff0, 0x7fffc, 0x7fffd, 0x7ffff, 0x7fffe, 0x7fff7,
    0x7fff8, 0x7fffb, 0x7fff9, 0x3ffe4, 0x7fffa, 0x3ffe3, 0x1ffef, 0x1fff0, 0x0fff5, 0x1ffee, 0x0fff2, 0x0fff3, 0x0fff4, 0x0fff1, 0x07ff6, 0x07ff7,
    0x03ff9, 0x03ff5, 0x03ff7, 0x03ff3, 0x03ff6, 0x03ff2, 0x01ff7, 0x01ff5, 0x00ff9, 0x00ff7, 0x00ff6, 0x007f9, 0x00ff4, 0x007f8, 0x003f9, 0x003f7,
    0x003f5, 0x001f8, 0x001f7, 0x000fa, 0x000f8, 0x000f6, 0x00079, 0x0003a, 0x00038, 0x0001a, 0x0000b, 0x00004, 0x00000, 0x0000a, 0x0000c, 0x0001b,
    0x00039, 0x0003b, 0x00078, 0x0007a, 0x000f7, 0x000f9, 0x001f6, 0x001f9, 0x003f4, 0x003f6, 0x003f8, 0x007f5, 0x007f4, 0x007f6, 0x007f7, 0x00ff5,
    0x00ff8, 0x01ff4, 0x01ff6, 0x01ff8, 0x03ff8, 0x03ff4, 0x0fff0, 0x07ff4, 0x0fff6, 0x07ff5, 0x3ffe2, 0x7ffd9, 0x7ffda, 0x7ffdb, 0x7ffdc, 0x7ffdd,
    0x7ffde, 0x7ffd8, 0x7ffd2, 0x7ffd3, 0x7ffd4, 0x7ffd5, 0x7ffd6, 0x7fff2, 0x7ffdf, 0x7ffe7, 0x7ffe8, 0x7ffe9, 0x7ffea, 0x7ffeb, 0x7ffe6, 0x7ffe0,
    0x7ffe1, 0x7ffe2, 0x7ffe3, 0x7ffe4, 0x7ffe5, 0x7ffd7, 0x7ffec, 0x7fff4, 0x7fff3,
};
static const uint8_t exp_bits[121] = {
    18, 18, 18, 18, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 18, 19, 18, 17, 17, 16, 17, 16, 16, 16, 16, 15, 15,
    14, 14, 14, 14, 14, 14, 13, 13, 12, 12, 12, 11, 12, 11, 10, 10, 10,  9,  9,  8,  8,  8,  7,  6,  6,  5,  4,  3,  1,  4,  4,  5,
     6,  6,  7,  7,  8,  8,  9,  9, 10, 10, 10, 11, 11, 11, 11, 12, 12, 13, 13, 13, 14, 14, 16, 15, 16, 15, 18, 19, 19, 19, 19, 19,
    19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19,
};

/* ---- bits, the high ones first. Behind the end there are zeros ---- */
typedef struct { const uint8_t *b; uint32_t at, end; } bits_t;
static void     bits_of(bits_t *g, const uint8_t *b, uint32_t bits) { *g = (bits_t){ b, 0, bits }; }
static int      bits_left(const bits_t *g) { return (int)(g->end - g->at); }
static inline uint32_t peek(const bits_t *g)                 /* at least 25 of them, at the top */
{
    const uint32_t i = g->at >> 3, n = (g->end + 7) >> 3;
    if (i + 4 <= n) return ((uint32_t)g->b[i] << 24 | (uint32_t)g->b[i + 1] << 16 | (uint32_t)g->b[i + 2] << 8 | g->b[i + 3]) << (g->at & 7);
    uint32_t v = 0;
    for (uint32_t k = 0; k < 4; k++) v = v << 8 | (i + k < n ? g->b[i + k] : 0);
    return v << (g->at & 7);
}
static inline void     skip(bits_t *g, int n) { g->at = (uint32_t)n > g->end - g->at ? g->end : g->at + (uint32_t)n; }
static inline uint32_t get(bits_t *g, int n) { const uint32_t v = n ? peek(g) >> (32 - n) : 0; skip(g, n); return v; }       /* n: up to 25 */
static inline uint32_t get1(bits_t *g) { return get(g, 1); }

/* ---- codes of different lengths: the first BITS bits are looked up, then the next ones in a table of that beginning's ---- */
#define BITS 9
typedef struct { int16_t sym; int8_t len; } look_t;          /* len 0: no such code. Less than 0: sym is the table to go on with, of so many bits */
typedef struct { look_t *t; int n, cap; } vlc_t;
static int vlc_table(vlc_t *v, int bits, uint32_t begin, int begun, const uint32_t *code, const uint8_t *len, int n)
{
    const int at = v->n, size = 1 << bits;
    if (at + size > INT16_MAX) return -1;
    if (at + size > v->cap) {
        const int cap = at + size + 512;
        look_t *t = big((size_t)cap * sizeof *t);
        if (!t) return -1;
        if (at) memcpy(t, v->t, (size_t)at * sizeof *t);
        big_free(v->t);
        v->t = t;
        v->cap = cap;
    }
    v->n += size;
    memset(v->t + at, 0, (size_t)size * sizeof *v->t);
    for (int i = 0; i < n; i++) {
        const int l = len[i] - begun;
        if (l <= 0 || l > bits || (begun && code[i] >> l != begin)) continue;
        const uint32_t low = (code[i] & ((1u << l) - 1)) << (bits - l);
        for (uint32_t k = 0; k < 1u << (bits - l); k++) v->t[at + (int)(low + k)] = (look_t){ (int16_t)i, (int8_t)l };
    }
    for (int i = 0; i < n; i++) {                            /* those that are longer */
        int l = len[i] - begun - bits;
        if (l <= 0 || (begun && code[i] >> (len[i] - begun) != begin)) continue;
        const uint32_t head = code[i] >> l, here = head & (uint32_t)(size - 1);
        if (v->t[at + (int)here].len) continue;
        for (int j = i + 1; j < n; j++) { const int m = len[j] - begun - bits; if (m > l && code[j] >> m == head) l = m; }
        if (l > BITS) l = BITS;
        const int on = vlc_table(v, l, head, begun + bits, code, len, n);
        if (on < 0) return -1;
        v->t[at + (int)here] = (look_t){ (int16_t)on, (int8_t)-l };
    }
    return at;
}
static bool vlc_make(vlc_t *v, const uint32_t *code, const uint8_t *len, int n) { return vlc_table(v, BITS, 0, 0, code, len, n) == 0; }
static void vlc_free(vlc_t *v) { big_free(v->t); *v = (vlc_t){ 0 }; }
static inline int vlc_get(bits_t *g, const vlc_t *v)         /* -1: no such code */
{
    const look_t *t = v->t;
    for (int bits = BITS;;) {
        const look_t l = t[peek(g) >> (32 - bits)];
        if (l.len > 0) { skip(g, l.len); return l.sym; }
        if (!l.len) return -1;
        skip(g, bits);
        t = v->t + l.sym;
        bits = -l.len;
    }
}

/* ---- the inverse MDCT: n numbers to 2n, by a complex FFT of n/2 ---- */
typedef struct { float re, im; } cpx_t;
typedef struct { int bits; float *turn; uint16_t *rev; } mdct_t;     /* turn: cosines, then sines */
static bool mdct_make(mdct_t *m, int bits, double scale)
{
    const int n4 = 1 << (bits - 1);
    m->bits = bits;
    m->turn = big((size_t)n4 * 2 * sizeof(float));
    m->rev = big((size_t)n4 * sizeof(uint16_t));
    if (!m->turn || !m->rev) return false;
    const double s = sqrt(scale);
    for (int i = 0; i < n4; i++) {
        const double a = 2 * PI * (i + 0.125) / (4 * n4);
        m->turn[i] = (float)(-cos(a) * s);
        m->turn[n4 + i] = (float)(-sin(a) * s);
        int r = 0;
        for (int b = 0; b < bits - 1; b++) r |= (i >> b & 1) << (bits - 2 - b);
        m->rev[i] = (uint16_t)r;
    }
    return true;
}
static void mdct_free(mdct_t *m) { big_free(m->turn); big_free(m->rev); *m = (mdct_t){ 0 }; }
/* wave: cos and sin of a circle in WAVE steps, a quarter of it further on */
#define WAVE (BLOCK_MAX_SIZE / 2)
static void fft(cpx_t *z, int n, const float *wave)
{
    for (int i = 0; i < n; i += 4) {
        const cpx_t a = z[i], b = z[i + 1], c = z[i + 2], d = z[i + 3];
        const cpx_t p = { a.re + b.re, a.im + b.im }, q = { a.re - b.re, a.im - b.im }, r = { c.re + d.re, c.im + d.im }, s = { c.re - d.re, c.im - d.im };
        z[i]     = (cpx_t){ p.re + r.re, p.im + r.im };
        z[i + 2] = (cpx_t){ p.re - r.re, p.im - r.im };
        z[i + 1] = (cpx_t){ q.re - s.im, q.im + s.re };
        z[i + 3] = (cpx_t){ q.re + s.im, q.im - s.re };
    }
    for (int half = 4; half < n; half *= 2) {
        const int step = WAVE / (2 * half);
        for (int i = 0; i < n; i += 2 * half) {
            cpx_t *a = z + i, *b = a + half;
            for (int k = 0; k < half; k++) {
                const float wi = wave[k * step], wr = wave[k * step + WAVE / 4];
                const float re = b[k].re * wr - b[k].im * wi, im = b[k].re * wi + b[k].im * wr;
                b[k].re = a[k].re - re;
                b[k].im = a[k].im - im;
                a[k].re += re;
                a[k].im += im;
            }
        }
    }
}
static void mdct_back(const mdct_t *m, const float *wave, float *out, const float *in)
{
    const int n2 = 1 << m->bits, n4 = n2 / 2, n8 = n4 / 2;
    const float *c = m->turn, *s = c + n4;
    cpx_t *z = (cpx_t *)(void *)(out + n4);
    for (int k = 0; k < n4; k++) {
        const float a = in[n2 - 1 - 2 * k], b = in[2 * k];
        z[m->rev[k]] = (cpx_t){ a * c[k] - b * s[k], a * s[k] + b * c[k] };
    }
    fft(z, n4, wave);
    for (int k = 0; k < n8; k++) {
        const int l = n8 - k - 1, h = n8 + k;
        const cpx_t x = z[l], y = z[h];
        z[l].re = x.im * s[l] - x.re * c[l];
        z[h].im = x.im * c[l] + x.re * s[l];
        z[h].re = y.im * s[h] - y.re * c[h];
        z[l].im = y.im * c[h] + y.re * s[h];
    }
    for (int k = 0; k < n4; k++) {
        out[k] = -out[n2 - k - 1];
        out[2 * n2 - k - 1] = out[n2 + k];
    }
}

/* ---- the decoder ---- */
struct wma {
    int version, channels, rate, align;
    bits_t gb;
    bool use_bit_reservoir, use_variable_block_len, use_exp_vlc, use_noise_coding;
    int byte_offset_bits;
    vlc_t exp_vlc, hgain_vlc, coef_vlc[2];
    int exponent_sizes[BLOCK_NB_SIZES];
    uint16_t exponent_bands[BLOCK_NB_SIZES][25];
    int high_band_start[BLOCK_NB_SIZES];     ///< index of first coef in high band
    int coefs_start;                         ///< first coded coef
    int coefs_end[BLOCK_NB_SIZES];           ///< max number of coded coefficients
    int exponent_high_sizes[BLOCK_NB_SIZES];
    int exponent_high_bands[BLOCK_NB_SIZES][HIGH_BAND_MAX_SIZE];
    int high_band_coded[MAX_CHANNELS][HIGH_BAND_MAX_SIZE];
    int high_band_values[MAX_CHANNELS][HIGH_BAND_MAX_SIZE];
    uint16_t *run_table[2], *level_table[2];
    int frame_len, frame_len_bits, nb_block_sizes;
    bool reset_block_lengths;
    int block_len_bits, next_block_len_bits, prev_block_len_bits, block_len, block_pos;
    bool ms_stereo, channel_coded[MAX_CHANNELS], exponents_initialized[MAX_CHANNELS];
    int exponents_bsize[MAX_CHANNELS];       ///< log2 ratio frame/exp. length
    float max_exponent[MAX_CHANNELS];
    float exponents[MAX_CHANNELS][BLOCK_MAX_SIZE];
    float coefs[MAX_CHANNELS][BLOCK_MAX_SIZE];
    int16_t coefs1[MAX_CHANNELS][BLOCK_MAX_SIZE];
    float output[BLOCK_MAX_SIZE * 2];
    float frame_out[MAX_CHANNELS][BLOCK_MAX_SIZE * 2];       /* one frame, and the half of the last block that the next one is added to */
    int16_t pcm[BLOCK_MAX_SIZE * MAX_CHANNELS];
    mdct_t mdct[BLOCK_NB_SIZES];
    float *windows[BLOCK_NB_SIZES];
    float wave[WAVE + WAVE / 4];
    uint8_t *last;                           /* the frame that goes on in the next block; last_len bytes, the first last_bitoffset bits aren't its */
    int last_bitoffset, last_len;
    const uint8_t *block;                    /* the caller's, while frames of it are left */
    int left;
    bool lost, bad, hole;                    /* the rest of it can't be read; something in it couldn't; the frame that goes on in the next one is lost */
    float *noise_table;                      /* these two only where they are used */
    int noise_index;
    float noise_mult;
    struct { float cos[BLOCK_MAX_SIZE], pow_e[256], pow_m1[1 << LSP_POW_BITS], pow_m2[1 << LSP_POW_BITS]; } *lsp;
};

static uint32_t le16(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return le16(p) | le16(p + 2) << 16; }
static int log2i(uint32_t v) { int n = 0; while (v >>= 1) n++; return n; }
static int frame_bits(int rate, int version) { return rate <= 16000 ? 9 : rate <= 22050 || (rate <= 32000 && version == 1) ? 10 : 11; }

static int version_of(const uint8_t *f) { return (int)le16(f) - 0x15F; }
static uint32_t flags_of(const uint8_t *f) { return version_of(f) == 1 ? le16(f + 20) : le16(f + 22); }
bool wma_known(const uint8_t *f, size_t len)
{
    if (len < 18) return false;
    const int v = version_of(f);
    const uint32_t ch = le16(f + 2), rate = le32(f + 4), bytes = le32(f + 8), align = le16(f + 12), more = le16(f + 16);
    return (v == 1 || v == 2) && ch >= 1 && ch <= MAX_CHANNELS && rate >= 8000 && rate <= 48000 && bytes >= 100 && bytes <= 200000 && align >= 8 && more >= (v == 1 ? 4u : 6u) &&
           len >= 18 + (v == 1 ? 4u : 6u);
}
int wma_frame_len(const uint8_t *f) { return 1 << frame_bits((int)le32(f + 4), version_of(f)); }
int wma_block_frames(const uint8_t *f, const uint8_t *b, size_t len, bool first)
{
    if (!len) return 0;
    if (!(flags_of(f) & 2)) return 1;
    const int n = (b[0] & 15) - first;
    return n > 0 ? n : 0;
}

static bool coef_make(wma_t *s, int which, const CoefVLCTable *t)
{
    const int n = t->n;
    if (!vlc_make(&s->coef_vlc[which], t->huffcodes, t->huffbits, n)) return false;
    uint16_t *run = s->run_table[which] = big((size_t)n * sizeof *run), *lev = s->level_table[which] = big((size_t)n * sizeof *lev);
    if (!run || !lev) return false;
    for (int i = 2, level = 1, k = 0; i < n; level++)
        for (int j = 0, l = t->levels[k++]; j < l && i < n; j++, i++) { run[i] = (uint16_t)j; lev[i] = (uint16_t)level; }
    return true;
}

static void lsp_tables(wma_t *s)
{
    const double wdel = PI / s->frame_len;
    for (int i = 0; i < s->frame_len; i++) s->lsp->cos[i] = (float)(2 * cos(wdel * i));
    for (int i = 0; i < 256; i++) s->lsp->pow_e[i] = exp2f((float)(i - 126) * -0.25f);
    float b = 1;
    for (int i = (1 << LSP_POW_BITS) - 1; i >= 0; i--) {
        const float a = (float)(1 / sqrt(sqrt(((1 << LSP_POW_BITS) + i) * (0.5 / (1 << LSP_POW_BITS)))));
        s->lsp->pow_m1[i] = 2 * a - b;
        s->lsp->pow_m2[i] = b - a;
        b = a;
    }
}

static void bands(wma_t *s, float high_freq)
{
    s->coefs_start = s->version == 1 ? 3 : 0;
    for (int k = 0; k < s->nb_block_sizes; k++) {
        const int block_len = s->frame_len >> k, b = s->rate;
        int n = 0, pos, lpos = 0;
        const uint8_t *table = NULL;
        const int a = s->frame_len_bits - BLOCK_MIN_BITS - k;
        if (s->version == 2 && a < 3) table = b >= 44100 ? exponent_band_44100[a] : b >= 32000 ? exponent_band_32000[a] : b >= 22050 ? exponent_band_22050[a] : NULL;
        if (table) {
            n = *table++;
            for (int i = 0; i < n; i++) s->exponent_bands[k][i] = table[i];
        } else {
            for (int i = 0; i < 25; i++) {
                if (s->version == 1) pos = (block_len * 2 * critical_freqs[i] + (b >> 1)) / b;
                else pos = (block_len * 2 * critical_freqs[i] + (b << 1)) / (4 * b) * 4;
                if (pos > block_len) pos = block_len;
                if (s->version == 1 || pos > lpos) s->exponent_bands[k][n++] = (uint16_t)(pos - lpos);
                if (pos >= block_len) break;
                lpos = pos;
            }
        }
        s->exponent_sizes[k] = n;
        s->coefs_end[k] = (s->frame_len - s->frame_len * 9 / 100) >> k;
        s->high_band_start[k] = (int)((float)(block_len * 2) * high_freq / (float)b + 0.5f);
        int j = 0;
        pos = 0;
        for (int i = 0; i < n; i++) {
            int start = pos, end = pos += s->exponent_bands[k][i];
            if (start < s->high_band_start[k]) start = s->high_band_start[k];
            if (end > s->coefs_end[k]) end = s->coefs_end[k];
            if (end > start) s->exponent_high_bands[k][j++] = end - start;
        }
        s->exponent_high_sizes[k] = j;
    }
}

wma_t *wma_open(const uint8_t *f, size_t len)
{
    if (!wma_known(f, len)) return NULL;
    wma_t *s = big(sizeof *s);
    if (!s) return NULL;
    s->version = version_of(f);
    s->channels = (int)le16(f + 2);
    s->rate = (int)le32(f + 4);
    s->align = (int)le16(f + 12);
    const uint32_t flags2 = flags_of(f);
    const float bit_rate = (float)(le32(f + 8) * 8);
    s->use_exp_vlc = flags2 & 1;
    s->use_bit_reservoir = flags2 & 2;
    s->use_variable_block_len = flags2 & 4;
    if (s->version == 2 && le16(f + 16) >= 8 && flags2 == 0xd) s->use_variable_block_len = false;       /* FFmpeg's issue 1503 */
    s->max_exponent[0] = s->max_exponent[1] = 1;

    s->frame_len_bits = frame_bits(s->rate, s->version);
    s->next_block_len_bits = s->prev_block_len_bits = s->block_len_bits = s->frame_len_bits;
    s->frame_len = 1 << s->frame_len_bits;
    s->nb_block_sizes = 1;
    if (s->use_variable_block_len) {
        int nb = (int)(flags2 >> 3 & 3) + 1;
        if (bit_rate / (float)s->channels >= 32000) nb += 2;
        const int nb_max = s->frame_len_bits - BLOCK_MIN_BITS;
        s->nb_block_sizes = (nb > nb_max ? nb_max : nb) + 1;
    }

    /* init rate dependent parameters. In version 2 the rates are normalized */
    s->use_noise_coding = true;
    float high = (float)s->rate * 0.5f;
    int r = s->rate;
    if (s->version == 2) r = r >= 44100 ? 44100 : r >= 22050 ? 22050 : r >= 16000 ? 16000 : r >= 11025 ? 11025 : 8000;
    const float bps = bit_rate / (float)(s->channels * s->rate), bps1 = s->channels == 2 ? bps * 1.6f : bps;
    s->byte_offset_bits = log2i((uint32_t)(int)(bps * (float)s->frame_len / 8.0f + 0.5f)) + 2;
    if (r == 44100) {
        if (bps1 >= 0.61f) s->use_noise_coding = false; else high *= 0.4f;
    } else if (r == 22050) {
        if (bps1 >= 1.16f) s->use_noise_coding = false; else high *= bps1 >= 0.72f ? 0.7f : 0.6f;
    } else if (r == 16000) {
        high *= bps > 0.5f ? 0.5f : 0.3f;
    } else if (r == 11025) {
        high *= 0.7f;
    } else if (r == 8000) {
        if (bps <= 0.625f) high *= 0.5f; else if (bps > 0.75f) s->use_noise_coding = false; else high *= 0.65f;
    } else {
        high *= bps >= 0.8f ? 0.75f : bps >= 0.6f ? 0.6f : 0.5f;
    }
    bands(s, high);

    bool ok = s->byte_offset_bits + 3 <= 25 && (s->last = big(SUPER_MAX)) != NULL;
    for (int i = 0; i < WAVE + WAVE / 4; i++) s->wave[i] = (float)sin(2 * PI * i / WAVE);
    for (int i = 0; ok && i < s->nb_block_sizes; i++) {
        const int n = s->frame_len >> i;
        ok = mdct_make(&s->mdct[i], s->frame_len_bits - i, 1.0) && (s->windows[i] = big((size_t)n * sizeof(float)));
        for (int k = 0; ok && k < n; k++) s->windows[i][k] = (float)sin((k + 0.5) * PI / (2 * n));
    }
    if (ok && s->use_noise_coding && (ok = (s->noise_table = big(NOISE_TAB_SIZE * sizeof(float))) != NULL)) {
        s->noise_mult = s->use_exp_vlc ? 0.02f : 0.04f;
        uint32_t seed = 1, code[COUNT(ff_wma_hgain_hufftab)], next = 0;
        const float norm = (float)(1.0 / (float)(1LL << 31) * sqrt(3) * s->noise_mult);
        for (int i = 0; i < NOISE_TAB_SIZE; i++) {
            seed = seed * 314159 + 1;
            s->noise_table[i] = (float)(int32_t)seed * norm;
        }
        uint32_t sorted[COUNT(code)];
        uint8_t bits[COUNT(code)] = { 0 };                   /* the table has only their lengths, in the codes' order: first what each is worth, then how long it is */
        for (int i = 0; i < COUNT(code); i++) { const int l = ff_wma_hgain_hufftab[i][1]; sorted[i] = next >> (32 - l); next += 1u << (32 - l); }
        for (int i = 0; i < COUNT(code); i++) code[ff_wma_hgain_hufftab[i][0] % COUNT(code)] = sorted[i], bits[ff_wma_hgain_hufftab[i][0] % COUNT(code)] = ff_wma_hgain_hufftab[i][1];
        ok = vlc_make(&s->hgain_vlc, code, bits, COUNT(code));
    }
    if (ok && s->use_exp_vlc) ok = vlc_make(&s->exp_vlc, exp_code, exp_bits, COUNT(exp_code));
    else if (ok && (ok = (s->lsp = big(sizeof *s->lsp)) != NULL)) lsp_tables(s);

    int t = 2;
    if (s->rate >= 32000) t = bps1 < 0.72f ? 0 : bps1 < 1.16f ? 1 : 2;
    ok = ok && coef_make(s, 0, &coef_vlcs[t * 2]) && coef_make(s, 1, &coef_vlcs[t * 2 + 1]);
    if (!ok) { wma_close(s); return NULL; }
    wma_reset(s);
    s->reset_block_lengths = true;
    return s;
}

void wma_close(wma_t *s)
{
    if (!s) return;
    for (int i = 0; i < BLOCK_NB_SIZES; i++) { mdct_free(&s->mdct[i]); big_free(s->windows[i]); }
    for (int i = 0; i < 2; i++) { vlc_free(&s->coef_vlc[i]); big_free(s->run_table[i]); big_free(s->level_table[i]); }
    vlc_free(&s->exp_vlc);
    vlc_free(&s->hgain_vlc);
    big_free(s->noise_table);
    big_free(s->lsp);
    big_free(s->last);
    big_free(s);
}

void wma_reset(wma_t *s)
{
    s->last_bitoffset = s->last_len = s->left = 0;
    s->hole = false;
    /* Without the reservoir only the very first block says all three lengths. Behind a jump: most likely they are long ones */
    s->reset_block_lengths = s->use_bit_reservoir;
    s->next_block_len_bits = s->block_len_bits = s->frame_len_bits;
    s->exponents_initialized[0] = s->exponents_initialized[1] = false;
    memset(s->frame_out, 0, sizeof s->frame_out);
}

/**
 * compute x^-0.25 with an exponent and mantissa table. We use linear
 * interpolation to reduce the mantissa table size at a small speed
 * expense (linear interpolation approximately doubles the number of
 * bits of precision).
 */
static inline float pow_m1_4(const wma_t *s, float x)
{
    union { float f; uint32_t v; } u = { .f = x }, t;
    const uint32_t e = u.v >> 23 & 255, m = u.v >> (23 - LSP_POW_BITS) & ((1 << LSP_POW_BITS) - 1);
    t.v = (u.v << LSP_POW_BITS & ((1u << 23) - 1)) | 127u << 23;       /* interpolation scale: 1 <= t < 2 */
    return s->lsp->pow_e[e] * (s->lsp->pow_m1[m] + s->lsp->pow_m2[m] * t.f);
}

/* decode exponents coded with LSP coefficients (same idea as Vorbis) */
static void decode_exp_lsp(wma_t *s, int ch)
{
    float lsp[NB_LSP_COEFS], val_max = 0, *out = s->exponents[ch];
    for (int i = 0; i < NB_LSP_COEFS; i++) lsp[i] = ff_wma_lsp_codebook[i][get(&s->gb, i == 0 || i >= 8 ? 3 : 4)];
    for (int i = 0; i < s->block_len; i++) {
        float p = 0.5f, q = 0.5f;
        const float w = s->lsp->cos[i];
        for (int j = 1; j < NB_LSP_COEFS; j += 2) {
            q *= w - lsp[j - 1];
            p *= w - lsp[j];
        }
        p *= p * (2.0f - w);
        q *= q * (2.0f + w);
        const float v = pow_m1_4(s, p + q);
        if (v > val_max) val_max = v;
        out[i] = v;
    }
    s->max_exponent[ch] = val_max;
}

/* decode exponents coded with VLC codes */
static bool decode_exp_vlc(wma_t *s, int ch)
{
    const int k = s->version == 1 ? 0 : s->frame_len_bits - s->block_len_bits;
    float *q = s->exponents[ch], *const end = q + s->block_len, max_scale = 0;
    int last_exp = 36, i = 0;
    if (s->version == 1) {
        last_exp = (int)get(&s->gb, 5) + 10;
        max_scale = pow_tab[60 + last_exp];
        for (int n = s->exponent_bands[k][i++]; n > 0 && q < end; n--) *q++ = max_scale;
    }
    for (; q < end && i < s->exponent_sizes[k]; i++) {
        const int code = vlc_get(&s->gb, &s->exp_vlc);
        if (code < 0) return false;
        last_exp += code - 60;                               /* NOTE: this offset is the same as MPEG-4 AAC! */
        if (last_exp < -60 || last_exp + 60 >= COUNT(pow_tab)) return false;
        const float v = pow_tab[60 + last_exp];
        if (v > max_scale) max_scale = v;
        for (int n = s->exponent_bands[k][i]; n > 0 && q < end; n--) *q++ = v;
    }
    while (q < end) *q++ = 0;
    s->max_exponent[ch] = max_scale;
    return true;
}

/* Run and level of each number that isn't 0 */
static bool decode_coefs(wma_t *s, int which, int16_t *ptr, int num, int coef_nb_bits)
{
    const uint16_t *run = s->run_table[which], *lev = s->level_table[which];
    bits_t g = s->gb;
    int at = 0;
    for (; at < num; at++) {
        const int code = vlc_get(&g, &s->coef_vlc[which]);
        int level;
        if (code > 1) {
            at += run[code];
            level = lev[code];
        } else if (code == 1) {
            break;                                           /* EOB */
        } else if (!code) {                                  /* escape */
            level = (int)get(&g, coef_nb_bits);
            at += (int)get(&g, s->frame_len_bits);
        } else {
            return false;
        }
        if (!get1(&g)) level = -level;
        ptr[at & (s->block_len - 1)] = (int16_t)level;
    }
    s->gb = g;
    return at <= num;                                        /* NOTE: EOB can be omitted */
}

/* Apply MDCT window and add into output. We ensure that when the windows overlap their squared sum is always 1 (MDCT reconstruction rule). */
static void window(wma_t *s, float *out)
{
    const float *in = s->output, *w;
    int len = s->block_len, n = 0;
    if (s->block_len_bits > s->prev_block_len_bits) { len = 1 << s->prev_block_len_bits; n = (s->block_len - len) / 2; }
    w = s->windows[s->frame_len_bits - (n ? s->prev_block_len_bits : s->block_len_bits)];
    for (int i = 0; i < len; i++) out[n + i] += in[n + i] * w[i];
    if (n) memcpy(out + n + len, in + n + len, (size_t)n * sizeof(float));

    out += s->block_len;
    in += s->block_len;
    len = s->block_len;
    n = 0;
    if (s->block_len_bits > s->next_block_len_bits) { len = 1 << s->next_block_len_bits; n = (s->block_len - len) / 2; }
    w = s->windows[s->frame_len_bits - (n ? s->next_block_len_bits : s->block_len_bits)];
    if (n) memcpy(out, in, (size_t)n * sizeof(float));
    for (int i = 0; i < len; i++) out[n + i] = in[n + i] * w[len - 1 - i];
    if (n) memset(out + n + len, 0, (size_t)n * sizeof(float));
}

static float noise(wma_t *s) { const float v = s->noise_table[s->noise_index]; s->noise_index = (s->noise_index + 1) & (NOISE_TAB_SIZE - 1); return v; }

/* From what is coded to what goes into the inverse MDCT */
static void dequant(wma_t *s, int ch, int bsize, int nb, int total_gain, float mdct_norm)
{
    const int esize = s->exponents_bsize[ch];
    const int16_t *coefs1 = s->coefs1[ch];
    const float *ex = s->exponents[ch];
    float *coefs = s->coefs[ch], mult = powf(10, (float)total_gain * 0.05f) / s->max_exponent[ch] * mdct_norm, mult1;
    if (!s->use_noise_coding) {
        for (int i = 0; i < s->coefs_start; i++) *coefs++ = 0;
        if (bsize == esize) for (int i = 0; i < nb; i++) *coefs++ = (float)coefs1[i] * ex[i] * mult;
        else for (int i = 0; i < nb; i++) *coefs++ = (float)coefs1[i] * ex[i << bsize >> esize] * mult;
        while (coefs < s->coefs[ch] + s->block_len) *coefs++ = 0;
        return;
    }
    float exp_power[HIGH_BAND_MAX_SIZE] = { 0 };
    /* very low freqs : noise */
    for (int i = 0; i < s->coefs_start; i++) *coefs++ = noise(s) * ex[i << bsize >> esize] * mult;
    /* compute power of high bands */
    const int n1 = s->exponent_high_sizes[bsize];
    int last_high_band = 0;
    ex = s->exponents[ch] + (s->high_band_start[bsize] << bsize >> esize);
    for (int j = 0; j < n1; j++) {
        const int n = s->exponent_high_bands[bsize][j];
        if (s->high_band_coded[ch][j]) {
            float e2 = 0;
            for (int i = 0; i < n; i++) { const float v = ex[i << bsize >> esize]; e2 += v * v; }
            exp_power[j] = e2 / (float)n;
            last_high_band = j;
        }
        ex += n << bsize >> esize;
    }
    /* main freqs and high freqs */
    ex = s->exponents[ch] + (s->coefs_start << bsize >> esize);
    for (int j = -1; j < n1; j++) {
        const int n = j < 0 ? s->high_band_start[bsize] - s->coefs_start : s->exponent_high_bands[bsize][j];
        if (j >= 0 && s->high_band_coded[ch][j]) {           /* use noise with specified power */
            mult1 = sqrtf(exp_power[j] / exp_power[last_high_band]) * powf(10, (float)s->high_band_values[ch][j] * 0.05f);
            mult1 = mult1 / (s->max_exponent[ch] * s->noise_mult) * mdct_norm;
            for (int i = 0; i < n; i++) *coefs++ = noise(s) * ex[i << bsize >> esize] * mult1;
        } else {                                             /* coded values + small noise */
            for (int i = 0; i < n; i++) *coefs++ = ((float)*coefs1++ + noise(s)) * ex[i << bsize >> esize] * mult;
        }
        ex += n << bsize >> esize;
    }
    /* very high freqs : noise */
    const int n = s->block_len - s->coefs_end[bsize];
    const long back = ex - s->exponents[ch] - ((1 << bsize) + (1 << esize) - 1) / (1 << esize);
    mult1 = back >= 0 ? mult * s->exponents[ch][back] : 0;
    for (int i = 0; i < n; i++) *coefs++ = noise(s) * mult1;
}

static int gain_bits(int total_gain) { return total_gain < 15 ? 13 : total_gain < 32 ? 12 : total_gain < 40 ? 11 : total_gain < 45 ? 10 : 9; }

/* The lengths of the block before this one, of this one and of the next. false: damaged */
static bool lengths(wma_t *s)
{
    if (!s->use_variable_block_len) {
        s->next_block_len_bits = s->prev_block_len_bits = s->block_len_bits = s->frame_len_bits;
        return true;
    }
    const int n = log2i((uint32_t)(s->nb_block_sizes - 1)) + 1;
    int v[3], from = 2;
    if (s->reset_block_lengths) from = 0;
    for (int i = from; i < 3; i++) if ((v[i] = (int)get(&s->gb, n)) >= s->nb_block_sizes) return false;
    s->prev_block_len_bits = from ? s->block_len_bits : s->frame_len_bits - v[0];
    s->block_len_bits = from ? s->next_block_len_bits : s->frame_len_bits - v[1];
    s->next_block_len_bits = s->frame_len_bits - v[2];
    s->reset_block_lengths = false;
    return true;
}

/* 0: go on, 1: that was the last block of the frame, -1: damaged */
static int decode_block(wma_t *s)
{
    const int channels = s->channels;
    int nb_coefs[MAX_CHANNELS];
    if (!lengths(s)) return -1;
    s->block_len = 1 << s->block_len_bits;
    if (s->block_pos + s->block_len > s->frame_len) return -1;
    if (channels == 2) s->ms_stereo = get1(&s->gb);
    bool any = false;
    for (int ch = 0; ch < channels; ch++) any |= s->channel_coded[ch] = get1(&s->gb);
    const int bsize = s->frame_len_bits - s->block_len_bits;

    if (any) {
        int total_gain = 1;
        for (uint32_t a = 127; a == 127;) {
            if (bits_left(&s->gb) < 7) return -1;
            total_gain += (int)(a = get(&s->gb, 7));
        }
        for (int ch = 0; ch < channels; ch++) nb_coefs[ch] = s->coefs_end[bsize] - s->coefs_start;
        if (s->use_noise_coding) {
            const int n = s->exponent_high_sizes[bsize];
            for (int ch = 0; ch < channels; ch++) {
                if (!s->channel_coded[ch]) continue;
                for (int i = 0; i < n; i++) if ((s->high_band_coded[ch][i] = (int)get1(&s->gb))) nb_coefs[ch] -= s->exponent_high_bands[bsize][i];
            }
            for (int ch = 0; ch < channels; ch++) {
                if (!s->channel_coded[ch]) continue;
                bool first = true;
                int val = 0;
                for (int i = 0; i < n; i++) {
                    if (!s->high_band_coded[ch][i]) continue;
                    if (first) val = (int)get(&s->gb, 7) - 19;
                    else { const int c = vlc_get(&s->gb, &s->hgain_vlc); if (c < 0) return -1; val += c - 18; }
                    first = false;
                    s->high_band_values[ch][i] = val;
                }
            }
        }
        /* exponents can be reused in short blocks. */
        if (s->block_len_bits == s->frame_len_bits || get1(&s->gb))
            for (int ch = 0; ch < channels; ch++) {
                if (!s->channel_coded[ch]) continue;
                if (!s->use_exp_vlc) decode_exp_lsp(s, ch);
                else if (!decode_exp_vlc(s, ch)) return -1;
                s->exponents_bsize[ch] = bsize;
                s->exponents_initialized[ch] = true;
            }
        for (int ch = 0; ch < channels; ch++) if (s->channel_coded[ch] && !s->exponents_initialized[ch]) return -1;

        for (int ch = 0; ch < channels; ch++) {
            if (s->channel_coded[ch]) {
                memset(s->coefs1[ch], 0, (size_t)s->block_len * sizeof s->coefs1[ch][0]);
                /* special VLC tables are used for ms stereo because there is potentially less energy there */
                if (!decode_coefs(s, ch == 1 && s->ms_stereo, s->coefs1[ch], nb_coefs[ch], gain_bits(total_gain))) return -1;
            }
            if (s->version == 1 && channels >= 2) skip(&s->gb, (int)(-s->gb.at & 7));
        }

        float mdct_norm = 1.0f / (float)(s->block_len / 2);
        if (s->version == 1) mdct_norm *= sqrtf((float)(s->block_len / 2));
        for (int ch = 0; ch < channels; ch++) if (s->channel_coded[ch]) dequant(s, ch, bsize, nb_coefs[ch], total_gain, mdct_norm);
        if (s->ms_stereo && s->channel_coded[1]) {
            /* nominal case for ms stereo: we do it before mdct */
            if (!s->channel_coded[0]) { memset(s->coefs[0], 0, (size_t)s->block_len * sizeof(float)); s->channel_coded[0] = true; }
            for (int i = 0; i < s->block_len; i++) {
                const float a = s->coefs[0][i], b = s->coefs[1][i];
                s->coefs[0][i] = a + b;
                s->coefs[1][i] = a - b;
            }
        }
    }

    for (int ch = 0; ch < channels; ch++) {
        if (s->channel_coded[ch]) mdct_back(&s->mdct[bsize], s->wave, s->output, s->coefs[ch]);
        else if (!(s->ms_stereo && ch == 1)) memset(s->output, 0, sizeof s->output);      /* the side is silent: both sound like the middle */
        window(s, &s->frame_out[ch][s->frame_len / 2 + s->block_pos - s->block_len / 2]);
    }
    s->block_pos += s->block_len;
    return s->block_pos >= s->frame_len;
}

static int16_t to16(float v) { return v >= 32767 ? 32767 : v > -32768 ? (int16_t)lrintf(v) : -32768; }
/* a frame of frame_len samples. false: damaged, and it is silent from there on */
static bool decode_frame(wma_t *s, wma_out_t out, void *ctx)
{
    const int len = s->frame_len;
    int r = 0;
    s->block_pos = 0;
    while (!r) r = decode_block(s);
    if (r < 0) {
        for (int ch = 0; ch < s->channels; ch++) memset(s->frame_out[ch] + len / 2 + s->block_pos, 0, (size_t)(2 * len - len / 2 - s->block_pos) * sizeof(float));
        s->reset_block_lengths = s->use_bit_reservoir;
        s->next_block_len_bits = s->block_len_bits = s->frame_len_bits;
    }
    for (int ch = 0; ch < s->channels; ch++) {
        float *f = s->frame_out[ch];
        int16_t *o = s->pcm + ch;
        for (int i = 0; i < len; i++, o += s->channels) *o = to16(f[i]);
        memcpy(f, f + len, (size_t)len * sizeof *f);
    }
    out(ctx, s->pcm, (size_t)len, (uint8_t)s->channels);
    return r > 0;
}

static void quiet(wma_t *s, int frames, wma_out_t out, void *ctx)
{
    memset(s->frame_out, 0, sizeof s->frame_out);
    for (; frames > 0; frames--) {
        memset(s->pcm, 0, sizeof s->pcm);
        out(ctx, s->pcm, (size_t)s->frame_len, (uint8_t)s->channels);
    }
}

/* All of its frames are out: what is behind them begins the next one */
static int block_end(wma_t *s)
{
    if (!s->lost) {
        s->last_bitoffset = (int)(s->gb.at & 7);
        s->last_len = s->align - (int)(s->gb.at >> 3);
        memcpy(s->last, s->block + (s->gb.at >> 3), (size_t)s->last_len);
    }
    s->hole = s->lost;
    return s->bad ? -1 : 0;
}
int wma_next(wma_t *s, wma_out_t out, void *ctx)
{
    if (!s->left) return 0;
    s->left--;
    if (s->lost) quiet(s, 1, out, ctx);
    else if (!decode_frame(s, out, ctx)) { s->last_len = 0; s->lost = s->bad = true; }
    return s->left ? 1 : block_end(s);
}
int wma_begin(wma_t *s, const uint8_t *buf, size_t size, wma_out_t out, void *ctx)
{
    s->left = 0;
    s->bad = s->lost = false;
    if ((int)size < s->align) return -1;
    const int len = s->align;
    if (!s->use_bit_reservoir) {                             /* single frame decode */
        bits_of(&s->gb, buf, (uint32_t)len * 8);
        return decode_frame(s, out, ctx) ? 0 : -1;
    }
    const bool hole = s->hole;
    if (hole && !(buf[0] & 15)) return 0;                    /* more of the lost one */
    const int left = (buf[0] & 15) - (s->last_len <= 0 && !hole);
    if (left <= 0) {                                         /* all of it belongs to a frame that ends in a later one */
        if (left < 0 || len < 2 || s->last_len + len - 1 > SUPER_MAX) { s->hole = s->last_len > 0; s->last_len = 0; return -1; }
        memcpy(s->last + s->last_len, buf + 1, (size_t)len - 1);
        s->last_len += len - 1;
        return 0;
    }
    s->block = buf;
    s->left = left;
    bits_of(&s->gb, buf, (uint32_t)len * 8);
    skip(&s->gb, 8);
    const int bit_offset = (int)get(&s->gb, s->byte_offset_bits + 3), pos = 8 + s->byte_offset_bits + 3 + bit_offset;
    if (bit_offset > bits_left(&s->gb) || (s->last_len > 0 && s->last_len + ((bit_offset + 7) >> 3) > SUPER_MAX)) {
        s->last_len = 0;
        s->lost = s->bad = true;
        return wma_next(s, out, ctx);
    }
    const bool joint = s->last_len > 0;
    if (joint) {                                             /* this frame is stored in the last block and in the current one */
        uint8_t *q = s->last + s->last_len;
        int n = bit_offset;
        for (; n > 7; n -= 8) *q++ = (uint8_t)get(&s->gb, 8);
        if (n > 0) *q++ = (uint8_t)(get(&s->gb, n) << (8 - n));
        bits_of(&s->gb, s->last, (uint32_t)(s->last_len * 8 + bit_offset));
        skip(&s->gb, s->last_bitoffset);
        s->bad = !decode_frame(s, out, ctx);
        s->left--;
    } else if (hole) {                                       /* or its beginning was lost: silence, so that the time stays right */
        quiet(s, 1, out, ctx);
        s->left--;
    }
    bits_of(&s->gb, buf, (uint32_t)len * 8);
    skip(&s->gb, pos);
    s->reset_block_lengths = true;
    if (!joint && !hole) return wma_next(s, out, ctx);
    return s->left ? 1 : block_end(s);
}
int wma_run(wma_t *s, const uint8_t *buf, size_t size, wma_out_t out, void *ctx)
{
    int rc = wma_begin(s, buf, size, out, ctx);
    while (rc > 0) rc = wma_next(s, out, ctx);
    return rc;
}
bool wma_more(const wma_t *s) { return s->left > 0; }
