/* The group's encryption against the values printed in RFC 8439 (2.8.2) and draft-irtf-cfrg-xchacha (2.2.1), and against tampering */
#include "netkit/seal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int s_bad;
#define OK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); s_bad++; } } while (0)

static size_t hex(uint8_t *o, const char *h)
{
    size_t n = 0;
    unsigned v;
    for (; sscanf(h, "%2x", &v) == 1; h += 2) o[n++] = (uint8_t)v;
    return n;
}

int main(int argc, char **argv)
{
    static uint8_t b[4096], was[4096];
    uint8_t key[64], nonce[32], also[64], want[256];
    if (argc > 1 && !strcmp(argv[1], "-")) {                    /* lines of key, nonce, also, text: for a comparison with another program */
        static char k[80], n[40], a[200], p[4000];
        while (scanf("%79s %39s %199s %3999s", k, n, a, p) == 4) {
            hex(key, k); hex(nonce, n);
            uint8_t ad[100];
            const size_t an = a[0] == '-' ? 0 : hex(ad, a), pn = p[0] == '-' ? 0 : hex(b, p);
            seal_12(key, nonce, ad, an, b, pn);
            for (size_t i = 0; i < pn + SEAL_MORE; i++) printf("%02x", b[i]);
            printf("\n");
        }
        return 0;
    }
    hex(key, "808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f");
    hex(nonce, "070000004041424344454647");
    const size_t an = hex(also, "50515253c0c1c2c3c4c5c6c7");
    const char *text = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.";
    const size_t n = strlen(text);
    memcpy(b, text, n);
    seal_12(key, nonce, also, an, b, n);
    hex(want, "d31a8d34648e60db7b86afbc53ef7ec2"); OK(!memcmp(b, want, 16));
    hex(want, "1ae10b594f09e26a7e902ecbd0600691"); OK(!memcmp(b + n, want, 16));

    hex(key, "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
    hex(nonce, "000000090000004a0000000031415927");
    uint8_t made[32];
    seal_derive(made, key, nonce);
    hex(want, "82413b4227b27bfed30e42508a877d73a0f9e4d58a74a853c12ec41326d3ecdc"); OK(!memcmp(made, want, 32));

    /* there and back at every length; any bit changed, another number, another key: nothing opens, and nothing is touched */
    srand(7);
    for (size_t len = 0; len < 300; len++) {
        for (size_t i = 0; i < len; i++) was[i] = b[i] = (uint8_t)rand();
        seal(key, len, "ab", 2, b, len);
        const size_t all = len + SEAL_MORE, bit = (size_t)rand() % (all * 8);
        b[bit / 8] ^= (uint8_t)(1 << bit % 8);
        uint8_t before[400];
        memcpy(before, b, all);
        OK(!seal_open(key, len, "ab", 2, b, all) && !memcmp(before, b, all));
        b[bit / 8] ^= (uint8_t)(1 << bit % 8);
        OK(!seal_open(key, len + 1, "ab", 2, b, all) && !seal_open(made, len, "ab", 2, b, all) && !seal_open(key, len, "ac", 2, b, all));
        OK(!seal_open(key, len, "ab", 2, b, all - 1) || !all);
        OK(seal_open(key, len, "ab", 2, b, all) && !memcmp(b, was, len));
    }
    OK(!seal_open(key, 0, "", 0, b, 5));
    if (!s_bad) printf("seal: OK\n");
    return s_bad != 0;
}
