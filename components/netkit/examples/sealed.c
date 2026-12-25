/*
 * A message sealed for a group and opened again: nobody without the key can read it or change it.
 *
 *     ./sealed "see you at eight"
 */
#include "netkit/seal.h"
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    const char *text = argc > 1 ? argv[1] : "hello";
    const size_t n = strlen(text);
    if (n > 200) { fprintf(stderr, "200 characters at most\n"); return 1; }

    /* The group's key: 32 secret bytes that all its devices have. Here made up; make yours by chance */
    uint8_t group[SEAL_KEY], key[SEAL_KEY];
    for (int i = 0; i < SEAL_KEY; i++) group[i] = (uint8_t)(i * 7 + 1);
    seal_derive(key, group, (const uint8_t *)"messages, no. 1.");      /* a key of its own for each purpose */

    uint8_t buf[200 + SEAL_MORE];
    memcpy(buf, text, n);
    const uint64_t no = 1;                                  /* never the same twice with one key: count up */
    seal(key, no, "to: kitchen", 11, buf, n);               /* "to: kitchen" isn't hidden, but can't be changed either */

    printf("sealed, %zu bytes: ", n + SEAL_MORE);
    for (size_t i = 0; i < n + SEAL_MORE; i++) printf("%02x", buf[i]);
    printf("\n");

    buf[0] ^= 1;                                            /* somebody changes a bit on the way */
    printf("changed on the way: %s\n", seal_open(key, no, "to: kitchen", 11, buf, n + SEAL_MORE) ? "opened?!" : "refused");
    buf[0] ^= 1;
    if (!seal_open(key, no, "to: kitchen", 11, buf, n + SEAL_MORE)) return 1;
    printf("opened: %.*s\n", (int)n, (const char *)buf);
    return 0;
}
