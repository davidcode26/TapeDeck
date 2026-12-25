#include "netkit/seal.h"
#include <string.h>

static uint32_t get32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> 8 * i); }
static void put64(uint8_t *p, uint64_t v) { for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> 8 * i); }

/* ---- ChaCha20 ---- */
static uint32_t rotl(uint32_t v, int n) { return v << n | v >> (32 - n); }
#define QUARTER(a, b, c, d) do { \
    a += b; d = rotl(d ^ a, 16); c += d; b = rotl(b ^ c, 12); \
    a += b; d = rotl(d ^ a, 8);  c += d; b = rotl(b ^ c, 7); } while (0)

static void rounds(uint32_t x[16])
{
    for (int i = 0; i < 10; i++) {
        QUARTER(x[0], x[4], x[8],  x[12]); QUARTER(x[1], x[5], x[9],  x[13]);
        QUARTER(x[2], x[6], x[10], x[14]); QUARTER(x[3], x[7], x[11], x[15]);
        QUARTER(x[0], x[5], x[10], x[15]); QUARTER(x[1], x[6], x[11], x[12]);
        QUARTER(x[2], x[7], x[8],  x[13]); QUARTER(x[3], x[4], x[9],  x[14]);
    }
}
static void begin(uint32_t x[16], const uint8_t key[32])
{
    x[0] = 0x61707865; x[1] = 0x3320646e; x[2] = 0x79622d32; x[3] = 0x6b206574;
    for (int i = 0; i < 8; i++) x[4 + i] = get32(key + 4 * i);
}
static void block(const uint8_t key[32], uint32_t count, const uint8_t nonce[12], uint8_t out[64])
{
    uint32_t s[16], x[16];
    begin(s, key);
    s[12] = count;
    for (int i = 0; i < 3; i++) s[13 + i] = get32(nonce + 4 * i);
    memcpy(x, s, sizeof x);
    rounds(x);
    for (int i = 0; i < 16; i++) put32(out + 4 * i, x[i] + s[i]);
}
static void cipher(const uint8_t key[32], const uint8_t nonce[12], uint8_t *b, size_t n)
{
    uint8_t k[64];
    for (uint32_t count = 1; n; count++) {
        const size_t m = n < 64 ? n : 64;
        block(key, count, nonce, k);
        for (size_t i = 0; i < m; i++) b[i] ^= k[i];
        b += m;
        n -= m;
    }
}
void seal_derive(uint8_t out[SEAL_KEY], const uint8_t key[SEAL_KEY], const uint8_t with[16])     /* HChaCha20 */
{
    uint32_t x[16];
    begin(x, key);
    for (int i = 0; i < 4; i++) x[12 + i] = get32(with + 4 * i);
    rounds(x);
    for (int i = 0; i < 4; i++) { put32(out + 4 * i, x[i]); put32(out + 16 + 4 * i, x[12 + i]); }
}

/* ---- Poly1305, in five limbs of 26 bits ---- */
typedef struct { uint32_t r[5], h[5], pad[4]; } poly_t;
#define M26 0x3ffffffu

static void poly_begin(poly_t *p, const uint8_t key[32])
{
    p->r[0] = get32(key) & 0x3ffffff;
    p->r[1] = get32(key + 3) >> 2 & 0x3ffff03;
    p->r[2] = get32(key + 6) >> 4 & 0x3ffc0ff;
    p->r[3] = get32(key + 9) >> 6 & 0x3f03fff;
    p->r[4] = get32(key + 12) >> 8 & 0x00fffff;
    memset(p->h, 0, sizeof p->h);
    for (int i = 0; i < 4; i++) p->pad[i] = get32(key + 16 + 4 * i);
}
/* whole blocks: what is missing at the end counts as zeros, as the RFC pads it */
static void poly_add(poly_t *p, const uint8_t *m, size_t n)
{
    const uint32_t *r = p->r;
    uint32_t *h = p->h;
    for (; n; ) {
        uint8_t last[16] = { 0 };
        const size_t k = n < 16 ? n : 16;
        const uint8_t *b = m;
        if (k < 16) { memcpy(last, m, k); b = last; }
        h[0] += get32(b) & M26;
        h[1] += get32(b + 3) >> 2 & M26;
        h[2] += get32(b + 6) >> 4 & M26;
        h[3] += get32(b + 9) >> 6 & M26;
        h[4] += get32(b + 12) >> 8 | 1u << 24;
        uint64_t d[5];
        for (int i = 0; i < 5; i++) {
            d[i] = 0;
            for (int j = 0; j < 5; j++) d[i] += (uint64_t)h[j] * (j <= i ? r[i - j] : 5 * r[i + 5 - j]);
        }
        uint64_t c = 0;
        for (int i = 0; i < 5; i++) { d[i] += c; h[i] = (uint32_t)d[i] & M26; c = d[i] >> 26; }
        c = h[0] + c * 5;
        h[0] = (uint32_t)c & M26;
        h[1] += (uint32_t)(c >> 26);
        m += k;
        n -= k;
    }
}
static void poly_end(poly_t *p, uint8_t tag[16])
{
    uint32_t *h = p->h, g[5], c = 0;
    for (int round = 0; round < 2; round++) {
        for (int i = 0; i < 5; i++) { h[i] += c; c = h[i] >> 26; h[i] &= M26; }
        c *= 5;
    }
    h[0] += c;
    c = 5;                                   /* g = h - (2^130 - 5) */
    for (int i = 0; i < 5; i++) { g[i] = h[i] + c; c = g[i] >> 26; g[i] &= M26; }
    const uint32_t take = 0u - c;            /* c is 1 if h was not below it: no branch on what is secret */
    for (int i = 0; i < 5; i++) h[i] = (h[i] & ~take) | (g[i] & take);
    const uint32_t w[4] = { h[0] | h[1] << 26, h[1] >> 6 | h[2] << 20, h[2] >> 12 | h[3] << 14, h[3] >> 18 | h[4] << 8 };
    uint64_t f = 0;
    for (int i = 0; i < 4; i++) { f = (uint64_t)w[i] + p->pad[i] + (f >> 32); put32(tag + 4 * i, (uint32_t)f); }
}

static void make_tag(const uint8_t key[32], const uint8_t nonce[12], const void *also, size_t also_n, const uint8_t *b, size_t n, uint8_t tag[16])
{
    uint8_t k[64], len[16];
    poly_t p;
    block(key, 0, nonce, k);
    poly_begin(&p, k);
    poly_add(&p, also, also_n);
    poly_add(&p, b, n);
    put64(len, also_n);
    put64(len + 8, n);
    poly_add(&p, len, sizeof len);
    poly_end(&p, tag);
}

/* ---- together ---- */
void seal_12(const uint8_t key[SEAL_KEY], const uint8_t nonce[12], const void *also, size_t also_n, uint8_t *buf, size_t n)
{
    cipher(key, nonce, buf, n);
    make_tag(key, nonce, also, also_n, buf, n, buf + n);
}
void seal(const uint8_t key[SEAL_KEY], uint64_t no, const void *also, size_t also_n, uint8_t *buf, size_t n)
{
    uint8_t nonce[12] = { 0 };
    put64(nonce + 4, no);
    seal_12(key, nonce, also, also_n, buf, n);
}
bool seal_open(const uint8_t key[SEAL_KEY], uint64_t no, const void *also, size_t also_n, uint8_t *buf, size_t n)
{
    uint8_t nonce[12] = { 0 }, tag[16], differs = 0;
    if (n < SEAL_MORE) return false;
    n -= SEAL_MORE;
    put64(nonce + 4, no);
    make_tag(key, nonce, also, also_n, buf, n, tag);
    for (int i = 0; i < 16; i++) differs |= tag[i] ^ buf[n + i];
    if (differs) return false;
    cipher(key, nonce, buf, n);
    return true;
}
