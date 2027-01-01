/* Apple Lossless, which Android doesn't have: one or two channels of 16, 20, 24 or 32 bits. As Espressif's decoder gives them: 16 bits as they
 * are, 20 and 24 in 3 bytes, 32 in 4. Two channels are kept as their difference and a mix; each is guessed from the samples before, and what the
 * guess was off by is written with as many bits as the last ones needed. */
#include "chip.h"
#include "decoder/impl/esp_alac_dec.h"

typedef struct { const uint8_t *p; size_t n, at; } bits_t;                  /* n, at: bits */
typedef struct {
    uint32_t most, rate;                                /* frames in a packet */
    uint8_t bits, ch, bytes, pb, mb, kb;
    int32_t *v[2], *low[2], *off;                       /* the channels; their lowest bits, if those are kept apart; what the guesses were off by */
} alac_t;

static uint32_t take(bits_t *b, int n)                  /* up to 32; beyond the end: zeros */
{
    uint64_t v = 0;
    const size_t at = b->at >> 3;
    for (size_t i = 0; i < 5; i++) v = v << 8 | (at + i < b->n >> 3 ? b->p[at + i] : 0);
    v = v >> (40 - (int)(b->at & 7) - n) & ((1ull << n) - 1);
    b->at += (size_t)n;
    return (uint32_t)v;
}
static int32_t taken(bits_t *b, int n) { const uint32_t v = take(b, n); return n < 32 ? (int32_t)(v << (32 - n)) >> (32 - n) : (int32_t)v; }
static int log2i(uint32_t x) { return 31 - __builtin_clz(x | 1); }

/* One number: ones until a zero, times 2^k - 1, and the rest. After nine ones it is there as it is */
static uint32_t number(bits_t *b, int k, uint32_t m, int whole)
{
    const uint32_t ones = (uint32_t)__builtin_clz(~take(b, 9) << 23 | 1u << 22);
    b->at -= 9;
    if (ones >= 9) { b->at += 9; return take(b, whole); }
    b->at += ones + 1;
    if (k == 1) return ones;
    const uint32_t v = take(b, k);
    if (v >= 2) return ones * m + v - 1;
    b->at--;                                            /* one bit less was enough */
    return ones * m;
}
static bool numbers(const alac_t *a, bits_t *b, int32_t *o, uint32_t n, int size, uint32_t pb)
{
    uint32_t mean = a->mb, sign = 0;
    for (uint32_t i = 0; i < n;) {
        if (b->at > b->n) return false;
        int k = log2i((mean >> 9) + 3);
        if (k > a->kb) k = a->kb;
        const uint32_t x = number(b, k, (1u << k) - 1, size) + sign;
        o[i++] = (int32_t)(x >> 1) ^ -(int32_t)(x & 1);
        mean = x - sign > 0xFFFF ? 0xFFFF : mean + x * pb - (mean * pb >> 9);
        sign = 0;
        if (mean < 128 && i < n) {                      /* quiet: how many zeros come now */
            k = 7 - log2i(mean) + (int)((mean + 16) >> 6);
            uint32_t zeros = number(b, k, ((1u << k) - 1) & ((1u << a->kb) - 1), 16);
            if (zeros > n - i) return false;
            sign = zeros < 0xFFFF;
            memset(o + i, 0, zeros * sizeof *o);
            i += zeros;
            mean = 0;
        }
    }
    return true;
}

static int32_t cut(int32_t v, int size) { return (int32_t)((uint32_t)v << (32 - size)) >> (32 - size); }
static int sgn(int32_t v) { return (v > 0) - (v < 0); }
/* c: how much each of the last n samples counts; it learns as it goes */
static void guess(const int32_t *off, int32_t *o, uint32_t len, int size, int16_t *c, int n, int shift)
{
    o[0] = off[0];
    if (!n) { memmove(o + 1, off + 1, (len - 1) * sizeof *o); return; }
    if (n == 31) { for (uint32_t i = 1; i < len; i++) o[i] = cut(o[i - 1] + off[i], size); return; }
    for (uint32_t i = 1; i <= (uint32_t)n && i < len; i++) o[i] = cut(o[i - 1] + off[i], size);
    for (uint32_t i = (uint32_t)n + 1; i < len; i++) {
        const int32_t *was = o + i - 1, top = o[i - 1 - (uint32_t)n];
        uint32_t sum = 1u << (shift - 1);
        for (int j = 0; j < n; j++) sum += (uint32_t)c[j] * (uint32_t)(was[-j] - top);
        int32_t e = off[i];
        o[i] = cut(((int32_t)sum >> shift) + top + e, size);
        const int s = sgn(e);
        for (int j = n - 1; j >= 0 && s && (s > 0 ? e > 0 : e < 0); j--) {
            const int32_t d = top - was[-j];
            const int sd = s * sgn(d);
            c[j] = (int16_t)(c[j] - sd);
            e -= (n - j) * ((s > 0 ? abs(d) : -abs(d)) >> shift);
        }
    }
}

/* One or two channels; frames, or 0 */
static uint32_t element(alac_t *a, bits_t *b, int ch)
{
    take(b, 4 + 12);
    const bool some = take(b, 1);
    const int low = 8 * (int)take(b, 2);
    const bool plain = take(b, 1);
    const uint32_t n = some ? take(b, 32) : a->most;
    const int size = a->bits - low + ch - 1;
    if (!n || n > a->most || size < 1 || size > 32) return 0;
    if (plain) {
        for (uint32_t i = 0; i < n; i++) for (int c = 0; c < ch; c++) a->v[c][i] = taken(b, a->bits);
        return b->at > b->n ? 0 : n;
    }
    const int mix_shift = (int)take(b, 8), mix = taken(b, 8);
    int mode[2], shift[2], order[2];
    uint32_t pb[2];
    int16_t co[2][32];
    for (int c = 0; c < ch; c++) {
        mode[c] = (int)take(b, 4);
        shift[c] = (int)take(b, 4);
        pb[c] = a->pb * take(b, 3) / 4;
        order[c] = (int)take(b, 5);
        for (int i = 0; i < order[c]; i++) co[c][i] = (int16_t)take(b, 16);
        if (!shift[c] && order[c] && order[c] != 31) return 0;
    }
    if (low) for (uint32_t i = 0; i < n; i++) for (int c = 0; c < ch; c++) a->low[c][i] = (int32_t)take(b, low);
    for (int c = 0; c < ch; c++) {
        if (!numbers(a, b, a->off, n, size, pb[c])) return 0;
        if (mode[c]) { guess(a->off, a->v[c], n, size, NULL, 31, 0); memcpy(a->off, a->v[c], n * sizeof *a->off); }
        guess(a->off, a->v[c], n, size, co[c], order[c], shift[c]);
    }
    if (b->at > b->n) return 0;
    if (ch == 2 && mix) for (uint32_t i = 0; i < n; i++) {
        const int32_t r = a->v[0][i] - (int32_t)((int64_t)a->v[1][i] * mix >> mix_shift);
        a->v[0][i] = r + a->v[1][i];
        a->v[1][i] = r;
    }
    if (low) for (int c = 0; c < ch; c++) for (uint32_t i = 0; i < n; i++) a->v[c][i] = (int32_t)((uint32_t)a->v[c][i] << low | (uint32_t)a->low[c][i]);
    return n;
}

esp_audio_err_t esp_alac_dec_close(void *h)
{
    alac_t *a = h;
    if (!a) return ESP_AUDIO_ERR_OK;
    for (int c = 0; c < 2; c++) { free(a->v[c]); free(a->low[c]); }
    free(a->off);
    free(a);
    return ESP_AUDIO_ERR_OK;
}
esp_audio_err_t esp_alac_dec_open(void *cfg, uint32_t sz, void **h)
{
    (void)sz;
    const esp_alac_dec_cfg_t *c = cfg;
    const uint8_t *k = c->codec_spec_info;
    *h = NULL;
    if (!k || c->spec_info_len < 24) return ESP_AUDIO_ERR_INVALID_PARAMETER;
    alac_t *a = calloc(1, sizeof *a);
    *a = (alac_t){ .most = (uint32_t)k[0] << 24 | k[1] << 16 | k[2] << 8 | k[3], .bits = k[5], .pb = k[6], .mb = k[7], .kb = k[8], .ch = k[9],
                   .rate = (uint32_t)k[20] << 24 | k[21] << 16 | k[22] << 8 | k[23], .bytes = k[5] == 20 ? 3 : k[5] / 8 };
    if (!a->most || a->most > 65536 || (a->bits != 16 && a->bits != 20 && a->bits != 24 && a->bits != 32) || a->ch < 1 || a->ch > 2 || a->kb < 1 || a->kb > 16) { free(a); return ESP_AUDIO_ERR_NOT_SUPPORT; }
    for (int i = 0; i < 2; i++) { a->v[i] = calloc(a->most, 4); a->low[i] = calloc(a->most, 4); }
    a->off = calloc(a->most, 4);
    *h = a;
    return ESP_AUDIO_ERR_OK;
}
esp_audio_err_t esp_alac_dec_decode(void *h, esp_audio_dec_in_raw_t *in, esp_audio_dec_out_frame_t *out, esp_audio_dec_info_t *info)
{
    alac_t *a = h;
    const uint32_t need = a->most * a->bytes * a->ch;
    in->consumed = in->len;
    out->decoded_size = 0;
    if (need > out->len) { out->needed_size = need; return ESP_AUDIO_ERR_BUFF_NOT_ENOUGH; }
    bits_t b = { .p = in->buffer, .n = (size_t)in->len * 8 };
    uint32_t n = 0;
    while (!n && b.at + 3 <= b.n) {
        const uint32_t kind = take(&b, 3);
        if ((kind == 0 || kind == 3) && a->ch == 1) n = element(a, &b, 1);       /* one channel; one for the bass */
        else if (kind == 1 && a->ch == 2) n = element(a, &b, 2);
        else if (kind == 4) {                           /* something else's: passed over */
            take(&b, 4);
            const bool even = take(&b, 1);
            uint32_t len = take(&b, 8);
            if (len == 255) len += take(&b, 8);
            if (even) b.at = (b.at + 7) & ~(size_t)7;
            b.at += len * 8;
            continue;
        } else if (kind == 6) {
            uint32_t len = take(&b, 4);
            if (len == 15) len += take(&b, 8) - 1;
            b.at += len * 8;
            continue;
        }
        if (!n) return ESP_AUDIO_ERR_FAIL;
    }
    uint8_t *o = out->buffer;
    const int up = a->bits == 20 ? 4 : 0;               /* 20 bits are the upper ones of 24 */
    for (uint32_t i = 0; i < n; i++) for (int c = 0; c < a->ch; c++, o += a->bytes) { const uint32_t v = (uint32_t)a->v[c][i] << up; memcpy(o, &v, a->bytes); }
    out->decoded_size = n * a->bytes * a->ch;
    info->sample_rate = a->rate;
    info->channel = a->ch;
    info->bits_per_sample = 16;
    return ESP_AUDIO_ERR_OK;
}
esp_audio_err_t esp_alac_dec_reset(void *h) { (void)h; return ESP_AUDIO_ERR_OK; }       /* each packet is complete in itself */
