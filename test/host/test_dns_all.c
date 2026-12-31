#include "net/dns_all.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
int main(void)
{
    static const uint8_t ip[4] = { 192, 168, 4, 1 }, ask[] = "\x12\x34\x01\x00\x00\x01\x00\x00\x00\x00\x00\x00\x07" "captive\x05" "apple\x03" "com\x00\x00\x01\x00\x01";
    const size_t n = sizeof ask - 1;
    uint8_t *b = malloc(512);
    memcpy(b, ask, n);
    CHECK(dns_all(b, n, 512, ip) == n + 16 && b[0] == 0x12 && b[1] == 0x34 && b[2] == 0x85 && !b[3] && b[7] == 1 && !memcmp(b + 12, ask + 12, n - 12) && !memcmp(b + n + 12, ip, 4));
    CHECK(!dns_all(b, n + 16, 512, ip));                                  /* an answer is no question */
    memcpy(b, ask, n); b[n - 3] = 28; CHECK(dns_all(b, n, 512, ip) == n && !b[7]);        /* IPv6: there is none */
    memcpy(b, ask, n); CHECK(!dns_all(b, n, n + 15, ip));
    srand(1);
    for (int i = 0; i < 300000; i++) {                                    /* damaged and cut short: nothing outside is touched */
        size_t m = (size_t)rand() % (n + 1), cap = m + (size_t)rand() % 20;
        uint8_t *c = malloc(cap + 1);
        memcpy(c, ask, m);
        for (int k = rand() % 4; k && m; k--) c[(size_t)rand() % m] = (uint8_t)rand();
        CHECK(dns_all(c, m, cap, ip) <= cap);
        free(c);
    }
    free(b);
    puts("names: OK");
    return 0;
}
