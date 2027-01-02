/* The memory stick's read-ahead (src/board/stick_ahead.c): always what is on the stick, in few requests */
#include "board/stick_ahead.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
#define ALL (40 * 128 + 37)                                  /* sectors; the last block isn't whole */
static uint8_t s_stick[ALL][512], s_to[300 * 512];
static uint32_t s_requests, s_most, s_bad = UINT32_MAX;
static uint32_t chance(uint32_t n) { static uint64_t x = 88172645463325252ull; x ^= x << 13; x ^= x >> 7; x ^= x << 17; return (uint32_t)(x % n); }
static esp_err_t ask(void *dev, uint8_t *to, uint32_t sector, uint32_t n, uint32_t size)
{
    CHECK(dev == s_stick && size == 512 && n && sector + n <= ALL);
    s_requests++;
    if (n > s_most) s_most = n;
    if (s_bad >= sector && s_bad < sector + n) { memset(to, 0xEE, n * 512); return ESP_FAIL; }
    memcpy(to, s_stick[sector], n * 512);
    return ESP_OK;
}
static bool s_fails;                                         /* a write that only half arrives */
static esp_err_t tell(void *dev, const uint8_t *from, uint32_t sector, uint32_t n, uint32_t size)
{
    CHECK(dev == s_stick && size == 512 && n && sector + n <= ALL);
    memcpy(s_stick[sector], from, (s_fails ? n / 2 : n) * 512);
    return s_fails ? ESP_FAIL : ESP_OK;
}
static bool put(uint32_t sector, uint32_t n)                /* it is on the stick at once */
{
    static uint8_t b[300 * 512];
    for (uint32_t i = 0; i < n * 512; i += 4) { const uint32_t r = chance(UINT32_MAX); memcpy(b + i, &r, 4); }
    return ahead_write(tell, s_stick, b, sector, n, 512) == (s_fails ? ESP_FAIL : ESP_OK) && (s_fails || !memcmp(s_stick[sector], b, n * 512));
}
static bool get(uint32_t sector, uint32_t n) { memset(s_to, 0x55, n * 512); return ahead_read(ask, s_stick, s_to, sector, n, 512) == ESP_OK && !memcmp(s_to, s_stick[sector], n * 512); }

int main(void)
{
    ahead_stop();
    for (uint32_t i = 0; i < ALL; i++) CHECK(put(i, 1));
    CHECK(get(5, 3) && s_requests == 1 && s_most == 3);      /* before there is a stick it does nothing */
    ahead_start(ALL, 512);
    /* the search of the slow spell: a list in pieces of 1 and 10 sectors, one after another. 1,280 sectors were 233 requests */
    s_requests = 0;
    for (uint32_t at = 1280; at + 11 <= 2560; at += 11) CHECK(get(at, 1) && get(at + 1, 10));
    CHECK(s_requests == 10 && s_most == 128);
    /* one sector: all that is around it, which then costs nothing */
    CHECK(get(3000, 1) && s_requests == 11 && get(2944, 128) && get(3071, 1) && s_requests == 11 && get(3072, 1) && s_requests == 12);
    /* what is written is on the stick and in what is kept, without another request; also across two of them */
    CHECK(put(3000, 1) && get(2999, 3) && put(3060, 30) && get(3050, 50) && put(2950, 290) && get(2944, 256) && s_requests == 12);
    /* a write that fails: what the stick really has is asked for */
    s_fails = true; CHECK(put(3000, 8)); s_fails = false; CHECK(get(2998, 12) && s_requests == 13);
    /* one bad sector harms nobody but those who want it */
    s_bad = 600; CHECK(get(590, 5) && !get(598, 5) && get(601, 9)); s_bad = UINT32_MAX; CHECK(get(598, 5));
    /* whole ones go straight to who wants them, and the end of the stick is no trouble */
    s_requests = 0; CHECK(get(4096, 256) && s_requests == 2);
    CHECK(get(ALL - 3, 3) && get(ALL - 37, 37) && get(ALL - 40, 20) && put(ALL - 40, 40) && get(ALL - 40, 40));
    /* another stick: nothing of the first */
    CHECK(get(1000, 4)); for (int i = 0; i < 512; i++) s_stick[1000][i] ^= 0xFF;
    ahead_start(ALL, 512); CHECK(get(1000, 4));
    /* and all of it at random, with writes that fail and sticks that change */
    for (int i = 0; i < 300000; i++) {
        static uint32_t at[3];
        const uint32_t w = chance(3), n = 1 + chance(chance(8) ? 24 : 290), what = chance(100);
        if (what < 60) { if (at[w] + n > ALL) at[w] = chance(ALL - 300); CHECK(get(at[w], n)); at[w] += n; }
        else if (what < 80) CHECK(get(chance(ALL - n), n));
        else if (what < 99) { s_fails = !chance(20); CHECK(put(chance(2) && at[w] + n < ALL ? at[w] : chance(ALL - n), n)); s_fails = false; }
        else if (!chance(20)) ahead_start(ALL, 512);
    }
    uint32_t reads, asked; ahead_sum(&reads, &asked); printf("test_stick_ahead OK: %u reads, %u requests\n", (unsigned)reads, (unsigned)asked);
    return 0;
}
