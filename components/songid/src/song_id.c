#include "songid/song_id.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_random.h"
static void by_chance(void *p, size_t n) { esp_fill_random(p, n); }
#else
#include <sys/random.h>
static void by_chance(void *p, size_t n) { if (getentropy(p, n)) memset(p, 0x5A, n); }
#endif

void text_plain(char *out, size_t cap, const char *in)
{
    static const char latin[] = "aaaaaaaceeeeiiiidnooooo ouuuuyts" "aaaaaaaceeeeiiiidnooooo ouuuuyty";              /* U+00C0 to U+00FF */
    static const char more[] = "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiiiiijjkkkllllllllllnnnnnnnnnoooooooorrrrrrssssssssttttttuuuuuuuuuuuuwwyyyzzzzzzs";      /* U+0100 to U+017F */
    size_t n = 0;
    for (const uint8_t *p = (const uint8_t *)in; *p && n + 5 < cap; p++) {
        char c = ' ';
        if (isalnum(*p)) c = (char)tolower(*p);
        else if (*p == '\'' || *p == '.' || *p == '`') continue;
        else if (*p >= 0xC2 && p[1] >= 0x80 && p[1] < 0xC0) {
            const uint32_t u = (uint32_t)(*p & 0x1F) << 6 | (p[1] & 0x3F);
            if (*p < 0xE0) {
                p++;
                if (u == 0xDF || u == 0xC6 || u == 0xE6 || u == 0x152 || u == 0x153) {                       /* two letters in one */
                    memcpy(out + n, u == 0xDF ? "ss" : u < 0x100 ? "ae" : "oe", 2);
                    n += 2;
                    continue;
                }
                if (u >= 0x300 && u < 0x370) continue;                                                       /* an accent of its own */
                if (u >= 0xC0 && u < 0x100) c = latin[u - 0xC0];
                else if (u >= 0x100 && u < 0x180) c = more[u - 0x100];
                else if (u >= 0x180) { out[n++] = (char)p[-1]; out[n++] = (char)*p; continue; }
            } else if (*p == 0xE2 && p[1] == 0x80 && p[2]) {                                                 /* dashes, quotes; ’ is an apostrophe */
                const bool drop = p[2] == 0x98 || p[2] == 0x99;
                p += 2;
                if (drop) continue;
            } else {                                                                                         /* another script: as it is */
                out[n++] = (char)*p;
                while ((p[1] & 0xC0) == 0x80 && n + 2 < cap) out[n++] = (char)*++p;
                continue;
            }
        }
        if (c != ' ' || (n && out[n - 1] != ' ')) out[n++] = c;
    }
    while (n && out[n - 1] == ' ') n--;
    out[n] = 0;
}

/* ---- SHA-1 (FIPS 180-4), for a few hundred bytes at once ---- */
static uint32_t rol(uint32_t v, int n) { return v << n | v >> (32 - n); }
static void block(uint32_t h[5], const uint8_t *p)
{
    uint32_t w[80], a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 80; i++) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    for (int i = 0; i < 80; i++) {
        const uint32_t f = i < 20 ? (b & c) | (~b & d) : i < 40 || i >= 60 ? b ^ c ^ d : (b & c) | (b & d) | (c & d);
        const uint32_t k = i < 20 ? 0x5A827999 : i < 40 ? 0x6ED9EBA1 : i < 60 ? 0x8F1BBCDC : 0xCA62C1D6;
        const uint32_t t = rol(a, 5) + f + e + k + w[i];
        e = d; d = c; c = rol(b, 30); b = a; a = t;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
}
static void sha1(uint8_t *m, size_t n, size_t cap, uint8_t out[20])      /* m has room for 72 more */
{
    uint32_t h[5] = { 0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0 };
    const size_t all = (n + 8) / 64 * 64 + 64;
    const uint64_t bits = (uint64_t)n * 8;
    if (all > cap) return;
    memset(m + n, 0, all - n);
    m[n] = 0x80;
    for (int i = 0; i < 8; i++) m[all - 1 - (size_t)i] = (uint8_t)(bits >> (8 * i));
    for (size_t i = 0; i < all; i += 64) block(h, m + i);
    for (int i = 0; i < 20; i++) out[i] = (uint8_t)(h[i / 4] >> (24 - 8 * (i % 4)));
}

/* ---- IDs ---- */
void song_id_of(song_id_t *id, const char *title, const char *artist, const char *album, const char *when, uint32_t ms)
{
    /* Tape Deck's own namespace, by chance once. It never changes */
    static const uint8_t space[16] = { 0x7c, 0x1e, 0x52, 0x0b, 0x93, 0xd4, 0x4f, 0x68, 0xa5, 0x37, 0x0e, 0xc9, 0x61, 0xf2, 0x8d, 0x14 };
    uint8_t m[16 + 4 * 160 + 40 + 72], out[20] = { 0 };
    char t[160];
    memcpy(m, space, 16);
    size_t n = 16;
    const char *const f[] = { artist, title, album, when };
    for (int i = 0; i < 4; i++) {
        text_plain(t, sizeof t, f[i]);
        const size_t l = strlen(t);
        memcpy(m + n, t, l);
        n += l;
        m[n++] = '\n';
    }
    n += (size_t)snprintf((char *)m + n, 40, "%u", (unsigned)((ms + 5000) / 10000));
    sha1(m, n, sizeof m, out);
    memcpy(id->b, out, 16);
    id->b[6] = (uint8_t)((id->b[6] & 0x0F) | 0x50);
    id->b[8] = (uint8_t)((id->b[8] & 0x3F) | 0x80);
}

void song_id_random(song_id_t *id)
{
    by_chance(id->b, 16);
    id->b[6] = (uint8_t)((id->b[6] & 0x0F) | 0x40);
    id->b[8] = (uint8_t)((id->b[8] & 0x3F) | 0x80);
}

uint64_t file_id_random(void)
{
    uint64_t v = 0;
    while (!v) by_chance(&v, sizeof v);
    return v;
}

void song_id_text(const song_id_t *id, char out[SONG_ID_TEXT])
{
    char *p = out;
    for (int i = 0; i < 16; i++) p += snprintf(p, (size_t)(out + SONG_ID_TEXT - p), i == 4 || i == 6 || i == 8 || i == 10 ? "-%02x" : "%02x", id->b[i]);
}

bool song_id_read(song_id_t *id, const char *s)
{
    for (int i = 0; i < 16; i++, s += 2) {
        if (i == 4 || i == 6 || i == 8 || i == 10) if (*s++ != '-') return false;
        if (!isxdigit((uint8_t)s[0]) || !isxdigit((uint8_t)s[1])) return false;
        const int a = s[0] <= '9' ? s[0] - '0' : (s[0] | 32) - 'a' + 10, b = s[1] <= '9' ? s[1] - '0' : (s[1] | 32) - 'a' + 10;
        id->b[i] = (uint8_t)(a << 4 | b);
    }
    return true;
}
