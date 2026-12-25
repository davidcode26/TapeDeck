#include "audiofiles/flac_file.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

#define BLOCK     4096u                  /* frames */
#define HEAD_MIN  4096u                  /* the sound starts here at the earliest */
#define OUT_BYTES 32768u                 /* written at a time */
#define MAX_PART  5                      /* 2^5 Rice partitions of 128 */

/* ---- checksums ---------------------------------------------------------------------------------- */
static const uint16_t s_crc16[256] = {
    0x0000, 0x8005, 0x800F, 0x000A, 0x801B, 0x001E, 0x0014, 0x8011, 0x8033, 0x0036, 0x003C, 0x8039,
    0x0028, 0x802D, 0x8027, 0x0022, 0x8063, 0x0066, 0x006C, 0x8069, 0x0078, 0x807D, 0x8077, 0x0072,
    0x0050, 0x8055, 0x805F, 0x005A, 0x804B, 0x004E, 0x0044, 0x8041, 0x80C3, 0x00C6, 0x00CC, 0x80C9,
    0x00D8, 0x80DD, 0x80D7, 0x00D2, 0x00F0, 0x80F5, 0x80FF, 0x00FA, 0x80EB, 0x00EE, 0x00E4, 0x80E1,
    0x00A0, 0x80A5, 0x80AF, 0x00AA, 0x80BB, 0x00BE, 0x00B4, 0x80B1, 0x8093, 0x0096, 0x009C, 0x8099,
    0x0088, 0x808D, 0x8087, 0x0082, 0x8183, 0x0186, 0x018C, 0x8189, 0x0198, 0x819D, 0x8197, 0x0192,
    0x01B0, 0x81B5, 0x81BF, 0x01BA, 0x81AB, 0x01AE, 0x01A4, 0x81A1, 0x01E0, 0x81E5, 0x81EF, 0x01EA,
    0x81FB, 0x01FE, 0x01F4, 0x81F1, 0x81D3, 0x01D6, 0x01DC, 0x81D9, 0x01C8, 0x81CD, 0x81C7, 0x01C2,
    0x0140, 0x8145, 0x814F, 0x014A, 0x815B, 0x015E, 0x0154, 0x8151, 0x8173, 0x0176, 0x017C, 0x8179,
    0x0168, 0x816D, 0x8167, 0x0162, 0x8123, 0x0126, 0x012C, 0x8129, 0x0138, 0x813D, 0x8137, 0x0132,
    0x0110, 0x8115, 0x811F, 0x011A, 0x810B, 0x010E, 0x0104, 0x8101, 0x8303, 0x0306, 0x030C, 0x8309,
    0x0318, 0x831D, 0x8317, 0x0312, 0x0330, 0x8335, 0x833F, 0x033A, 0x832B, 0x032E, 0x0324, 0x8321,
    0x0360, 0x8365, 0x836F, 0x036A, 0x837B, 0x037E, 0x0374, 0x8371, 0x8353, 0x0356, 0x035C, 0x8359,
    0x0348, 0x834D, 0x8347, 0x0342, 0x03C0, 0x83C5, 0x83CF, 0x03CA, 0x83DB, 0x03DE, 0x03D4, 0x83D1,
    0x83F3, 0x03F6, 0x03FC, 0x83F9, 0x03E8, 0x83ED, 0x83E7, 0x03E2, 0x83A3, 0x03A6, 0x03AC, 0x83A9,
    0x03B8, 0x83BD, 0x83B7, 0x03B2, 0x0390, 0x8395, 0x839F, 0x039A, 0x838B, 0x038E, 0x0384, 0x8381,
    0x0280, 0x8285, 0x828F, 0x028A, 0x829B, 0x029E, 0x0294, 0x8291, 0x82B3, 0x02B6, 0x02BC, 0x82B9,
    0x02A8, 0x82AD, 0x82A7, 0x02A2, 0x82E3, 0x02E6, 0x02EC, 0x82E9, 0x02F8, 0x82FD, 0x82F7, 0x02F2,
    0x02D0, 0x82D5, 0x82DF, 0x02DA, 0x82CB, 0x02CE, 0x02C4, 0x82C1, 0x8243, 0x0246, 0x024C, 0x8249,
    0x0258, 0x825D, 0x8257, 0x0252, 0x0270, 0x8275, 0x827F, 0x027A, 0x826B, 0x026E, 0x0264, 0x8261,
    0x0220, 0x8225, 0x822F, 0x022A, 0x823B, 0x023E, 0x0234, 0x8231, 0x8213, 0x0216, 0x021C, 0x8219,
    0x0208, 0x820D, 0x8207, 0x0202,
};

static uint16_t crc16(uint16_t c, const uint8_t *p, size_t n)
{
    while (n--) c = (uint16_t)(c << 8 ^ s_crc16[(c >> 8 ^ *p++) & 0xFF]);
    return c;
}

static uint8_t crc8(const uint8_t *p, size_t n)
{
    unsigned c = 0;
    while (n--) {
        c ^= *p++;
        for (int b = 0; b < 8; b++) c = c & 0x80 ? (c << 1 ^ 0x07) & 0xFF : c << 1;
    }
    return (uint8_t)c;
}

static void b16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void b24(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 16); b16(p + 1, v); }
static void b32(uint8_t *p, uint32_t v) { b16(p, v >> 16); b16(p + 2, v); }
static void l32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static uint32_t g24(const uint8_t *p) { return (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2]; }

/* ==================================== writing ======================================================= */
struct flac_writer {
    bf_t     *f;
    char     *path;
    wav_fmt_t fmt;
    uint32_t  head;                      /* bytes before the sound */
    int32_t  *ch[FLAC_MAX_CH];           /* the block being filled */
    int32_t  *mid, *side;                /* of two channels */
    uint32_t  fill;
    uint32_t *res;                       /* what is left of a channel after prediction, sign in the lowest bit */
    uint8_t  *pkt;                       /* one FLAC frame */
    size_t    pkt_cap;
    uint8_t  *buf;                       /* for the card */
    size_t    buf_n;
    uint64_t  written, frames;           /* bytes in the file without buf; frames in whole blocks */
    uint32_t  number, min_pkt, max_pkt;
    bool      failed;
};

bool flac_can(const wav_fmt_t *m)
{
    return m->channels >= 1 && m->channels <= FLAC_MAX_CH && !m->is_float && (m->bits == 16 || m->bits == 24) && m->rate >= 1000 && m->rate <= 192000;
}

/* ---- bits ---- */
typedef struct { uint8_t *p; uint32_t acc; int n; } bits_t;       /* n < 8 bits wait in acc between calls */

static inline void put(bits_t *b, uint32_t v, int n)              /* n <= 24 */
{
    b->acc = b->acc << n | (v & ((1u << n) - 1));
    b->n += n;
    while (b->n >= 8) { b->n -= 8; *b->p++ = (uint8_t)(b->acc >> b->n); }
}
static inline void put32(bits_t *b, uint32_t v, int n)
{
    if (n > 16) { put(b, v >> 16, n - 16); n = 16; }
    put(b, v, n);
}
static inline void put_zeros(bits_t *b, uint32_t n)
{
    for (; n > 24; n -= 24) put(b, 0, 24);
    if (n) put(b, 0, (int)n);
}

/* ---- one channel ---- */
/* bits for n codes that add up to sum, at the best k: never too few */
static uint64_t rice_cost(uint64_t sum, uint32_t n, int *k_out)
{
    int k = 0;
    while (k < 30 && ((uint64_t)n << (k + 1)) < sum) k++;         /* about log2 of the mean */
    uint64_t best = UINT64_MAX;
    for (int t = k ? k - 1 : 0; t <= k + 1 && t <= 30; t++) {
        const uint64_t c = (uint64_t)n * (uint32_t)(t + 1) + (sum >> t);
        if (c < best) { best = c; *k_out = t; }
    }
    return best;
}

static inline uint32_t zz(int32_t v) { return (uint32_t)v << 1 ^ (uint32_t)(v >> 31); }

/* The predictor (0 to 4) that leaves least, and about how many bits that takes. Samples have at most 25 bits, so
 * the fourth difference fits in 32. */
static int pick_order(const int32_t *x, uint32_t n, uint64_t *cost)
{
    uint64_t s[5] = { 0 };
    int order = 0;
    if (n > 4) {
        int32_t l0 = x[3], l1 = x[3] - x[2], l2 = l1 - (x[2] - x[1]), l3 = l2 - (x[2] - 2 * x[1] + x[0]);
        for (uint32_t i = 4; i < n; i++) {
            const int32_t e0 = x[i], e1 = e0 - l0, e2 = e1 - l1, e3 = e2 - l2, e4 = e3 - l3;
            s[0] += (uint32_t)abs(e0); s[1] += (uint32_t)abs(e1); s[2] += (uint32_t)abs(e2); s[3] += (uint32_t)abs(e3); s[4] += (uint32_t)abs(e4);
            l0 = e0; l1 = e1; l2 = e2; l3 = e3;
        }
        for (int o = 1; o < 5; o++) if (s[o] < s[order]) order = o;
    } else for (uint32_t i = 0; i < n; i++) s[0] += (uint32_t)abs(x[i]);
    int k;
    *cost = rice_cost(2 * s[order], n, &k);
    return order;
}

static void residual(const int32_t *x, uint32_t n, int order, uint32_t *r)      /* r[i] belongs to x[i] */
{
    switch (order) {
    case 0: for (uint32_t i = 0; i < n; i++) r[i] = zz(x[i]); break;
    case 1: for (uint32_t i = 1; i < n; i++) r[i] = zz(x[i] - x[i - 1]); break;
    case 2: for (uint32_t i = 2; i < n; i++) r[i] = zz(x[i] - 2 * x[i - 1] + x[i - 2]); break;
    case 3: for (uint32_t i = 3; i < n; i++) r[i] = zz(x[i] - 3 * x[i - 1] + 3 * x[i - 2] - x[i - 3]); break;
    default: for (uint32_t i = 4; i < n; i++) r[i] = zz(x[i] - 4 * x[i - 1] + 6 * x[i - 2] - 4 * x[i - 3] + x[i - 4]); break;
    }
}

/* x is changed if its lowest bits are all zero */
static void subframe(bits_t *b, int32_t *x, uint32_t n, int bps, int order, uint32_t *r)
{
    uint32_t any = 0, diff = 0;
    for (uint32_t i = 0; i < n; i++) { any |= (uint32_t)x[i]; diff |= (uint32_t)(x[i] ^ x[0]); }
    if (!diff) { put(b, 0, 8); put32(b, (uint32_t)x[0], bps); return; }          /* silence, mostly */
    const int waste = __builtin_ctz(any);                                       /* 16 bits in a 24-bit stream */
    if (waste) { for (uint32_t i = 0; i < n; i++) x[i] >>= waste; bps -= waste; }

    residual(x, n, order, r);
    /* Rice partitions, from the finest up: halve their number while that costs less */
    int po = 0;
    while (po < MAX_PART && !(n >> po & 1) && (n >> (po + 1)) > (uint32_t)order) po++;
    uint64_t sum[1 << MAX_PART], best = UINT64_MAX;
    uint8_t k[1 << MAX_PART], bk[1 << MAX_PART];
    int bpo = 0, wide = 0;
    for (uint32_t p = 0, i = (uint32_t)order; p < 1u << po; p++) {
        sum[p] = 0;
        for (const uint32_t end = (p + 1) * (n >> po); i < end; i++) sum[p] += r[i];
    }
    for (;; po--) {
        uint64_t c = 0;
        int most = 0;
        for (uint32_t p = 0; p < 1u << po; p++) {
            int q = 0;
            c += 5 + rice_cost(sum[p], (n >> po) - (p ? 0 : (uint32_t)order), &q);
            k[p] = (uint8_t)q;
            if (q > most) most = q;
        }
        if (c < best) { best = c; bpo = po; wide = most > 14; memcpy(bk, k, sizeof bk); }
        if (!po) break;
        for (uint32_t p = 0; p < 1u << (po - 1); p++) sum[p] = sum[2 * p] + sum[2 * p + 1];
    }

    const bool plain = best + 6 + (uint32_t)(order * bps) >= (uint64_t)n * (uint32_t)bps;       /* noise */
    put(b, plain ? 1 : 8 | (uint32_t)order, 7);
    put(b, waste != 0, 1);
    if (waste) { put_zeros(b, (uint32_t)waste - 1); put(b, 1, 1); }
    if (plain) { for (uint32_t i = 0; i < n; i++) put32(b, (uint32_t)x[i], bps); return; }
    for (int i = 0; i < order; i++) put32(b, (uint32_t)x[i], bps);
    put(b, (uint32_t)wide, 2);
    put(b, (uint32_t)bpo, 4);
    for (uint32_t p = 0, i = (uint32_t)order; p < 1u << bpo; p++) {
        const int q = bk[p];
        put(b, (uint32_t)q, wide ? 5 : 4);
        for (const uint32_t end = (p + 1) * (n >> bpo); i < end; i++) {
            const uint32_t v = r[i], hi = v >> q;
            if (hi + 1 + (uint32_t)q <= 24) put(b, 1u << q | (v & ((1u << q) - 1)), (int)hi + 1 + q);
            else { put_zeros(b, hi); put(b, 1, 1); if (q) put32(b, v, q); }
        }
    }
}

/* ---- the file ---- */
static void to_card(flac_writer_t *w, const uint8_t *p, size_t n)
{
    while (n && !w->failed) {
        size_t t = OUT_BYTES - w->buf_n;
        if (t > n) t = n;
        memcpy(w->buf + w->buf_n, p, t);
        w->buf_n += t;
        p += t;
        n -= t;
        if (w->buf_n < OUT_BYTES) break;
        if (bf_write(w->f, w->buf, OUT_BYTES) != OUT_BYTES) w->failed = true;
        else { w->written += OUT_BYTES; w->buf_n = 0; }
    }
}

static size_t frame_head(uint8_t *h, const wav_fmt_t *m, uint32_t n, uint32_t number, int assign)
{
    static const uint32_t rates[] = { 0, 88200, 176400, 192000, 8000, 16000, 22050, 24000, 32000, 44100, 48000, 96000 };
    unsigned rc = 0;
    for (unsigned i = 1; i < 12; i++) if (rates[i] == m->rate) rc = i;
    if (!rc && m->rate % 1000 == 0) rc = 12; else if (!rc && m->rate <= 65535) rc = 13; else if (!rc && m->rate % 10 == 0) rc = 14;
    size_t at = 4;
    h[0] = 0xFF;
    h[1] = 0xF8;                                                  /* every block the same length */
    h[2] = (uint8_t)((n == BLOCK ? 12u : 7u) << 4 | rc);
    h[3] = (uint8_t)(assign << 4 | (m->bits == 16 ? 4 : 6) << 1);
    if (number < 0x80) h[at++] = (uint8_t)number;                 /* as UTF-8 does it, to 31 bits */
    else {
        int more = number < 0x800 ? 1 : number < 0x10000 ? 2 : number < 0x200000 ? 3 : number < 0x4000000 ? 4 : 5;
        h[at++] = (uint8_t)(0xFFu << (7 - more) | number >> (6 * more));
        while (more--) h[at++] = (uint8_t)(0x80 | (number >> (6 * more) & 0x3F));
    }
    if (n != BLOCK) { b16(h + at, n - 1); at += 2; }
    if (rc == 12) h[at++] = (uint8_t)(m->rate / 1000);
    if (rc == 13) { b16(h + at, m->rate); at += 2; }
    if (rc == 14) { b16(h + at, m->rate / 10); at += 2; }
    h[at] = crc8(h, at);
    return at + 1;
}

static void encode(flac_writer_t *w)
{
    const uint32_t n = w->fill;
    const int chs = w->fmt.channels, bps = w->fmt.bits;
    if (!n || w->failed) return;
    int32_t *x[FLAC_MAX_CH];
    int order[FLAC_MAX_CH], assign = chs - 1, wide = -1;         /* wide: the side channel needs a bit more */
    uint64_t c[4];
    for (int i = 0; i < chs; i++) { x[i] = w->ch[i]; order[i] = pick_order(x[i], n, &c[i & 1]); }
    if (chs == 2) {
        for (uint32_t i = 0; i < n; i++) { w->side[i] = x[0][i] - x[1][i]; w->mid[i] = (x[0][i] + x[1][i]) >> 1; }
        const int om = pick_order(w->mid, n, &c[2]), os = pick_order(w->side, n, &c[3]);
        const uint64_t lr = c[0] + c[1], ls = c[0] + c[3], rs = c[1] + c[3], ms = c[2] + c[3];
        if (ms < lr && ms <= ls && ms <= rs) { assign = 10; x[0] = w->mid; x[1] = w->side; order[0] = om; order[1] = os; wide = 1; }
        else if (ls < lr && ls <= rs) { assign = 8; x[1] = w->side; order[1] = os; wide = 1; }
        else if (rs < lr) { assign = 9; x[0] = w->side; order[0] = os; wide = 0; }
    }
    bits_t b = { .p = w->pkt + frame_head(w->pkt, &w->fmt, n, w->number, assign) };
    for (int i = 0; i < chs; i++) subframe(&b, x[i], n, bps + (i == wide), order[i], w->res);
    if (b.n) put(&b, 0, 8 - b.n);
    size_t len = (size_t)(b.p - w->pkt);
    b16(w->pkt + len, crc16(0, w->pkt, len));
    len += 2;
    if (!w->min_pkt || len < w->min_pkt) w->min_pkt = (uint32_t)len;
    if (len > w->max_pkt) w->max_pkt = (uint32_t)len;
    to_card(w, w->pkt, len);
    w->number++;
    w->frames += n;
    w->fill = 0;
}

/* ---- what is in front of the sound ---- */
/* b: NULL to only ask how long it gets */
static size_t text_block(uint8_t *b, const rec_tags_t *g, const wav_fmt_t *m)
{
    char no[8] = "", total[8] = "";
    if (g && g->track_no) snprintf(no, sizeof no, "%u", (unsigned)g->track_no);
    if (g && g->track_total) snprintf(total, sizeof total, "%u", (unsigned)g->track_total);
    const char *const vendor = g && g->encoder ? g->encoder : "Tape Deck";
    const struct { const char *k, *v; } t[] = {
        { "TITLE", g ? g->title : NULL }, { "ARTIST", g ? g->artist : NULL }, { "ALBUM", g ? g->album : NULL }, { "GENRE", g ? g->genre : NULL },
        { "TRACKNUMBER", no }, { "TRACKTOTAL", total }, { "DATE", g ? g->recorded : NULL }, { "COMMENT", g ? g->comment : NULL },
        { "TAPEDECK_ID", g ? g->track_id : NULL }, { "TAPEDECK_SOURCE", g ? g->source : NULL }, { "TAPEDECK_FROM", g ? g->from : NULL }, { "LOCATION", g ? g->place : NULL }, { "TAPEDECK_PARTIAL", g && g->partial ? "1" : NULL },
        /* microphones, not for any set of speakers */
        { "WAVEFORMATEXTENSIBLE_CHANNEL_MASK", m->channels > 2 ? "0x0" : NULL },
    };
    size_t at = 4 + strlen(vendor) + 4;
    uint32_t count = 0;
    if (b) { l32(b, (uint32_t)strlen(vendor)); memcpy(b + 4, vendor, strlen(vendor)); }
    const size_t count_at = at - 4;
    for (size_t i = 0; i < sizeof t / sizeof *t; i++) {
        if (!t[i].v || !t[i].v[0]) continue;
        const size_t kl = strlen(t[i].k), vl = strlen(t[i].v);
        if (b) { l32(b + at, (uint32_t)(kl + 1 + vl)); memcpy(b + at + 4, t[i].k, kl); b[at + 4 + kl] = '='; memcpy(b + at + 5 + kl, t[i].v, vl); }
        at += 5 + kl + vl;
        count++;
    }
    if (b) l32(b + count_at, count);
    return at;
}

static size_t art_block(uint8_t *b, const rec_tags_t *g)
{
    if (!g || !g->cover_jpeg || !g->cover_len || g->cover_len > 0xF00000) return 0;
    const bool png = g->cover_len > 8 && g->cover_jpeg[0] == 0x89;
    const char *mime = png ? "image/png" : "image/jpeg";
    const size_t ml = strlen(mime), n = 32 + ml + g->cover_len;
    if (b) {
        memset(b, 0, 32 + ml);
        b32(b, 3);                                                /* front cover; its size in pixels is left out */
        b32(b + 4, (uint32_t)ml);
        memcpy(b + 8, mime, ml);
        b32(b + 28 + ml, (uint32_t)g->cover_len);
        memcpy(b + 32 + ml, g->cover_jpeg, g->cover_len);
    }
    return n;
}

static int write_head(bf_t *f, uint32_t head, const wav_fmt_t *m, uint64_t frames, uint32_t min_pkt, uint32_t max_pkt, const rec_tags_t *g)
{
    uint8_t *h = calloc(1, head);
    if (!h) return -1;
    memcpy(h, "fLaC", 4);
    h[7] = 34;
    uint8_t *s = h + 8;
    b16(s, BLOCK);
    b16(s + 2, BLOCK);
    b24(s + 4, min_pkt);
    b24(s + 7, max_pkt);
    b32(s + 10, m->rate << 12 | (uint32_t)(m->channels - 1) << 9 | (uint32_t)(m->bits - 1) << 4 | (uint32_t)(frames >> 32 & 15));
    b32(s + 14, (uint32_t)frames);                                /* the MD5 sum stays 0: not worked out */
    size_t at = 42, n = text_block(NULL, g, m);
    if (at + 4 + n + 4 > head) { g = NULL; n = text_block(NULL, g, m); }        /* can't be: there is room for what was planned */
    h[at] = 4;
    b24(h + at + 1, (uint32_t)n);
    text_block(h + at + 4, g, m);
    at += 4 + n;
    n = art_block(NULL, g);
    if (n && at + 4 + n + 4 <= head) {
        h[at] = 6;
        b24(h + at + 1, (uint32_t)n);
        art_block(h + at + 4, g);
        at += 4 + n;
    }
    h[at] = 0x80 | 1;                                             /* the last: padding */
    b24(h + at + 1, (uint32_t)(head - at - 4));
    const int rc = bf_seek(f, 0) == 0 && bf_write(f, h, head) == head ? 0 : -1;
    free(h);
    return rc;
}

static void writer_free(flac_writer_t *w)
{
    for (int i = 0; i < FLAC_MAX_CH; i++) free(w->ch[i]);
    free(w->mid);
    free(w->side);
    free(w->res);
    free(w->pkt);
    free(w->buf);
    free(w->path);
    free(w);
}

flac_writer_t *flac_open(const char *path, const wav_fmt_t *fmt, const rec_tags_t *tags)
{
    if (!flac_can(fmt)) return NULL;
    flac_writer_t *w = calloc(1, sizeof *w);
    if (!w) return NULL;
    w->fmt = *fmt;
    w->path = strdup(path);
    bool ok = w->path != NULL;
    for (int i = 0; i < fmt->channels; i++) ok &= (w->ch[i] = malloc(BLOCK * sizeof(int32_t))) != NULL;
    if (fmt->channels == 2) ok &= (w->mid = malloc(BLOCK * sizeof(int32_t))) && (w->side = malloc(BLOCK * sizeof(int32_t)));
    /* no channel gets longer than its samples as they are, the side channel's with a bit more */
    w->pkt_cap = 64 + (size_t)fmt->channels * (BLOCK * (fmt->bits + 1u) / 8 + 16);
    ok = ok && (w->res = malloc(BLOCK * sizeof(uint32_t))) && (w->pkt = malloc(w->pkt_cap));
#ifdef ESP_PLATFORM
    w->buf = heap_caps_aligned_alloc(64, OUT_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);     /* the card reads it directly */
#endif
    if (!w->buf) w->buf = malloc(OUT_BYTES);
    const size_t need = 4 + 38 + 4 + text_block(NULL, tags, fmt) + 4 + art_block(NULL, tags) + 4 + 1024;
    w->head = need <= HEAD_MIN ? HEAD_MIN : (uint32_t)((need + HEAD_MIN - 1) & ~(size_t)(HEAD_MIN - 1));
    w->written = w->head;
    w->f = ok && w->buf ? bf_open(path, BF_CREATE) : NULL;
    if (w->f && write_head(w->f, w->head, fmt, 0, 0, 0, tags) == 0) return w;
    if (w->f) { bf_close(w->f); remove(path); }
    writer_free(w);
    return NULL;
}

int flac_write(flac_writer_t *w, const void *data, size_t len)
{
    const uint8_t *p = data;
    const uint32_t chs = w->fmt.channels, by = w->fmt.bits / 8;
    for (size_t left = len / (chs * by); left && !w->failed;) {
        uint32_t n = BLOCK - w->fill;
        if (n > left) n = (uint32_t)left;
        for (uint32_t c = 0; c < chs; c++) {
            int32_t *d = w->ch[c] + w->fill;
            const uint8_t *s = p + c * by;
            if (by == 2) for (uint32_t i = 0; i < n; i++, s += chs * 2) d[i] = (int16_t)(s[0] | s[1] << 8);
            else for (uint32_t i = 0; i < n; i++, s += chs * 3) d[i] = (int32_t)((uint32_t)s[0] << 8 | (uint32_t)s[1] << 16 | (uint32_t)s[2] << 24) >> 8;
        }
        w->fill += n;
        left -= n;
        p += (size_t)n * chs * by;
        if (w->fill == BLOCK) encode(w);
    }
    return w->failed ? -1 : 0;
}

/* Nothing is rewritten: the file is good without its length */
int flac_sync(flac_writer_t *w)
{
    if (!w->failed && bf_sync(w->f)) w->failed = true;
    return w->failed ? -1 : 0;
}

uint64_t flac_frames(const flac_writer_t *w) { return w->frames + w->fill; }

uint64_t flac_room(const flac_writer_t *w)
{
    const uint64_t max = bf_max_size(w->f), at = w->written + w->buf_n + w->pkt_cap;
    if (w->number >= 0x7FFFFF00u) return 0;
    return at < max ? max - at : 0;
}

int flac_close(flac_writer_t *w, const rec_tags_t *tags)
{
    encode(w);
    if (!w->failed && w->buf_n && bf_write(w->f, w->buf, w->buf_n) != w->buf_n) w->failed = true;
    if (!w->failed && write_head(w->f, w->head, &w->fmt, w->frames, w->min_pkt, w->max_pkt, tags)) w->failed = true;
    int rc = w->failed ? -1 : 0;
    if (bf_close(w->f)) rc = -1;
    writer_free(w);
    return rc;
}

void flac_abort(flac_writer_t *w)
{
    bf_close(w->f);
    remove(w->path);
    writer_free(w);
}

/* ==================================== reading ======================================================= */
int flac_parse(bf_t *f, flac_info_t *fi)
{
    memset(fi, 0, sizeof *fi);
    uint8_t b[42];
    uint64_t at = 0;
    const uint64_t size = bf_size(f);
    if (bf_seek(f, 0) || bf_read(f, b, 10) != 10) return -1;
    if (!memcmp(b, "ID3", 3)) at = 10 + ((uint32_t)(b[6] & 0x7F) << 21 | (uint32_t)(b[7] & 0x7F) << 14 | (uint32_t)(b[8] & 0x7F) << 7 | (b[9] & 0x7F)) + (b[5] & 0x10 ? 10 : 0);
    if (bf_seek(f, at) || bf_read(f, b, 4) != 4 || memcmp(b, "fLaC", 4)) return -1;
    at += 4;
    bool last = false, got = false, front = false;
    while (!last) {
        if (bf_seek(f, at) || bf_read(f, b, 4) != 4) return -1;
        last = b[0] >> 7;
        const int type = b[0] & 0x7F;
        const uint32_t len = g24(b + 1);
        at += 4;
        if (type == 127 || len > size - at) return -1;
        if (type == 0) {
            if (len < 34 || bf_read(f, b, 34) != 34) return -1;
            const uint32_t v = (uint32_t)b[10] << 24 | g24(b + 11);
            fi->fixed = b[0] == b[2] && b[1] == b[3];
            fi->block = (uint32_t)b[2] << 8 | b[3];
            fi->fmt.rate = v >> 12;
            fi->fmt.channels = (uint8_t)((v >> 9 & 7) + 1);
            fi->bits = (uint8_t)((v >> 4 & 31) + 1);
            fi->fmt.bits = fi->bits <= 16 ? 16 : 24;
            fi->frames = (uint64_t)(v & 15) << 32 | (uint32_t)b[14] << 24 | g24(b + 15);
            if (fi->block < 16 || !fi->fmt.rate || fi->bits < 4 || fi->bits > 24) return -1;
            got = true;
        } else if (type == 4 && !fi->tags_len) {
            fi->tags_at = at;
            fi->tags_len = len;
        } else if (type == 6 && !front && len >= 32 && bf_read(f, b, 4) == 4) {
            front = b[3] == 3;
            if (front || !fi->art_len) { fi->art_at = at; fi->art_len = len; }
        }
        at += len;
    }
    fi->start = at;
    fi->end = size;
    return got ? 0 : -1;
}

enum { IN = 16384 };
struct flac_reader {
    bf_t       *f;
    flac_info_t fi;
    /* bytes, then bits. Up to 8 bytes that are already in `cache` stay in front of the buffer: the checksum needs them */
    uint8_t    *buf;
    size_t      at, len, crc_at;
    uint64_t    base;                    /* where buf[0] is in the file */
    uint64_t    cache;                   /* its upper n bits are next */
    int         n;
    uint32_t    past;                    /* bytes made up after the end */
    uint16_t    crc;
    /* the block that is decoded */
    int32_t    *ch[FLAC_MAX_CH];
    uint32_t    have, taken;             /* frames in it, given out */
    uint64_t    first;                   /* the number of its first frame */
    uint64_t    pos;                     /* the next frame flac_read gives */
};

static void go_to(flac_reader_t *r, uint64_t off)
{
    if (off >= r->base && off < r->base + r->len) r->at = (size_t)(off - r->base);     /* still here */
    else { r->base = off; r->at = r->len = 0; if (bf_seek(r->f, off)) r->past = 1u << 20; }
    r->crc_at = r->at;
    r->crc = 0;
    r->cache = 0;
    r->n = 0;
    r->past = 0;
}

static uint64_t where(const flac_reader_t *r) { return r->base + r->at - (uint64_t)(r->n / 8) + r->past; }

static bool more_bytes(flac_reader_t *r)
{
    const size_t keep = r->len < 8 ? r->len : 8, gone = r->len - keep;
    if (r->crc_at < gone) { r->crc = crc16(r->crc, r->buf + r->crc_at, gone - r->crc_at); r->crc_at = gone; }
    memmove(r->buf, r->buf + gone, keep);
    r->crc_at -= gone;
    r->base += gone;
    const size_t got = bf_seek(r->f, r->base + keep) ? 0 : bf_read(r->f, r->buf + keep, IN - keep);
    r->at = keep;
    r->len = keep + got;
    return got != 0;
}

static void fill(flac_reader_t *r)
{
    while (r->n <= 56) {
        uint8_t v = 0;
        if (r->at < r->len || (!r->past && more_bytes(r))) v = r->buf[r->at++];
        else r->past++;
        r->cache |= (uint64_t)v << (56 - r->n);
        r->n += 8;
    }
}

static inline uint32_t get(flac_reader_t *r, int n)              /* 0 to 32 */
{
    if (!n) return 0;
    if (r->n < n) fill(r);
    const uint32_t v = (uint32_t)(r->cache >> (64 - n));
    r->cache <<= n;
    r->n -= n;
    return v;
}
static inline int32_t get_s(flac_reader_t *r, int n) { return n ? (int32_t)(get(r, n) << (32 - n)) >> (32 - n) : 0; }

static inline uint32_t zeros(flac_reader_t *r)                    /* and the 1 after them */
{
    uint32_t z = 0;
    for (;;) {
        if (!r->n) fill(r);
        if (r->cache) {
            const int k = __builtin_clzll(r->cache);
            if (k < r->n) { r->cache = k == 63 ? 0 : r->cache << (k + 1); r->n -= k + 1; return z + (uint32_t)k; }
        }
        z += (uint32_t)r->n;
        r->cache = 0;
        r->n = 0;
        if (r->past > 64) return z;
    }
}

typedef struct { uint32_t n; uint64_t first; int assign, bits; size_t len; } fhead_t;

/* a frame's header from bytes; false if it isn't one of this file's */
static bool read_head(const flac_info_t *fi, const uint8_t *h, size_t have, fhead_t *o)
{
    static const uint32_t rates[] = { 0, 88200, 176400, 192000, 8000, 16000, 22050, 24000, 32000, 44100, 48000, 96000 };
    static const uint8_t depth[] = { 0, 8, 12, 0, 16, 20, 24, 32 };
    if (have < 17 || h[0] != 0xFF || (h[1] & 0xFE) != 0xF8 || h[3] & 1) return false;
    const unsigned bc = h[2] >> 4, rc = h[2] & 15, a = h[3] >> 4, dc = h[3] >> 1 & 7;
    if (!bc || rc == 15 || a > 10 || dc == 3) return false;
    if ((a < 8 ? a + 1 : 2) != fi->fmt.channels || (dc && depth[dc] != fi->bits)) return false;
    size_t at = 4;
    uint64_t v = h[at++];
    if (v >= 0x80) {
        int more = 0;
        while (more < 7 && v & (0x40u >> more)) more++;
        if (!more || more > 6) return false;
        v &= 0x3Fu >> more;
        while (more--) { if ((h[at] & 0xC0) != 0x80) return false; v = v << 6 | (h[at++] & 0x3F); }
    }
    o->n = bc == 1 ? 192 : bc < 6 ? 576u << (bc - 2) : bc == 6 ? h[at] + 1u : bc == 7 ? ((uint32_t)h[at] << 8 | h[at + 1]) + 1 : 256u << (bc - 8);
    at += bc == 6 ? 1 : bc == 7 ? 2 : 0;
    uint32_t rate = rc < 12 ? rates[rc] : 0;
    if (rc == 12) rate = h[at++] * 1000u;
    if (rc > 12) { rate = (uint32_t)h[at] << 8 | h[at + 1]; at += 2; if (rc == 14) rate *= 10; }
    if ((rc && rate != fi->fmt.rate) || o->n > fi->block || crc8(h, at) != h[at]) return false;
    o->first = h[1] & 1 ? v : v * fi->block;
    o->assign = (int)a;
    o->bits = fi->bits;
    o->len = at + 1;
    return true;
}

static bool one_channel(flac_reader_t *r, int32_t *x, uint32_t n, int bps)
{
    if (get(r, 1)) return false;
    const uint32_t type = get(r, 6);
    int waste = 0;
    if (get(r, 1)) { const uint32_t z = zeros(r) + 1; if (z >= (uint32_t)bps) return false; waste = (int)z; }
    bps -= waste;
    if (type == 0) {
        const int32_t v = get_s(r, bps);
        for (uint32_t i = 0; i < n; i++) x[i] = v;
    } else if (type == 1) {
        for (uint32_t i = 0; i < n; i++) x[i] = get_s(r, bps);
    } else if ((type >= 8 && type <= 12) || type >= 32) {
        const uint32_t order = type < 32 ? type - 8 : type - 31;
        int32_t co[32];
        int prec = 0, shift = 0;
        if (order > n) return false;
        for (uint32_t i = 0; i < order; i++) x[i] = get_s(r, bps);
        if (type >= 32) {
            prec = (int)get(r, 4) + 1;
            shift = get_s(r, 5);
            if (prec == 16 || shift < 0) return false;
            for (uint32_t i = 0; i < order; i++) co[i] = get_s(r, prec);
        }
        /* what the prediction missed */
        const uint32_t method = get(r, 2);
        const int po = (int)get(r, 4), kb = method ? 5 : 4;
        if (method > 1 || (n >> po) << po != n || n >> po < order) return false;
        for (uint32_t p = 0, i = order; p < 1u << po; p++) {
            const uint32_t end = (p + 1) * (n >> po);
            const int k = (int)get(r, kb);
            if (r->past > 64) return false;
            if (k == (1 << kb) - 1) {                             /* as they are */
                const int raw = (int)get(r, 5);
                for (; i < end; i++) x[i] = get_s(r, raw);
            } else for (; i < end; i++) {
                const uint32_t hi = zeros(r), v = hi << k | get(r, k);
                x[i] = (int32_t)(v >> 1 ^ (0u - (v & 1)));
            }
        }
        /* Damaged data may overflow, which has to be harmless: unsigned sums */
#define U(i) ((uint32_t)x[i])
        if (type < 32) switch (order) {
        case 1: for (uint32_t i = 1; i < n; i++) x[i] = (int32_t)(U(i) + U(i - 1)); break;
        case 2: for (uint32_t i = 2; i < n; i++) x[i] = (int32_t)(U(i) + 2 * U(i - 1) - U(i - 2)); break;
        case 3: for (uint32_t i = 3; i < n; i++) x[i] = (int32_t)(U(i) + 3 * U(i - 1) - 3 * U(i - 2) + U(i - 3)); break;
        case 4: for (uint32_t i = 4; i < n; i++) x[i] = (int32_t)(U(i) + 4 * U(i - 1) - 6 * U(i - 2) + 4 * U(i - 3) - U(i - 4)); break;
        default: break;
        } else {
            int lg = 0;
            while (1u << lg < order) lg++;
            if (bps + prec + lg <= 32) for (uint32_t i = order; i < n; i++) {
                uint32_t s = 0;
                for (uint32_t j = 0; j < order; j++) s += (uint32_t)co[j] * U(i - 1 - j);
                x[i] = (int32_t)(U(i) + (uint32_t)((int32_t)s >> shift));
            } else for (uint32_t i = order; i < n; i++) {
                int64_t s = 0;
                for (uint32_t j = 0; j < order; j++) s += (int64_t)co[j] * x[i - 1 - j];
                x[i] = (int32_t)(U(i) + (uint32_t)(s >> shift));
            }
        }
#undef U
    } else return false;
    if (waste) for (uint32_t i = 0; i < n; i++) x[i] = (int32_t)((uint32_t)x[i] << waste);
    return r->past <= 8;
}

/* The frame at `off`, if there is a sound one. *next: where the one after it starts. */
static bool frame_at(flac_reader_t *r, uint64_t off, const fhead_t *h, uint64_t *next)
{
    go_to(r, off);
    for (size_t i = 0; i < h->len; i++) get(r, 8);
    r->have = 0;
    for (int c = 0; c < r->fi.fmt.channels; c++) {
        const bool side = (h->assign == 8 && c == 1) || (h->assign == 9 && c == 0) || (h->assign == 10 && c == 1);
        if (!one_channel(r, r->ch[c], h->n, h->bits + side)) return false;
    }
    get(r, r->n % 8);
    /* everything up to here goes into the checksum, some of it possibly not yet out of the buffer */
    fill(r);
    const size_t used = r->at - (size_t)(r->n / 8 - (int)(r->past < 8 ? r->past : 8));
    if (r->past > 8 || used > r->len || used < r->crc_at) return false;
    r->crc = crc16(r->crc, r->buf + r->crc_at, used - r->crc_at);
    if (get(r, 16) != r->crc) return false;
    *next = r->base + used + 2;
    int32_t *a = r->ch[0], *b = r->ch[1];
    if (h->assign == 8) for (uint32_t i = 0; i < h->n; i++) b[i] = (int32_t)((uint32_t)a[i] - (uint32_t)b[i]);
    else if (h->assign == 9) for (uint32_t i = 0; i < h->n; i++) a[i] = (int32_t)((uint32_t)a[i] + (uint32_t)b[i]);
    else if (h->assign == 10) for (uint32_t i = 0; i < h->n; i++) {
        const uint32_t s = (uint32_t)b[i], m = (uint32_t)a[i] << 1 | (s & 1);
        a[i] = (int32_t)(m + s) >> 1;
        b[i] = (int32_t)(m - s) >> 1;
    }
    r->have = h->n;
    r->taken = 0;
    r->first = h->first;
    return true;
}

/* The first sound frame that starts in [from, to), decoded. Its place in *off. */
static bool find_frame(flac_reader_t *r, uint64_t from, uint64_t to, uint64_t *off, uint64_t *next)
{
    uint8_t w[512];
    if (to > r->fi.end) to = r->fi.end;
    while (from < to) {
        memset(w, 0, sizeof w);
        if (bf_seek(r->f, from)) return false;
        const size_t n = bf_read(r->f, w, sizeof w);
        if (n < 10) return false;
        const size_t stop = n < sizeof w - 16 ? n : sizeof w - 16;        /* a header has at most 16 bytes */
        for (size_t i = 0; i < stop && from + i < to; i++) {
            fhead_t h;
            if (w[i] != 0xFF || !read_head(&r->fi, w + i, sizeof w - i, &h)) continue;
            if (r->fi.frames && h.first >= r->fi.frames) continue;
            if (frame_at(r, from + i, &h, next)) { *off = from + i; return true; }
        }
        from += stop;
    }
    return false;
}

flac_reader_t *flac_reader(bf_t *f, const flac_info_t *fi)
{
    flac_reader_t *r = calloc(1, sizeof *r);
    if (!r) return NULL;
    r->f = f;
    r->fi = *fi;
    bool ok = (r->buf = malloc(IN)) != NULL;
    for (int i = 0; i < fi->fmt.channels; i++) ok &= (r->ch[i] = malloc(fi->block * sizeof(int32_t))) != NULL;
    if (ok) { go_to(r, fi->start); return r; }
    flac_reader_free(r);
    return NULL;
}

void flac_reader_free(flac_reader_t *r)
{
    if (!r) return;
    for (int i = 0; i < FLAC_MAX_CH; i++) free(r->ch[i]);
    free(r->buf);
    free(r);
}

size_t flac_read(flac_reader_t *r, void *out, size_t frames)
{
    const uint32_t chs = r->fi.fmt.channels, by = r->fi.fmt.bits / 8;
    const int up = r->fi.fmt.bits - r->fi.bits;
    uint8_t *o = out;
    size_t done = 0;
    while (done < frames) {
        if (r->taken == r->have) {
            uint64_t off, next;
            const uint64_t from = r->have ? where(r) : r->base + r->at;
            if (!find_frame(r, from, r->fi.end, &off, &next)) { r->have = r->taken = 0; go_to(r, r->fi.end); break; }
            if (r->first + r->have <= r->pos) { r->taken = r->have; continue; }                  /* been there */
        }
        size_t n;
        const uint64_t at = r->first + r->taken;
        if (at > r->pos) {                                        /* something is missing: silence for as long */
            n = at - r->pos < frames - done ? (size_t)(at - r->pos) : frames - done;
            memset(o, 0, n * chs * by);
        } else {
            r->taken += (uint32_t)(r->pos - at);
            n = r->have - r->taken;
            if (n > frames - done) n = frames - done;
            for (uint32_t c = 0; c < chs; c++) {
                const int32_t *s = r->ch[c] + r->taken;
                uint8_t *d = o + c * by;
                for (size_t i = 0; i < n; i++, d += chs * by) {
                    const uint32_t v = (uint32_t)s[i] << up;
                    d[0] = (uint8_t)v;
                    d[1] = (uint8_t)(v >> 8);
                    if (by == 3) d[2] = (uint8_t)(v >> 16);
                }
            }
            r->taken += (uint32_t)n;
        }
        r->pos += n;
        done += n;
        o += n * chs * by;
    }
    return done;
}

int flac_seek(flac_reader_t *r, uint64_t want)
{
    /* halve the file until little is left to read through; every frame says where it belongs */
    uint64_t lo = r->fi.start, hi = r->fi.end, off, next;
    if (r->have && want >= r->first && want < r->first + r->have) { r->taken = (uint32_t)(want - r->first); r->pos = want; return 0; }
    while (hi - lo > 65536) {
        const uint64_t mid = lo + (hi - lo) / 2;
        if (!find_frame(r, mid, hi, &off, &next) || r->first > want) hi = mid;
        else { lo = off; if (want < r->first + r->have) break; }
    }
    r->have = r->taken = 0;
    go_to(r, lo);
    r->pos = want;
    return 0;
}

/* the last sound frame of a file: how many frames there are, and where the file should end */
static uint64_t length_of(flac_reader_t *r, uint64_t *end)
{
    uint64_t frames = 0, off, next, to = r->fi.end;
    *end = r->fi.start;
    for (uint64_t back = 1u << 17; !frames; back *= 4) {
        uint64_t from = to - r->fi.start > back ? to - back : r->fi.start;
        const bool all = from == r->fi.start;
        while (find_frame(r, from, to, &off, &next)) { frames = r->first + r->have; *end = from = next; }
        if (all) break;
    }
    return frames;
}

uint64_t flac_count(bf_t *f, const flac_info_t *fi)
{
    uint64_t end, n;
    flac_reader_t *r = flac_reader(f, fi);
    if (!r) return 0;
    n = length_of(r, &end);
    flac_reader_free(r);
    return n;
}

int flac_recover(const char *path, const rec_tags_t *tags, uint32_t *duration_ms)
{
    bf_t *f = bf_open(path, BF_UPDATE);
    if (!f) return -1;
    flac_info_t fi;
    int rc = -1;
    if (flac_parse(f, &fi) == 0 && fi.start >= HEAD_MIN && fi.block == BLOCK && fi.fixed) {
        uint64_t end = 0, frames = fi.frames;
        if (frames) rc = 0;                                       /* it was finished */
        else {
            flac_reader_t *r = flac_reader(f, &fi);
            if (r && (frames = length_of(r, &end)))
                rc = bf_truncate(f, end) || write_head(f, (uint32_t)fi.start, &fi.fmt, frames, 0, 0, tags) ? -1 : 0;
            flac_reader_free(r);
        }
        if (duration_ms) *duration_ms = (uint32_t)(frames * 1000 / fi.fmt.rate);
    }
    if (bf_close(f)) rc = -1;
    return rc;
}
